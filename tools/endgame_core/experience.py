"""Single-run 9-dimension gameplay experience metrics (Dims 2, 3, 4, 8, 9)."""
from __future__ import annotations

from collections import Counter, defaultdict
import math
from pathlib import Path
import re
import statistics
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union

from .combat_and_endgame import (
    _file_ends_with_newline, _has_complete_initial_country_snapshot,
    _has_complete_terminal_country_snapshot, _verified_endgame_player_won,
)
from .io_and_identity import (
    ADVERSE_CONTEXT_TOKENS, EXPOSED_CONTEXT_TOKENS, FORTIFIED_CONTEXT_TOKENS,
    HIGH_LEVERAGE_CONTEXT_TOKENS, HIGH_LEVERAGE_KINDS, COMMAND_KIND_NORMALIZE,
    LEGACY_COARSE_KINDS, LEGACY_COARSE_KIND_SET, TACTICAL_CLASSES, TACTICAL_CLASS_SET,
    _count_sign_flips, _folder_campaign_identity,
    _parse_flag_tokens, _percentile, _power_index, _safe_int, _tsv_fieldnames,
    normalized_shannon_entropy, pearson_r, records, round,
)

from .observatory_and_synth import (
    _cities_cover_snapshots, _closing_snapshot_witness, _complete_comparison_snapshots,
    _focal_interval_status, _is_recorded_campaign, _narrative_coverage, _theater_coverage,
)


def _compute_narrative_metrics(
    folder: Path,
    city_events: Sequence[Dict[str, str]],
    rounds_by_seat_round: Dict[Tuple[int, int], Dict[str, str]],
    *,
    has_cities_tsv: bool = True,
    has_rounds_tsv: bool = True,
    recorded: bool = False,
    horizon: int = 0,
    theater: Sequence[Dict[str, str]] = (),
    next_unit_identity: Optional[int] = None,
    save_counts: Optional[Tuple[Optional[int], Optional[int], Optional[int]]] = None,
    coverage: Optional[Dict[str, bool]] = None,
) -> Dict[str, Any]:
    """Dim 8 — Historical Immersion & Emergent Narrative (Burgess & Jones 2023 + Lucat & Haahr 2015)."""
    merit_path = folder / "merit-ledger.tsv"
    honors_path = folder / "honors.tsv"
    dip_path = folder / "diplomacy-events.tsv"
    lineage_path = folder / "unit-lineage.tsv"

    telemetry_present = any(p.is_file() for p in (merit_path, honors_path, dip_path, lineage_path))

    merit_rows: List[Dict[str, str]] = list(records(merit_path)) if merit_path.is_file() else []
    honors_rows: List[Dict[str, str]] = list(records(honors_path)) if honors_path.is_file() else []
    dip_rows: List[Dict[str, str]] = list(records(dip_path)) if dip_path.is_file() else []
    lineage_rows: List[Dict[str, str]] = list(records(lineage_path)) if lineage_path.is_file() else []
    merit_ok, honors_ok, dip_ok, lineage_ok = _narrative_coverage(
        folder, (merit_rows, honors_rows, dip_rows, lineage_rows), recorded, horizon,
        rounds_by_seat_round.values() if has_rounds_tsv else (), theater, next_unit_identity, save_counts,
    )
    if coverage is not None:
        coverage.update(merit=merit_ok, honors=honors_ok, dip=dip_ok, lineage=lineage_ok)

    # Merit ledger analysis: commander career arcs & force_preserved events
    cmd_merit_count: Dict[Tuple[int, int], int] = Counter()
    cmd_merit_by_id: Dict[int, int] = Counter()
    cmd_merit_kinds: Dict[Tuple[int, int], set[str]] = defaultdict(set)
    force_preserved_events = 0

    for row in merit_rows:
        country = _safe_int(row.get("country", row.get("seat", -1)), -1)
        cmd_id = _safe_int(row.get("commander_id", -1), -1)
        raw_kind = str(row.get("kind", row.get("event_kind", ""))).strip().lower()
        if raw_kind in ("force_preserved", "3"):
            force_preserved_events += 1
        if cmd_id >= 0:
            key = (country, cmd_id)
            cmd_merit_count[key] += 1
            cmd_merit_by_id[cmd_id] += 1
            if raw_kind:
                cmd_merit_kinds[key].add(raw_kind)

    commander_career_arcs: Optional[int] = (
        sum(
            1 for key, cnt in cmd_merit_count.items()
            if cnt >= 3 and len(cmd_merit_kinds[key]) >= 2
        )
        if (merit_ok or not telemetry_present)
        else None
    )
    force_preserved_out: Optional[int] = (
        force_preserved_events
        if (merit_ok or not telemetry_present)
        else None
    )

    # Causal arc continuity over honors.tsv
    causal_arc_continuity: Optional[float] = None
    if honors_rows and honors_ok and merit_ok:
        linked_honors = 0
        n_merit = len(merit_rows)
        for h in honors_rows:
            linked = False
            raw_indices = str(h.get("source_merit_indices", "")).strip()
            if raw_indices and raw_indices not in ("none", "None", "[]"):
                parsed_idx = [
                    int(tok)
                    for tok in re.findall(r"-?\d+", raw_indices)
                    if int(tok) >= 0
                ]
                if parsed_idx:
                    if n_merit == 0 or any(idx < n_merit for idx in parsed_idx):
                        linked = True
            if not linked:
                h_country = _safe_int(h.get("country", h.get("seat", -1)), -1)
                h_cmd = _safe_int(h.get("commander_id", -1), -1)
                if h_cmd >= 0:
                    if cmd_merit_count.get((h_country, h_cmd), 0) >= 2 or (
                        h_country < 0 and cmd_merit_by_id.get(h_cmd, 0) >= 2
                    ):
                        linked = True
            if linked:
                linked_honors += 1
        causal_arc_continuity = linked_honors / len(honors_rows)

    # Diplomatic consequence rate within 5 rounds
    diplomatic_consequence_rate: Optional[float] = None
    if dip_rows and dip_ok and has_cities_tsv and has_rounds_tsv:
        city_events_by_seat: Dict[int, List[int]] = defaultdict(list)
        for ce in city_events:
            r_ce = _safe_int(ce.get("round"), 0)
            prev_s = _safe_int(ce.get("previous_seat"), -1)
            new_s = _safe_int(ce.get("new_seat"), -1)
            if prev_s >= 0:
                city_events_by_seat[prev_s].append(r_ce)
            if new_s >= 0:
                city_events_by_seat[new_s].append(r_ce)

        consequential = 0
        for ev in dip_rows:
            r_ev = _safe_int(ev.get("round"), 0)
            actor_a = _safe_int(ev.get("actor_a", ev.get("country_a", ev.get("actor", -1))), -1)
            actor_b = _safe_int(ev.get("actor_b", ev.get("country_b", ev.get("partner", -1))), -1)
            actors = [a for a in (actor_a, actor_b) if a >= 0]
            shifted = False
            for act in actors:
                # 1. Direct city transfer involving actor/partner in [r_ev, r_ev + 5]
                if any(r_ev <= cr <= r_ev + 5 for cr in city_events_by_seat.get(act, ())):
                    shifted = True
                    break
                # 2. City gain/loss or retention stabilization in rounds.tsv within [r_ev, r_ev + 5]
                had_prior_loss = any(
                    _safe_int(rounds_by_seat_round.get((act, rr), {}).get("city_losses"), 0) > 0
                    for rr in range(max(1, r_ev - 3), r_ev + 1)
                )
                post_snaps = [
                    rounds_by_seat_round[(act, rr)]
                    for rr in range(r_ev + 1, r_ev + 6)
                    if (act, rr) in rounds_by_seat_round
                ]
                if any(
                    _safe_int(s.get("city_gains"), 0) > 0 or _safe_int(s.get("city_losses"), 0) > 0
                    for s in post_snaps
                ):
                    shifted = True
                    break
                if had_prior_loss and len(post_snaps) >= 2:
                    held_all = all(
                        _safe_int(s.get("city_losses"), 0) == 0 and _safe_int(s.get("cities"), 0) > 0
                        for s in post_snaps
                    )
                    if held_all:
                        shifted = True
                        break
            if shifted:
                consequential += 1
        diplomatic_consequence_rate = consequential / len(dip_rows)

    # Veteran regiment lineages from unit-lineage.tsv
    veteran_regiment_lineages: Optional[int] = (
        0 if (lineage_ok or not telemetry_present) else None
    )
    if lineage_rows and lineage_ok:
        unit_best: Dict[str, Tuple[int, int]] = {}
        for idx, row in enumerate(lineage_rows):
            uid = str(row.get("unit_identity", row.get("unit_id", row.get("identity", f"row_{idx}")))).strip()
            bf = _safe_int(row.get("battles_fought"), 0)
            cc = _safe_int(row.get("cities_captured"), 0)
            prev_bf, prev_cc = unit_best.get(uid, (0, 0))
            unit_best[uid] = (max(prev_bf, bf), max(prev_cc, cc))
        veteran_regiment_lineages = sum(
            1 for bf, cc in unit_best.values() if bf >= 3 or cc >= 1
        )

    return {
        "narrative_telemetry_present": telemetry_present,
        "causal_arc_continuity": causal_arc_continuity,
        "commander_career_arcs": commander_career_arcs,
        "force_preserved_events": force_preserved_out,
        "diplomatic_consequence_rate": diplomatic_consequence_rate,
        "veteran_regiment_lineages": veteran_regiment_lineages,
    }


def _alive_at_snapshot(row):
    return int(row.get("defeated", 0)) == 0 and (int(row["units"]) != 0 or int(row["cities"]) != 0)

def _command_coverage(folder, seat, native_recording, fields, last, human_ends, settlements, timing, played,
                      round_limit, snapshot_round, *, final_round=None, turn_rows=None, command_bounds=None):
    """Return focal workload, tactical sample, and commands-based offload coverage."""
    step, rnd, country = last
    if not fields:
        return False, False, False
    turns, steps = folder / "country-turns.tsv", folder / "steps.txt"
    total = _safe_int(steps.read_text(encoding="utf-8-sig").strip(), -1) if _file_ends_with_newline(steps) else None
    cmd_terminated = _file_ends_with_newline(folder / "commands.tsv")
    if final_round is None:
        final_round = round_limit
    if snapshot_round:
        played.add(snapshot_round - 1 if snapshot_round == final_round + 1 else snapshot_round)
    if played and rnd:
        played.add(rnd)
    last_round = max(played, default=rnd)
    expected = {int(r["round"]): _safe_int(r.get("settlements"), -1) for r in timing}
    missing_ai = any(settlements[r] < count for r, count in expected.items())
    if not native_recording and not turns.is_file() and total is None and rnd >= last_round and not missing_ai:
        return cmd_terminated and rnd > 0, rnd > 0, cmd_terminated and rnd > 0
    focal = step > 0 and step == total and rnd >= last_round
    interval, corrupt = (_focal_interval_status(turns, seat, total, played, final_round, turn_rows, command_bounds)
                         if turns.is_file() else (None, False))
    if corrupt:
        return False, False, False
    if total is not None and step > total:
        return False, not native_recording and rnd > 0, False
    if interval is not None:
        focal_round, first, end, last_turn_round = interval
        last_round = max(last_round, last_turn_round)
        focal = step >= end or human_ends.get(focal_round, 0) > first
    elif not native_recording or (final_round is not None and 0 < final_round <= rnd):
        # A later country or a focal end in the last played round closes the player turn.
        focal |= bool(played) and rnd == last_round and (country > seat or rnd in human_ends)
    # Eight-column R7 exports historically measure the closed, named opening sample.
    if not native_recording and "delegated" not in fields and rnd == 1 and 1 in human_ends and country == seat:
        return True, True, True
    sampled_events = not turns.is_file() and "sector" not in fields
    if not native_recording and rnd > 0:  # Historical tactical exports score the received rows.
        return focal, True, focal and (sampled_events or (rnd >= last_round and not missing_ai))
    settled = last_round in expected and played.issubset(expected) and settlements == Counter(expected)
    whole = cmd_terminated and focal and (settled or (not timing and step > 0 and step == total))
    return focal, whole, whole


def experience_metrics(folder: Union[Path, str], seat: Optional[int] = None, *,
                       _ledger_coverage: Optional[Dict[str, bool]] = None) -> Dict[str, Any]:
    folder = Path(folder)
    exp = next(records(folder / "experiment.tsv"), {}) if (folder / "experiment.tsv").is_file() else {}
    scenario: Optional[str] = str(exp.get("scenario") or "").strip() or None
    fid_em = _folder_campaign_identity(folder, requested_seat=seat)
    if fid_em.get("sidecar_conflict"):
        raise ValueError(str(fid_em["sidecar_conflict"]))
    if seat is None:
        seat = fid_em["hint_seat"]
        if seat is None:
            raise ValueError(f"Missing seat argument and experiment.tsv in {folder}")
    else:
        if fid_em.get("exp_seat") is not None and int(seat) != int(fid_em["exp_seat"]):
            raise ValueError(f"Requested seat {seat} conflicts with folder experiment.tsv seat {fid_em['exp_seat']} in {folder}")
        if fid_em.get("exp_seat") is None and fid_em.get("ledger_seat") is not None and int(seat) != int(fid_em["ledger_seat"]):
            raise ValueError(f"Requested seat {seat} conflicts with telemetry focal seat {fid_em['ledger_seat']} in {folder}")

    has_cities = (folder / "cities.tsv").is_file()
    has_rounds = (folder / "rounds.tsv").is_file()
    has_timing = (folder / "timing.tsv").is_file()
    has_commands = (folder / "commands.tsv").is_file()
    has_tm = (folder / "theater-metrics.tsv").is_file()
    narrative_files = ("merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv", "unit-lineage.tsv")
    has_any_narrative = any((folder / name).is_file() for name in narrative_files)
    if not (has_cities or has_rounds or has_timing or has_commands or has_tm or has_any_narrative):
        raise FileNotFoundError(f"No observation telemetry ledgers found in {folder}")

    timing_rows = list(records(folder / "timing.tsv")) if has_timing else []
    played_rounds = [int(r["round"]) for r in timing_rows]
    played_set = set(played_rounds)

    city_events = list(records(folder / "cities.tsv")) if has_cities else []
    global_city_rounds = [int(r["round"]) for r in city_events]
    seat_capture_round_tiles = {
        (int(r["round"]), int(r["tile"]))
        for r in city_events
        if int(r["new_seat"]) == seat
    }
    vienna_losses: List[int] = []
    if has_cities and scenario is not None:
        vienna_tile = 6811 if "theater" in scenario else 6809
        vienna_losses = [
            int(r["round"])
            for r in city_events
            if int(r["tile"]) == vienna_tile and int(r["previous_seat"]) == 2
        ]

    round_rows = list(records(folder / "rounds.tsv")) if has_rounds else []
    has_rounds = _has_complete_initial_country_snapshot(folder, round_rows, int(seat), fid_em)
    seat_rows = [r for r in round_rows if int(r["seat"]) == seat] if has_rounds else []
    if has_rounds and not seat_rows:
        raise ValueError(f"No round snapshots for seat {seat} in {folder}")
    attack_kinds = {"3", "10", "attack", "steady_attack"}
    move_kinds = {"1", "move"}
    active_by_seat_round: Counter[Tuple[int, int]] = Counter()
    seat_attack_rounds: set[int] = set()
    global_attack_rounds: set[int] = set()
    has_tactical_class = has_context_flags = file_has_independent_obs = False
    human_cmds_by_round: Counter[int] = Counter()
    human_total_cmds = human_high_leverage_cmds = seat_delegated_cmds = 0
    command_bounds: Dict[Tuple[int, int], Tuple[int, int]] = {}
    last_command = (0, 0, -1)
    human_ends = {}
    settlements: Counter[int] = Counter()
    cmd_fields = set()

    commands_path = folder / "commands.tsv"
    if has_commands:
        cmd_fields = set(_tsv_fieldnames(commands_path))
        has_tactical_class = "tactical_class" in cmd_fields
        has_context_flags = "context_flags" in cmd_fields
        has_delegated_col = "delegated" in cmd_fields

        tactical_counts: Counter[str] = Counter()
        seat_tactical_counts: Counter[str] = Counter()
        withdraw_total = withdraw_adverse_obs = withdraw_adverse_legacy = 0
        siege_total = siege_fortified_obs = siege_fortified_legacy = 0
        encirc_total = encirc_exposed_obs = encirc_exposed_legacy = 0

        for row in records(commands_path):
            rnd = int(row["round"])
            raw_kind = row["kind"].strip()
            norm_kind = COMMAND_KIND_NORMALIZE.get(raw_kind, raw_kind.lower())
            cmd_seat = int(row["seat"])
            step = _safe_int(row.get("step"))
            last_command = (step, rnd, cmd_seat)
            first, last = command_bounds.get((rnd, cmd_seat), (step, step))
            command_bounds[rnd, cmd_seat] = (min(first, step), max(last, step))
            is_delegated = (row.get("delegated", "").strip().lower() in ("1", "true", "yes")
                            if has_delegated_col else raw_kind.isdigit())
            if is_delegated:
                settlements[rnd] += 1
            elif cmd_seat == seat and norm_kind == "end":
                human_ends[rnd] = step
            is_stationary_move = raw_kind in move_kinds and row["source"] == row["target"]

            if raw_kind in attack_kinds:
                global_attack_rounds.add(rnd)
                if cmd_seat == seat:
                    seat_attack_rounds.add(rnd)

            if norm_kind != "end" and not is_stationary_move:
                active_by_seat_round[(cmd_seat, rnd)] += 1

            # Dim 2 — Tactical Diversity
            flags = _parse_flag_tokens(row.get("context_flags")) if has_context_flags else set()
            tclass = str(row.get("tactical_class", "")).strip().lower() if has_tactical_class else ""
            if not file_has_independent_obs and ("v6_obs" in flags or any(tok.startswith("obs_") for tok in flags)):
                file_has_independent_obs = True

            if has_tactical_class:
                if tclass in TACTICAL_CLASS_SET:
                    tactical_counts[tclass] += 1
                    if cmd_seat == seat:
                        seat_tactical_counts[tclass] += 1
                    if tclass == "fighting_withdrawal":
                        withdraw_total += 1
                        if "obs_low_hp" in flags or "obs_outnumbered" in flags:
                            withdraw_adverse_obs += 1
                        if flags & ADVERSE_CONTEXT_TOKENS:
                            withdraw_adverse_legacy += 1
                    elif tclass == "siege_breach":
                        siege_total += 1
                        if "obs_fortified_site" in flags:
                            siege_fortified_obs += 1
                        if flags & FORTIFIED_CONTEXT_TOKENS:
                            siege_fortified_legacy += 1
                    elif tclass == "encirclement_flank":
                        encirc_total += 1
                        if "obs_geometric_pincer" in flags:
                            encirc_exposed_obs += 1
                        if flags & EXPOSED_CONTEXT_TOKENS:
                            encirc_exposed_legacy += 1
            else:
                if norm_kind in LEGACY_COARSE_KIND_SET and not is_stationary_move:
                    tactical_counts[norm_kind] += 1
                    if cmd_seat == seat:
                        seat_tactical_counts[norm_kind] += 1

            # Dim 9 — Cognitive / Micro Burden for focal seat
            if cmd_seat == seat and norm_kind != "end" and not is_stationary_move:
                if is_delegated:
                    seat_delegated_cmds += 1
                else:
                    human_cmds_by_round[rnd] += 1
                    human_total_cmds += 1
                    if has_tactical_class or has_context_flags:
                        is_hl = (
                            tclass in TACTICAL_CLASS_SET
                            or norm_kind in HIGH_LEVERAGE_KINDS
                            or bool(flags & HIGH_LEVERAGE_CONTEXT_TOKENS)
                        )
                    else:
                        tgt_tile = _safe_int(row.get("target"), -1)
                        is_hl = (
                            norm_kind in HIGH_LEVERAGE_KINDS
                            or (norm_kind == "move" and (rnd, tgt_tile) in seat_capture_round_tiles)
                        )
                    if is_hl:
                        human_high_leverage_cmds += 1

        withdraw_adverse = withdraw_adverse_obs if file_has_independent_obs else withdraw_adverse_legacy
        siege_fortified = siege_fortified_obs if file_has_independent_obs else siege_fortified_legacy
        encirc_exposed = encirc_exposed_obs if file_has_independent_obs else encirc_exposed_legacy
    snapshot_rounds = [int(r["round"]) for r in round_rows if r["seat"] == round_rows[0]["seat"]]
    command_rounds = {rnd for rnd, _ in command_bounds}
    max_cmd_round = max(command_rounds, default=0)
    theater_path = folder / "theater-metrics.tsv"
    theater_rows = list(records(theater_path)) if has_tm else []
    turns_path = folder / "country-turns.tsv"
    turn_rows = list(records(turns_path)) if turns_path.is_file() else []
    recorded = _is_recorded_campaign(folder, fid_em, exp, file_has_independent_obs)
    tm_counts = Counter(int(row["seat"]) for row in theater_rows)
    max_tm_r = max((int(row["round"]) for row in theater_rows), default=0)
    horizon_rounds = set(played_rounds).union(command_rounds, global_city_rounds)
    horizon_rounds.update(r for row in turn_rows if (r := _safe_int(row.get("round"))) > 0)
    round_limit = _safe_int(exp.get("observation_rounds"))
    other_seats = {country for _, country in command_bounds} | set(tm_counts)
    other_seats.update(s for row in turn_rows if 0 <= (s := _safe_int(row.get("country"), -1)) < 32)
    final_round = fid_em["final_played_round"]
    final_snap_complete = has_rounds and _has_complete_terminal_country_snapshot(
        folder, round_rows, played_rounds=played_rounds if has_timing else None,
        max_cmd_round=max_cmd_round or None, city_events=city_events if has_cities else None,
    )
    closing_ok = _closing_snapshot_witness(
        folder, round_rows, snapshot_rounds, theater_rows, turn_rows, round_limit, final_snap_complete)
    if len(snapshot_rounds) >= 2 and closing_ok:
        if final_round is None or snapshot_rounds[-2] <= final_round <= snapshot_rounds[-1]:
            final_round = snapshot_rounds[-2]
    comparison_complete = (
        has_rounds and (not recorded or (_file_ends_with_newline(folder / "rounds.tsv") and closing_ok))
        and (not tm_counts or (bool(snapshot_rounds) and snapshot_rounds[-1] >= max_tm_r and len(snapshot_rounds) >= max(tm_counts.values())))
        and _complete_comparison_snapshots(
            folder, round_rows, fid_em, other_seats, horizon_rounds, final_round, round_limit,
            max(last_command[0], _safe_int(turn_rows[-1].get("next_step")) if turn_rows else 0)))
    horizon_rounds.update(snapshot_rounds[:-1])
    bound = round_limit if final_round is None else final_round
    if final_round:
        horizon_rounds.add(final_round)
    # Both snapshot ledgers emit the terminal position, even at the next opening.
    for reached in {int(row["round"]) for row in theater_rows}.union(snapshot_rounds):
        horizon_rounds.add(reached - 1 if bound and reached == bound + 1 else reached)
    # Independent observation flags identify the settlement-based tactical estimator
    # even on recordings predating the campaign identity columns.
    settlement_tape = fid_em["native_recording"] or (recorded and file_has_independent_obs)
    focal_commands, tactical_sample, complete_commands = _command_coverage(
        folder, seat, settlement_tape, cmd_fields, last_command, human_ends, settlements,
        timing_rows, horizon_rounds, round_limit, max(snapshot_rounds, default=0), final_round=bound, turn_rows=turn_rows,
        command_bounds=command_bounds if "step" in cmd_fields else None)
    snapshot_complete = comparison_complete
    timing_complete = (bool(played_rounds) and horizon_rounds.issubset(played_set)
                       and (_file_ends_with_newline(folder / "timing.tsv") or not recorded)
                       and all(b == a + 1 for a, b in zip(played_rounds, played_rounds[1:])))
    # Theater counters can use the complete opening rosters even while a compatible timing prefix arrives.
    snapshot_played = snapshot_rounds[:-1] if snapshot_complete else []
    theater_played = played_set if timing_complete else (
        set(snapshot_played) if played_rounds == snapshot_played[:len(played_rounds)] else set())
    campaign_complete = timing_complete
    if not has_timing and snapshot_played and horizon_rounds.issubset(snapshot_played):
        # Successive certified openings and their terminal block delimit every played round.
        played_rounds = snapshot_played
        played_set = set(played_rounds)
        campaign_complete = True
    theater_complete = ((_file_ends_with_newline(theater_path) or not recorded)
                        and _theater_coverage(theater_rows, horizon_rounds,
                                              snapshot_rounds[-1] if recorded and snapshot_complete else None,
                                              fid_em["snapshot_seats"], recorded))
    cities_complete = (has_cities and (_file_ends_with_newline(folder / "cities.tsv") or not recorded)
                       and (_cities_cover_snapshots(city_events, round_rows) if snapshot_complete else
                            not recorded and not (folder / "rounds.tsv").is_file()))
    win_transfers: Optional[int] = None
    if campaign_complete and cities_complete:
        window = played_rounds[-50:]
        win_transfers = sum(window[0] <= r <= window[-1] for r in global_city_rounds)
    if _ledger_coverage is not None:
        _ledger_coverage.update(timing=timing_complete, rounds=final_snap_complete, snapshot=snapshot_complete, tm=theater_complete,
                                cities=cities_complete and (snapshot_complete or not horizon_rounds),
                                commands=bool(tactical_sample and max_cmd_round >= max(horizon_rounds, default=0)
                                              and (not settlement_tape or complete_commands)),
                                archived_tactical_sample=not settlement_tape, focal_commands=focal_commands,
                                before_focal_end=any(_safe_int(row.get("country"), -1) == seat
                                                     and _safe_int(row.get("next_step")) > last_command[0] for row in turn_rows))
    has_commands = tactical_sample and max_cmd_round > 0
    if has_commands:
        if has_tactical_class:
            tactical_schema = "wave4"
            tactical_class_counts = {c: int(tactical_counts.get(c, 0)) for c in TACTICAL_CLASSES}
            seat_tclass_counts = {c: int(seat_tactical_counts.get(c, 0)) for c in TACTICAL_CLASSES}
            k_classes = len(TACTICAL_CLASSES)
            w_rate = (withdraw_adverse / withdraw_total) if withdraw_total > 0 else None
            s_rate = (siege_fortified / siege_total) if siege_total > 0 else None
            e_rate = (encirc_exposed / encirc_total) if encirc_total > 0 else None
            valid_app = [r for r in (w_rate, s_rate, e_rate) if r is not None]
            tactical_appropriateness = {
                "withdrawal_adverse_rate": w_rate,
                "siege_fortified_rate": s_rate,
                "encirclement_exposed_rate": e_rate,
                "overall_appropriateness": (sum(valid_app) / len(valid_app)) if valid_app else None,
            }
        else:
            tactical_schema = "legacy"
            tactical_class_counts = {c: int(tactical_counts.get(c, 0)) for c in LEGACY_COARSE_KINDS}
            seat_tclass_counts = {c: int(seat_tactical_counts.get(c, 0)) for c in LEGACY_COARSE_KINDS}
            k_classes = len(LEGACY_COARSE_KINDS)
            tactical_appropriateness = {
                "withdrawal_adverse_rate": None,
                "siege_fortified_rate": None,
                "encirclement_exposed_rate": None,
                "overall_appropriateness": None,
            }

        tot_tac = sum(tactical_class_counts.values())
        tactical_entropy = normalized_shannon_entropy(tactical_class_counts, k_classes)
        dead_tactic_rate = (
            sum(1 for v in tactical_class_counts.values() if (v / tot_tac) < 0.01) / k_classes
            if tot_tac > 0
            else 1.0
        )
        tot_seat_tac = sum(seat_tclass_counts.values())
        seat_tactical_entropy = normalized_shannon_entropy(seat_tclass_counts, k_classes)
        seat_dead_tactic_rate = (
            sum(1 for v in seat_tclass_counts.values() if (v / tot_seat_tac) < 0.01) / k_classes
            if tot_seat_tac > 0
            else 1.0
        )
    else:
        tactical_schema = tactical_class_counts = None
        tactical_appropriateness = {
            "withdrawal_adverse_rate": None,
            "siege_fortified_rate": None,
            "encirclement_exposed_rate": None,
            "overall_appropriateness": None,
        }
        tactical_entropy = dead_tactic_rate = None
        seat_tactical_entropy = seat_dead_tactic_rate = None

    rounds_by_seat_round: Dict[Tuple[int, int], Dict[str, str]] = {}
    longest: Optional[int] = None
    cityless_countries_count: Optional[int] = None
    first_effective_contact = first_seat_contact = None
    idle_non_prep_out: Optional[int] = None
    idle_non_prep_ratio: Optional[float] = None
    all_belligerent_idle_ratio: Optional[float] = None
    lead_changes_per_30r = global_lead_changes_per_30r = None
    player_won: Optional[bool] = None
    eventual_winner: Optional[int] = None
    ludii_drama: Optional[float] = None
    max_comeback_deficit: Optional[float] = None
    swing_volatility = surge_territorial_coupling = None
    alive_seat_rounds: List[int] = []
    initial_cities = final_cities = None
    seat_city_gains = seat_city_losses = None
    seat_units_created = seat_units_removed = None
    final_gold = final_industry = final_food = None

    if has_rounds:
        exchanges: Dict[int, int] = {}
        power_by_round: Dict[int, Dict[int, float]] = defaultdict(dict)
        combat_agg_by_round: Dict[int, List[int]] = defaultdict(lambda: [0, 0, 0, 0])
        seats_snap: Dict[int, Dict[str, str]] = {}

        for row in round_rows:
            rnd = int(row["round"])
            c_seat = int(row["seat"])
            seats_snap[c_seat] = row
            rounds_by_seat_round[(c_seat, rnd)] = row
            c_losses = int(row["city_losses"])
            exchanges[rnd] = exchanges.get(rnd, 0) + c_losses
            power_by_round[rnd][c_seat] = _power_index(int(row["cities"]), int(row["strength"]))
            agg = combat_agg_by_round[rnd]
            agg[0] += int(row["kills"])
            agg[1] += int(row["units_removed"])
            agg[2] += int(row["city_gains"])
            agg[3] += c_losses

        final_snap_round = max(power_by_round)
        cityless_countries_count = sum(
            1 for r_k in seats_snap.values() if int(r_k["cities"]) == 0 and int(r_k["units"]) > 0
        ) if snapshot_complete else None
        if final_snap_complete:
            player_won = _verified_endgame_player_won(folder, final_snap_round, win_transfers, _snap_verified=True)

        l_streak = cur_streak = 0
        for rnd in sorted(exchanges)[1:]:
            cur_streak = 0 if exchanges[rnd] else cur_streak + 1
            l_streak = max(l_streak, cur_streak)
        longest = l_streak if snapshot_complete else None
        if has_commands:
            seat_contact_rounds = set(seat_attack_rounds)
            for row in seat_rows:
                rnd = int(row["round"])
                if int(row["city_gains"]) > 0 or int(row["city_losses"]) > 0 or int(row["kills"]) > 0:
                    seat_contact_rounds.add(rnd)
            first_seat_contact = min(seat_contact_rounds) if seat_contact_rounds else None
            if has_cities:
                global_contact_candidates = set(global_attack_rounds) | set(global_city_rounds)
                first_effective_contact = min(global_contact_candidates) if global_contact_candidates else None

        sorted_snap_rounds = sorted(power_by_round.keys())
        if final_snap_complete:
            if player_won is True:
                eventual_winner = seat
            else:
                eventual_winner = max(power_by_round[sorted_snap_rounds[-1]].items(), key=lambda kv: (kv[1], -kv[0]))[0]

    if comparison_complete:
        delta_focal: List[float] = []
        delta_winner: List[float] = []
        for rnd in sorted_snap_rounds:
            ps = power_by_round[rnd]
            pf = ps.get(seat, 0.0)
            other_active = [v for k, v in ps.items() if k != seat and v > 0.0]
            other_ref = (sum(other_active) / len(other_active) if other_active else
                         max((v for k, v in ps.items() if k != seat), default=0.0))
            denom_f = pf + other_ref
            delta_focal.append((pf - other_ref) / denom_f if denom_f > 1e-9 else 0.0)

            if eventual_winner is not None:
                pw = ps.get(eventual_winner, 0.0)
                rival_w = max((v for k, v in ps.items() if k != eventual_winner), default=0.0)
                denom_w = pw + rival_w
                delta_winner.append((pw - rival_w) / denom_w if denom_w > 1e-9 else 0.0)

        n_played = len(played_rounds) if campaign_complete else 0
        if n_played and not has_timing:
            # The snapshot-only lead series has one observation per distinct round.
            n_played = max(1, len(sorted_snap_rounds) - 1)
        if n_played:
            lead_changes_per_30r = _count_sign_flips(delta_focal, 0.01) * (30.0 / n_played)
        if eventual_winner is not None:
            if n_played:
                global_lead_changes_per_30r = _count_sign_flips(delta_winner, 0.01) * (30.0 / n_played)
            deficit_rounds = [-d for d in delta_winner if d < -1e-9]
            ludii_drama = (sum(math.sqrt(x) for x in deficit_rounds) / len(deficit_rounds)) if deficit_rounds else 0.0
            max_comeback_deficit = max(deficit_rounds) if deficit_rounds else 0.0

        focal_diffs = [b - a for a, b in zip(delta_focal, delta_focal[1:])]
        swing_volatility = statistics.stdev(focal_diffs) if len(focal_diffs) >= 2 else 0.0

        combat_intensity_series: List[float] = []
        city_transfer_series: List[float] = []
        for idx in range(1, len(sorted_snap_rounds)):
            prev_agg = combat_agg_by_round[sorted_snap_rounds[idx - 1]]
            cur_agg = combat_agg_by_round[sorted_snap_rounds[idx]]
            kills_delta = max(0, cur_agg[0] - prev_agg[0])
            combat_intensity_series.append(float(kills_delta + cur_agg[1]))
            city_transfer_series.append(float(cur_agg[2] + cur_agg[3]))

        if len(city_transfer_series) >= 3:
            transfers_2r = [
                city_transfer_series[i] + city_transfer_series[i + 1]
                for i in range(len(city_transfer_series) - 1)
            ]
            surge_territorial_coupling = pearson_r(combat_intensity_series[:-1], transfers_2r)
        elif len(city_transfer_series) >= 2:
            surge_territorial_coupling = pearson_r(combat_intensity_series, city_transfer_series)
        else:
            surge_territorial_coupling = 0.0

    if has_rounds:
        seat_by_round = {int(r["round"]): r for r in seat_rows}
        opening_by_round = {int(r["round"]): r for r in reversed(seat_rows)}
        eval_round_seq = played_rounds if has_timing else sorted(played_set)
        idle_non_prep = 0
        for rnd in eval_round_seq:
            snap = seat_by_round.get(rnd)
            if not snap or not _alive_at_snapshot(snap):
                continue
            alive_seat_rounds.append(rnd)
            if has_commands and active_by_seat_round.get((seat, rnd), 0) == 0 and int(snap["mission"]) not in (1, 2):
                idle_non_prep += 1
        if has_commands and (complete_commands or not recorded) and campaign_complete and played_set.issubset(seat_by_round):
            idle_non_prep_out = idle_non_prep
            idle_non_prep_ratio = idle_non_prep / max(1, len(alive_seat_rounds))
            all_surviving_cr = 0
            all_idle_cr = 0
            for (c_seat, rnd), snap in rounds_by_seat_round.items():
                if rnd not in played_set:
                    continue
                if not _alive_at_snapshot(snap):
                    continue
                all_surviving_cr += 1
                if active_by_seat_round.get((c_seat, rnd), 0) == 0 and int(snap["mission"]) not in (1, 2):
                    all_idle_cr += 1
            all_belligerent_idle_ratio = all_idle_cr / max(1, all_surviving_cr) if snapshot_complete else None

        final = seat_rows[-1]
        initial_cities = int(seat_rows[0]["cities"])
        final_cities = int(final["cities"])
        seat_city_gains = sum(int(r["city_gains"]) for r in seat_rows)
        seat_city_losses = sum(int(r["city_losses"]) for r in seat_rows)
        seat_units_created = sum(int(r["units_created"]) for r in seat_rows)
        seat_units_removed = sum(int(r["units_removed"]) for r in seat_rows)
        final_gold = int(final["gold"])
        final_industry = int(final["industry"])
        final_food = int(final["food"])

    early_rounds = sum(1 for r in played_rounds if 1 <= r <= 10)
    mid_rounds = sum(1 for r in played_rounds if 11 <= r <= 25)
    late_rounds = sum(1 for r in played_rounds if r >= 26)
    early_mid_late_transfer_rates: Optional[Dict[str, float]]
    late_choke_ratio: Optional[float]
    decisive_breakthrough_rate: Optional[float]
    if cities_complete and campaign_complete:
        early_x = mid_x = late_x = 0
        full_city_control: Dict[int, List[int]] = {}
        for ce in city_events:
            r_ce = int(ce["round"])
            if 1 <= r_ce <= 10:
                early_x += 1
            elif 11 <= r_ce <= 25:
                mid_x += 1
            elif r_ce >= 26:
                late_x += 1
            tile = int(ce["tile"])
            prev_s = int(ce["previous_seat"])
            new_s = int(ce["new_seat"])
            if tile not in full_city_control:
                full_city_control[tile] = [prev_s]
            full_city_control[tile].append(new_s)

        early_rate = early_x / early_rounds if early_rounds > 0 else 0.0
        mid_rate = mid_x / mid_rounds if mid_rounds > 0 else 0.0
        late_rate = late_x / late_rounds if late_rounds > 0 else 0.0
        early_mid_late_transfer_rates = {
            "early_r1_10": early_rate,
            "mid_r11_25": mid_rate,
            "late_r26_plus": late_rate,
        }
        late_choke_ratio = (
            (late_rate / max(0.05, early_rate)) if late_rounds > 0 else None
        )
        total_city_transfers = len(city_events)
        unique_cities_changed = sum(1 for owners in full_city_control.values() if owners[0] != owners[-1])
        decisive_breakthrough_rate = (
            (unique_cities_changed / max(1, total_city_transfers))
            if total_city_transfers > 0
            else 0.0
        )
    else:
        early_mid_late_transfer_rates = None
        late_choke_ratio = None
        decisive_breakthrough_rate = None

    # Theater metrics + Dim 9 delegation offload
    opening_doctrine = ""
    directive_rounds = reserve_assignment_rounds = support_grant_rounds = None
    honors_count = dip_events = None
    delegation_offload_ratio = (
        seat_delegated_cmds / max(1, human_total_cmds + seat_delegated_cmds)
        if focal_commands and complete_commands else None
    )
    delegation_source = "commands_fallback"

    if has_tm:
        t_fields = set(_tsv_fieldnames(theater_path))
        t_rows = [r for r in theater_rows if int(r["seat"]) == seat]
        theater_units = {"player_sector_units", "delegated_units"}.issubset(t_fields)
        if theater_units or not {"round", "seat", "doctrine"}.issubset(t_fields):
            delegation_source = "theater_metrics"
            delegation_offload_ratio = None
        if t_rows:
            opening_doctrine = t_rows[0]["doctrine"]
        # R7 theater rows without unit counters export committed directive and grant
        # counts as lower bounds. Frozen archives use them to reject smaller submissions.
        legacy_counts = t_rows and not theater_units and not fid_em["native_recording"]
        if t_rows and (theater_complete or legacy_counts):
            played_t = [r for r in t_rows if int(r["round"]) in theater_played]
            if theater_played:
                directive_rounds = sum(1 for r in played_t if int(r["directive_count"]) > 0)
                reserve_assignment_rounds = sum(1 for r in played_t if int(r["assigned_reserves"]) > 0)
                support_grant_rounds = sum(
                    1 for r in played_t if int(r["support_money"]) > 0 or int(r["support_industry"]) > 0
                )
            if theater_complete:
                honors_count = max(int(r["honors_count"]) for r in t_rows)
                dip_events = max(int(r["diplomatic_events"]) for r in t_rows)
            if theater_units and theater_played:
                sum_player_u = sum(_safe_int(r.get("player_sector_units"), 0) for r in played_t)
                sum_del_u = sum(_safe_int(r.get("delegated_units"), 0) for r in played_t)
                delegation_offload_ratio = (
                    (sum_del_u / max(1, sum_player_u + sum_del_u))
                    if (sum_player_u + sum_del_u) > 0
                    else 0.0
                )
    if has_rounds and focal_commands and timing_complete and played_set.issubset(seat_by_round):
        apt_series = [human_cmds_by_round[rnd] for rnd in played_rounds if _alive_at_snapshot(opening_by_round[rnd])]
        human_apt_median: Optional[float] = float(statistics.median(apt_series)) if apt_series else 0.0
        human_apt_p95: Optional[float] = float(_percentile(apt_series, 95)) if apt_series else 0.0
    else:
        human_apt_median = human_apt_p95 = None

    leverage_evidence = has_cities or has_tactical_class or has_context_flags
    high_leverage_decision_ratio = (
        human_high_leverage_cmds / max(1, human_total_cmds) if focal_commands and leverage_evidence else None
    )

    # Dim 8 — Historical Immersion / Emergent Narrative
    expected_next_uid = fid_em["final_next_unit_identity"] or (
        (fid_em["init_next_unit_identity"] + sum(int(r["units_created"]) for r in round_rows))
        if (fid_em.get("init_next_unit_identity") is not None and snapshot_complete) else None)
    narrative = _compute_narrative_metrics(
        folder, city_events, rounds_by_seat_round, has_cities_tsv=cities_complete, has_rounds_tsv=snapshot_complete,
        recorded=recorded, horizon=max(horizon_rounds, default=0), theater=theater_rows if theater_complete else (),
        coverage=_ledger_coverage, next_unit_identity=expected_next_uid, save_counts=fid_em.get("final_narrative_counts"),
    )

    plan_p95 = [int(r["planning_p95_us"]) for r in timing_rows]
    settle_p95 = [int(r["settle_p95_us"]) for r in timing_rows]
    elapsed_ms = [int(r["elapsed_ms"]) for r in timing_rows]

    return {
        "precision_mode": "float64_unrounded",
        "observation_dir": str(folder),
        # --- Preserved original keys (100% backward compatible) ---
        "scenario": scenario,
        "seat": seat,
        "played_rounds": len(played_rounds) if campaign_complete else None,
        "first_effective_contact_round": first_effective_contact,
        "first_seat_contact_round": first_seat_contact,
        "idle_non_prep_rounds": idle_non_prep_out,
        "opening_doctrine": opening_doctrine or None,
        "directive_rounds": directive_rounds,
        "reserve_assignment_rounds": reserve_assignment_rounds,
        "support_grant_rounds": support_grant_rounds,
        "honors_count": honors_count if has_tm else None,
        "diplomatic_event_count": dip_events if has_tm else None,
        "initial_cities": initial_cities,
        "final_cities": final_cities,
        "seat_city_gains": seat_city_gains,
        "seat_city_losses": seat_city_losses,
        "seat_units_created": seat_units_created,
        "seat_units_removed": seat_units_removed,
        "final_gold": final_gold,
        "final_industry": final_industry,
        "final_food": final_food,
        "vienna_first_loss_round": (min(vienna_losses) if vienna_losses else None) if (has_cities and scenario is not None) else None,
        "city_transfers_window": win_transfers,
        "longest_rounds_without_city_loss": longest,
        "cityless_countries_count": cityless_countries_count,
        "planning_p95_us_median": (int(statistics.median(plan_p95)) if plan_p95 else 0) if has_timing else None,
        "planning_p95_us_max": (max(plan_p95) if plan_p95 else 0) if has_timing else None,
        "settle_p95_us_median": (int(statistics.median(settle_p95)) if settle_p95 else 0) if has_timing else None,
        "round_elapsed_ms_median": (int(statistics.median(elapsed_ms)) if elapsed_ms else 0) if has_timing else None,
        "round_elapsed_ms_p95": _percentile(elapsed_ms, 95) if has_timing else None,
        # --- Dim 2: Tactical Diversity ---
        "tactical_schema": tactical_schema,
        "tactical_entropy": tactical_entropy,
        "dead_tactic_rate": dead_tactic_rate,
        "tactical_class_counts": tactical_class_counts,
        "tactical_appropriateness": tactical_appropriateness,
        "seat_tactical_entropy": seat_tactical_entropy,
        "seat_dead_tactic_rate": seat_dead_tactic_rate,
        # --- Dim 3: Battle Tension / Drama ---
        "player_won": player_won,
        "lead_changes_per_30r": lead_changes_per_30r,
        "global_lead_changes_per_30r": global_lead_changes_per_30r,
        "eventual_winner_seat": eventual_winner,
        "ludii_drama": ludii_drama,
        "max_comeback_deficit": max_comeback_deficit,
        "swing_volatility": swing_volatility,
        "surge_territorial_coupling": surge_territorial_coupling,
        # --- Dim 4: War Pacing ---
        "idle_non_prep_ratio": idle_non_prep_ratio,
        "all_belligerent_idle_ratio": all_belligerent_idle_ratio,
        "early_mid_late_transfer_rates": early_mid_late_transfer_rates,
        "late_choke_ratio": late_choke_ratio,
        "decisive_breakthrough_rate": decisive_breakthrough_rate,
        # --- Dim 8: Historical Immersion / Emergent Narrative ---
        **narrative,
        # --- Dim 9: Cognitive / Micro Burden ---
        "delegation_offload_ratio": delegation_offload_ratio,
        "delegation_source": delegation_source,
        "human_apt_median": human_apt_median,
        "human_apt_p95": human_apt_p95,
        "high_leverage_decision_ratio": high_leverage_decision_ratio,
    }
