"""Observation ledger checks, multi-seed observatory and synthetic campaign builder."""
from __future__ import annotations

from collections import Counter
import csv
from pathlib import Path
import statistics
from typing import Any, Dict, Optional, Sequence, Tuple, Union

from .cohorts_skill_replay import compute_replayability_metrics
from .io_and_identity import TACTICAL_CLASSES, round


def _command_coverage(folder, seat, native_recording, fields, last, human_ends, settlements, timing, played,
                      round_limit, snapshot_round, *, final_round=None, turn_rows=None, command_bounds=None, recorded=False):
    """Return focal workload, tactical sample, and commands-based offload coverage."""
    from .combat_and_endgame import _file_ends_with_newline
    from .io_and_identity import _safe_int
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
    has_closed_bound = not recorded or (final_round is not None and 0 < final_round <= rnd)
    if has_closed_bound and not native_recording and not turns.is_file() and total is None and rnd >= last_round and not missing_ai:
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
    elif (not recorded and not native_recording) or (final_round is not None and 0 < final_round <= rnd):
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


def _focal_interval_status(turns, seat, total, played, final_round, turn_rows, command_bounds=None, *, allow_split=False):
    """Return (interval, corrupt). A valid prefix may end before the focal turn."""
    from .io_and_identity import records, _tsv_fieldnames

    end, last_round, last_country = 0, 0, -1
    focal = (0, 0, 0)
    covered_rounds = set()
    intervals = {}
    for row in records(turns) if turn_rows is None else turn_rows:
        try:
            rnd, country, first, following = (int(row[k]) for k in ("round", "country", "first_step", "next_step"))
        except (KeyError, TypeError, ValueError):
            return None, True
        if first != end or following <= first or rnd < 1 or not 0 <= country < 32:
            return None, True
        split = allow_split and rnd == last_round and country == last_country
        if last_round and not (rnd == last_round + 1 or (rnd == last_round and country > last_country) or split):
            return None, True
        if split:
            first = intervals[rnd, country][0]
        intervals[rnd, country] = (first, following)
        end, last_round, last_country = following, rnd, country
        covered_rounds.add(rnd)
        if country == seat:
            focal = (rnd, first, end)
    if not intervals:
        header = _tsv_fieldnames(turns)
        required = {"round", "country", "first_step", "next_step"}
        return None, bool(header and (not required.issubset(header) or len(header) != len(set(header))))
    if total is not None and end > total:
        return None, True
    # The recorder increments the step after opening a turn, and closes it after the last command.
    for key, (first_cmd, last_cmd) in (command_bounds or {}).items():
        if key in intervals:
            start, stop = intervals[key]
            if first_cmd <= start or last_cmd > stop:
                return None, True
        elif key <= (last_round, last_country) or first_cmd <= end:
            return None, True
    if not played.issubset(covered_rounds) or (not played and total is None):
        return None, False
    bound = max(played, default=0) if final_round is None else final_round
    if end != total and (not played or last_round != bound or last_country < seat):
        return None, False
    return (*focal, last_round), False


def _complete_comparison_snapshots(folder, rows, identity, other_seats, played, final_round, round_limit, end):
    """Verify one complete roster per opening and one closing roster, including same-round victories."""
    if not rows:
        return False
    first = int(rows[0]["round"])
    if identity["init_round"] is not None and first != identity["init_round"]:
        return False
    expected = identity["snapshot_seats"]
    if expected is None:
        if "focal_seat" in rows[0] and identity["scenario"] in ("world1805-v3.btl", "world1805-theater.btl"):
            expected = set(range(32))
        else:
            expected = {int(row["seat"]) for row in rows} | other_seats
    expected = set(expected)
    width = len(expected)
    if not width or len(rows) % width or len(rows) < 2 * width:
        return False
    block_rounds = []
    for start in range(0, len(rows), width):
        block = rows[start:start + width]
        rnd = int(block[0]["round"])
        if any(int(row["round"]) != rnd for row in block) or {int(row["seat"]) for row in block} != expected:
            return False
        block_rounds.append(rnd)
    openings, closing = block_rounds[:-1], block_rounds[-1]
    if openings != list(range(first, first + len(openings))) or closing not in (openings[-1], openings[-1] + 1):
        return False
    horizon = max(played, default=first)
    if final_round is not None:
        horizon = max(horizon, final_round)
    elif end and closing != openings[-1] and round_limit > horizon:
        from .combat_and_endgame import _file_ends_with_newline
        steps = folder / "steps.txt"
        if _file_ends_with_newline(steps) and steps.read_text("utf-8-sig").strip() == str(end):
            horizon = round_limit
    return (not played or min(played) >= first) and len(block_rounds) >= horizon - first + 2


def _is_recorded_campaign(folder: Path, fid_em: Dict[str, Any], exp: Dict[str, Any], file_has_independent_obs: bool) -> bool:
    from .combat_and_endgame import _has_real_save_file
    exp_content = str(exp.get("content") or "").strip()
    fin_p = folder / "final.ew4save"
    if exp_content == "synth" or (fin_p.is_file() and fin_p.read_bytes()[:8] == b"EW4SYNTH"):
        return False
    return (
        fid_em["native_recording"] or fid_em["snapshot_seats"] is not None or _has_real_save_file(folder)
        or file_has_independent_obs or (folder / "country-turns.tsv").is_file() or (folder / "isolated-forces.tsv").is_file()
        or (len(exp_content) == 64 and all(c in "0123456789abcdefABCDEF" for c in exp_content))
    )


def _auxiliary_horizon_bounds(folder: Path, first_round: int) -> Tuple[set[int], int]:
    from .io_and_identity import _safe_int, records
    played_h: set[int] = set()
    max_aux = 0
    for fname in ("merit-ledger.tsv", "isolated-forces.tsv", "honors.tsv", "diplomacy-events.tsv"):
        fp = folder / fname
        if fp.is_file():
            for row in records(fp):
                if (r := _safe_int(row.get("round"), 0)) > 0:
                    max_aux = max(max_aux, r)
                    if r > first_round:
                        played_h.add(r - 1)
    return played_h, max_aux


def _closing_snapshot_witness(
    folder: Path, round_rows, snapshot_rounds, theater_rows, turn_rows, round_limit: int,
    final_snap_complete: bool, *, timing_rows=(), seat: int = 0, horizon_round: Optional[int] = None,
    closing_round: Optional[int] = None, domination: int = 0, expected_seats=None,
) -> bool:
    from .combat_and_endgame import _decode_ew4save_summary, _file_ends_with_newline, _has_real_save_file, _snapshot_matches_save
    from .io_and_identity import _safe_int
    if horizon_round is None:
        if len(snapshot_rounds) < 2:
            return final_snap_complete
        closing_round = snapshot_rounds[-1]
        horizon_round = snapshot_rounds[-1] if snapshot_rounds[-1] == snapshot_rounds[-2] else snapshot_rounds[-2]
    if horizon_round <= 0:
        return False
    steps_p, turns_p = folder / "steps.txt", folder / "country-turns.tsv"
    unclosed_steps = steps_p.is_file() and not _file_ends_with_newline(steps_p)
    rec_st = _safe_int(steps_p.read_text("utf-8-sig").strip(), -2) if (steps_p.is_file() and not unclosed_steps) else -1
    if rec_st == -2:
        return False
    ai_ticks = sum(
        _safe_int(r.get("planning_ticks"), 0) + _safe_int(r.get("settlements"), 0)
        for r in timing_rows if _safe_int(r.get("round"), 0) <= horizon_round
    )
    seat_set = set(expected_seats) if expected_seats else {int(x["seat"]) for x in round_rows}
    width = len(seat_set)
    if rec_st >= 0 and turn_rows:
        last_tr_r = _safe_int(turn_rows[-1].get("round"), 0)
        last_tr_c = _safe_int(turn_rows[-1].get("country"), -1)
        last_tr_next = _safe_int(turn_rows[-1].get("next_step"), 0)
        max_seat = max(seat_set) if seat_set else 31
        if last_tr_next > rec_st or last_tr_r > horizon_round or (
            last_tr_r == horizon_round and last_tr_c >= max_seat and last_tr_next < rec_st
        ):
            return False
    fin_sv = None
    has_synth_final_save = False
    final_save_p = folder / "final.ew4save"
    if final_save_p.is_file():
        try:
            with final_save_p.open("rb") as fs_fh:
                fs_head = fs_fh.read(8)
            fs_size = final_save_p.stat().st_size
        except OSError:
            return False
        if fs_size <= 0:
            return False
        if fs_head == b"EW4CPPS\x00" or (0 < len(fs_head) < 8 and b"EW4CPPS\x00".startswith(fs_head)):
            fin_sv = _decode_ew4save_summary(final_save_p)
            if fin_sv is not None:
                if closing_round is not None:
                    if width <= 0 or len(round_rows) < width or not _snapshot_matches_save(
                        {int(r["seat"]): r for r in round_rows[-width:]}, closing_round, fin_sv
                    ):
                        return False
                elif fin_sv["round"] not in (horizon_round, horizon_round + 1) or (
                    width > 0 and len(round_rows) >= width and len(round_rows) % width == 0
                    and int(round_rows[-1]["round"]) == fin_sv["round"]
                    and not _snapshot_matches_save({int(r["seat"]): r for r in round_rows[-width:]}, fin_sv["round"], fin_sv)
                ):
                    return False
        else:
            has_synth_final_save = True
    if (closing_round is not None and final_snap_complete) or fin_sv is not None or has_synth_final_save:
        return True
    first_r = snapshot_rounds[0] if snapshot_rounds else (int(timing_rows[0]["round"]) if timing_rows else 1)
    obs_ok = round_limit > 0 and (
        (closing_round is not None and closing_round >= round_limit + 1 and len(snapshot_rounds) >= round_limit - first_r + 2)
        or (closing_round is None and horizon_round >= round_limit and len(timing_rows) >= round_limit - first_r + 1)
    )
    if obs_ok:
        return True
    st_ok = rec_st == 0 or (
        rec_st > 0 and _file_ends_with_newline(turns_p) and bool(turn_rows)
        and int(turn_rows[-1]["next_step"]) == rec_st and int(turn_rows[-1]["round"]) == horizon_round
        and (closing_round is None or closing_round >= horizon_round)
    )
    if st_ok:
        return True
    if (
        closing_round is None and rec_st > 0 and bool(timing_rows) and not final_save_p.is_file() and not turn_rows
        and not (folder / "commands.tsv").is_file() and not (folder / "cities.tsv").is_file()
        and 0 <= rec_st - ai_ticks <= 50 * len(timing_rows)
    ):
        return True
    if (
        len(snapshot_rounds) >= 2 and width > 0 and len(round_rows) == len(snapshot_rounds) * width
        and (closing_round is None or closing_round == snapshot_rounds[-1])
        and horizon_round in (snapshot_rounds[-2], snapshot_rounds[-1])
    ):
        first_blk, prev_blk, last_blk = round_rows[:width], round_rows[-2 * width:-width], round_rows[-width:]
        same_r = snapshot_rounds[-1] == snapshot_rounds[-2]
        elim_ok = (
            sum(1 for r in last_blk if _safe_int(r.get("defeated"), 0) == 0) <= 1
            or any(int(r["seat"]) == seat and _safe_int(r.get("defeated"), 0) != 0 for r in last_blk)
            or (domination != 0 and all(_safe_int(r.get("tiles"), 0) == 0 for r in last_blk if int(r["seat"]) != seat))
        )
        heg_tm = any(
            int(tr["round"]) == snapshot_rounds[-1] and (ht := _safe_int(tr.get("hegemony_total"), 0)) > 0
            and _safe_int(tr.get("hegemony_controlled"), 0) >= ht and _safe_int(tr.get("hegemony_hold"), 0) >= 2
            for tr in theater_rows
        )
        tot_fl = sum(_safe_int(r.get("flags"), 0) for r in first_blk)
        init_riv = {int(r["seat"]) for r in first_blk if int(r["seat"]) != seat and _safe_int(r.get("flags"), 0) > 0}
        heg_sn = (
            not any(int(tr["round"]) >= snapshot_rounds[-1] for tr in theater_rows)
            and domination == 0 and snapshot_rounds[-1] == snapshot_rounds[-2] + 1
            and tot_fl > 0 and bool(init_riv)
            and all(
                sum(_safe_int(r.get("flags"), 0) for r in blk) == tot_fl
                and any(int(r["seat"]) == seat and _safe_int(r["flags"], 0) > 0 for r in blk)
                and all(_safe_int(r.get("flags"), 0) == 0 for r in blk if int(r["seat"]) in init_riv)
                for blk in (prev_blk, last_blk)
            )
            and (rec_st < 0 or not timing_rows or 0 <= rec_st - ai_ticks <= 50 * len(timing_rows))
        )
        if same_r or elim_ok or heg_tm or heg_sn:
            return True
    return not _has_real_save_file(folder) and round_limit <= 0 and 0 < width < 32


def _theater_coverage(rows, played, closing_round, roster, recorded=False):
    """Check complete theater rosters across the observed horizon, including a repeated closing round."""
    if not rows:
        return False
    first = int(rows[0]["round"])
    seats = set(roster) if roster is not None else {int(r["seat"]) for r in rows if int(r["round"]) == first}
    width = len(seats)
    if not width or len(rows) % width:
        return False
    rounds = []
    for start in range(0, len(rows), width):
        block = rows[start:start + width]
        rnd = int(block[0]["round"])
        if {int(r["seat"]) for r in block} != seats or any(int(r["round"]) != rnd for r in block):
            return False
        rounds.append(rnd)
    return (played.issubset(rounds) and (closing_round is None or rounds[-1] == closing_round)
            and len(rounds) >= len(played) + int(closing_round is not None or (recorded and bool(played))))


def _cities_cover_snapshots(cities, snapshots):
    # A capture from a neutral tile contributes a gain but no country loss.
    gains = sum(int(row["city_gains"]) for row in snapshots)
    losses = sum(int(row["city_losses"]) for row in snapshots)
    last_loss = max((int(row["round"]) for row in snapshots if int(row["city_losses"])), default=0)
    last_transfer = max((int(row["round"]) for row in cities), default=0)
    return len(cities) >= max(gains, losses) and last_transfer >= last_loss - 1


def _narrative_coverage(folder, ledgers, recorded, horizon, snapshots, theater, next_unit_identity, save_counts=None):
    """Verify event horizons, cumulative theater/checkpoint counts and unit-lineage tail identity."""
    from .combat_and_endgame import _file_ends_with_newline

    merit, honors, diplomacy, lineage = ledgers
    names = ("merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv", "unit-lineage.tsv")
    closed = [_file_ends_with_newline(folder / name) for name in names]
    if not recorded:
        # Standalone historical event samples have no recorder-wide census.
        return tuple(bool(rows) or end for rows, end in zip(ledgers, closed))
    counters = {}
    for row in theater:
        counters[int(row["seat"])] = row
    nmer, nhon, ndev = save_counts if save_counts is not None else (None, None, None)

    def events_complete(rows, column, save_n):
        if counters and column in next(iter(counters.values())):
            expected = sum(int(row[column]) for row in counters.values())
            if column == "diplomatic_events":
                ok = sum(1 + (row["actor_a"] != row["actor_b"]) for row in rows) == expected
            else:
                ok = len(rows) == expected
            return ok and (save_n is None or len(rows) == save_n)
        if save_n is not None:
            return len(rows) == save_n
        return False

    unit_seats = {int(r["seat"]) for r in snapshots if int(r["units"]) > 0 or int(r["units_created"]) > 0}
    lineage_seats = {int(r["country"]) for r in lineage}
    # Require an independent end-of-ledger unit-identity witness on recorded campaigns.
    lineage_at_end = bool(next_unit_identity) and bool(lineage) and int(lineage[-1]["unit_identity"]) == next_unit_identity - 1
    return (closed[0] and events_complete(merit, "merit_entries", nmer),
            closed[1] and events_complete(honors, "honors_count", nhon),
            closed[2] and events_complete(diplomacy, "diplomatic_events", ndev),
            closed[3] and bool(lineage) and unit_seats.issubset(lineage_seats) and lineage_at_end)


def _check_unterminated_identity_tails(
    folder: Path,
    recorded: Optional[Tuple[str, str, str, str]],
    init_sv: Optional[Dict[str, Any]],
    fin_sv: Optional[Dict[str, Any]],
    save_seed: Optional[str],
    init_seed: Optional[str],
    *, ledger_seat: Optional[int] = None, requested_seat: Optional[int] = None, marked: bool = True,
) -> Optional[str]:
    from codecs import getincrementaldecoder
    from .io_and_identity import _RECORDING_FIELDS, _tsv_fieldnames, _uint32, records

    exp_p = folder / "experiment.tsv"
    exp_fields = ("seat", "seed", "advisor_seed", "scenario")
    exp_rows = list(records(exp_p)) if exp_p.is_file() else []
    refs = [recorded] if recorded else []
    if len(exp_rows) == 1:
        row = exp_rows[0]
        refs.append(tuple(row.get(k) if "advisor_seed" in row else row.get(k) or None for k in exp_fields))
    init, final = init_sv or {}, fin_sv or {}
    saved_seat = final.get("human_seat")
    if saved_seat is None:
        saved_seat = init.get("human_seat")
    scenario = init.get("world_scenario") or final.get("world_scenario")
    unknown_seed = init.get("world_scenario") and init.get("strategy_rng") is not None and init_seed is None
    tail_seed = "" if unknown_seed else save_seed
    seat_refs = [str(s) for s in (saved_seat, ledger_seat, requested_seat) if s is not None]
    seen_exact: list[Optional[bytes]] = [None] * 4
    seen_prefix = [b""] * 4

    for name in (("rounds.tsv", "country-turns.tsv", "commands.tsv") if marked else ()) + ("experiment.tsv",):
        path = folder / name
        if not path.is_file():
            continue
        raw = path.read_bytes()
        boundary = max(raw.rfind(b"\n"), raw.rfind(b"\r"))
        if boundary < 0 or boundary == len(raw) - 1:
            continue
        headers = _tsv_fieldnames(path)
        experiment = name == "experiment.tsv"
        if not experiment and "focal_seat" not in headers:
            continue
        kind = "experiment" if experiment else "recording"
        tail = raw[boundary + 1:]
        cells = tail.split(b"\t")
        if len(headers) != len(set(headers)) or len(cells) > len(headers) or (experiment and exp_rows):
            return f"Ambiguous {kind} identity in {path}"
        try:
            # An incomplete final code point can still arrive. Invalid bytes cannot.
            getincrementaldecoder("utf-8")().decode(tail, final=False)
        except UnicodeDecodeError:
            return f"Invalid {kind} identity in {path}"

        def matches(index, expected):
            value = str(expected).encode("utf-8")
            if index < len(cells) - 1:
                return value == cells[index]
            return value.startswith(cells[index])

        def column_matches(column, expected):
            if column not in headers:
                return True
            index = headers.index(column)
            return index >= len(cells) or matches(index, expected)

        modern = "advisor_seed" in headers
        for i, field in enumerate(exp_fields if experiment else _RECORDING_FIELDS):
            if field not in headers or (ci := headers.index(field)) >= len(cells):
                continue
            cell = cells[ci]
            closed = ci < len(cells) - 1
            numeric = i in (0, 2) or (i == 1 and (not experiment or modern))
            if numeric and cell and (not cell.isascii() or not _uint32(cell.decode("ascii"))):
                return f"Invalid {kind} identity in {path}"
            if closed and not cell and i != 1:
                return f"Invalid {kind} identity in {path}"
            expected = [ref[i] for ref in refs if ref[i] is not None]
            if i == 0:
                expected.extend(seat_refs)
            elif i == 1:
                if experiment:
                    if cell and scenario and save_seed is None and not (recorded and recorded[1]):
                        return f"Unrecoverable campaign seed in {path}"
                    if save_seed is not None and (closed and cell or not closed and modern):
                        expected.append(save_seed)
                elif tail_seed is not None:
                    expected.append(tail_seed)
            elif i == 3 and scenario:
                # Resumed v26 R7 sidecars used the classic name for a theater checkpoint.
                legacy_alias = (experiment and not modern and init.get("ver") == 26
                                and init.get("round", 0) > 1 and scenario == "world1805-theater.btl"
                                and matches(ci, "world1805-v3.btl")
                                and column_matches("domination", init.get("domination"))
                                and column_matches("content", init.get("content_id")))
                if not legacy_alias:
                    expected.append(scenario)
            if any(not matches(ci, value) for value in expected):
                return f"Conflicting {kind} identity in {path}"
            exact, prefix = seen_exact[i], seen_prefix[i]
            if exact is not None and (cell != exact if closed else not exact.startswith(cell)):
                return f"Conflicting {kind} identity in {path}"
            if not (cell.startswith(prefix) or (not closed and prefix.startswith(cell))):
                return f"Conflicting {kind} identity in {path}"
            if closed:
                seen_exact[i] = cell
            elif len(cell) > len(prefix):
                seen_prefix[i] = cell
    return None


def compute_observatory_diff(
    baseline_dirs: Sequence[Union[Path, str]],
    candidate_dirs: Sequence[Union[Path, str]],
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Non-blocking Multi-Seed Gameplay Telemetry Observatory diff (distribution & phase-space comparison without pass/fail gates)."""
    from .experience import experience_metrics
    base_runs = [experience_metrics(Path(d), seat=seat) for d in baseline_dirs]
    cand_runs = [experience_metrics(Path(d), seat=seat) for d in candidate_dirs]

    tracked_keys = (
        "final_cities",
        "seat_city_gains",
        "seat_city_losses",
        "tactical_entropy",
        "ludii_drama",
        "swing_volatility",
        "surge_territorial_coupling",
        "decisive_breakthrough_rate",
        "all_belligerent_idle_ratio",
        "delegation_offload_ratio",
        "human_apt_median",
        "high_leverage_decision_ratio",
    )

    def _dist(vals: Sequence[float]) -> Optional[Dict[str, float]]:
        if not vals:
            return None
        return {
            "n": len(vals),
            "mean": float(statistics.mean(vals)),
            "median": float(statistics.median(vals)),
            "min": float(min(vals)),
            "max": float(max(vals)),
            "stdev": float(statistics.stdev(vals)) if len(vals) >= 2 else 0.0,
        }

    distributions: Dict[str, Any] = {}
    for key in tracked_keys:
        b_vals = [float(r[key]) for r in base_runs if r.get(key) is not None]
        c_vals = [float(r[key]) for r in cand_runs if r.get(key) is not None]
        b_d = _dist(b_vals)
        c_d = _dist(c_vals)
        distributions[key] = {
            "baseline": b_d,
            "candidate": c_d,
            "delta_mean": (c_d["mean"] - b_d["mean"]) if (b_d and c_d) else None,
            "delta_median": (c_d["median"] - b_d["median"]) if (b_d and c_d) else None,
        }

    base_rep = compute_replayability_metrics(baseline_dirs, seat=seat) if len(baseline_dirs) >= 2 else None
    cand_rep = compute_replayability_metrics(candidate_dirs, seat=seat) if len(candidate_dirs) >= 2 else None

    return {
        "schema": "ew4_telemetry_observatory_diff_v1",
        "mode": "non_blocking_distribution_telemetry",
        "precision_mode": "float64_unrounded",
        "baseline_runs": len(base_runs),
        "candidate_runs": len(cand_runs),
        "metric_distributions": distributions,
        "replayability_phase_shift": {
            "baseline_global_city_jaccard": base_rep["global_captured_city_jaccard_distance"] if base_rep else None,
            "candidate_global_city_jaccard": cand_rep["global_captured_city_jaccard_distance"] if cand_rep else None,
            "baseline_doctrine_retention": base_rep["doctrine_entropy_retention_ratio"] if base_rep else None,
            "candidate_doctrine_retention": cand_rep["doctrine_entropy_retention_ratio"] if cand_rep else None,
        },
    }


def _write_tsv(path: Path, header: Sequence[str], rows: Sequence[Sequence[Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="") as fh:
        w = csv.writer(fh, delimiter="\t")
        w.writerow(header)
        w.writerows(rows)


def _make_synthetic_case(
    folder: Path,
    *,
    seat: int = 0,
    seed: int = 1805,
    n_rounds: int = 30,
    wave4: bool = True,
    ping_pong: bool = False,
    comeback: bool = True,
    with_narrative: bool = True,
) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "final.ew4save").write_bytes(b"EW4SYNTH")
    (folder / "steps.txt").write_text(str(n_rounds * 20) + "\n", encoding="utf-8")

    _write_tsv(
        folder / "experiment.tsv",
        ["scenario", "seat", "seed", "player_policy", "enemy_policy", "domination", "steady", "observation_rounds", "content", "tuning"],
        [["world1805-theater.btl", seat, seed, "enhanced", "enhanced", 0, 1, n_rounds, "synth", "standard"]],
    )
    _write_tsv(
        folder / "timing.tsv",
        ["round", "planning_ticks", "planning_p95_us", "settlements", "settle_p95_us", "elapsed_ms"],
        [[r, 100, 10000, 50, 8000, 2000] for r in range(1, n_rounds + 1)],
    )

    # Build round snapshots for 2 countries (seat 0 vs seat 1)
    round_rows = []
    city_rows = []
    cmd_rows = []
    tm_rows = []
    step = 1
    cum_kills_0 = 0
    cum_kills_1 = 0
    c0, c1 = 10, 10
    tile_cursor = 5000
    pp_owner = 0

    for r in range(1, n_rounds + 2):
        gains_0 = losses_0 = gains_1 = losses_1 = 0
        rem_0 = rem_1 = 0
        if r > 1:
            if ping_pong:
                nxt_owner = 1 - pp_owner
                city_rows.append([r - 1, 5001, pp_owner, nxt_owner, max(1, r - 2), step])
                if nxt_owner == 0:
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 3
                    cum_kills_0 += 3
                else:
                    c0 -= 1
                    c1 += 1
                    losses_0 = gains_1 = 1
                    rem_0 = 3
                    cum_kills_1 += 3
                pp_owner = nxt_owner
            elif comeback:
                # Seat 0 falls behind in enemy offensive waves (R3-4, R8-10), then surges back (R15-17, R21-23, R27-29)!
                if r in (3, 4, 8, 9, 10):
                    c0 -= 1
                    c1 += 1
                    losses_0 = gains_1 = 1
                    rem_0 = 4
                    cum_kills_1 += 4
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 0, 1, 1, step])
                elif r in (15, 16, 17, 21, 22, 23, 27, 28, 29):
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 5
                    cum_kills_0 += 5
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 1, 0, max(1, r - 2), step])
            else:
                # Steady decisive advance
                if r % 3 == 0:
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 3
                    cum_kills_0 += 3
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 1, 0, 1, step])

        str0 = max(100, c0 * 200)
        str1 = max(100, c1 * 200)
        round_rows.append([
            r, 0, "fra", 200 + 10 * r, 100 + 5 * r, 300, 100, c0, 2, 10, 2, str0, cum_kills_0, 2,
            gains_0, losses_0, 0, 6 + (r % 2), 6800 + (r % 3), 1, 0, 0, 0, 0, 1, rem_0, 0,
            -1, 0, -1, 0, -1, 0, -1,
        ])
        round_rows.append([
            r, 1, "gbr", 200 + 10 * r, 100 + 5 * r, 300, 100, c1, 2, 10, 2, str1, cum_kills_1, 2,
            gains_1, losses_1, 0, 9, 6900, 1, 0, 0, 0, 0, 1, rem_1, 0,
            -1, 0, -1, 0, -1, 0, -1,
        ])

        if r <= n_rounds:
            # Wave 4 theater-metrics with player_sector_units & delegated_units
            if wave4:
                tm_rows.append([r, 0, "fra", "continental_push", 2, 1, 6, 20, 10, 0, 0, 2, 2, 2, 4, 0, 4 if seat == 0 else 0, 6 if seat == 0 else 10])
                tm_rows.append([r, 1, "gbr", "maritime_flank", 2, 1, 9, 20, 10, 0, 0, 1, 2, 1, 4, 0, 5 if seat == 1 else 0, 5 if seat == 1 else 10])
                if seat not in (0, 1):
                    tm_rows.append([r, seat, "aus", "defensive_depth", 2, 1, 8, 20, 10, 0, 0, 1, 2, 1, 4, 0, 4, 6])
            else:
                tm_rows.append([r, 0, "fra", "continental_push", 2, 1, 6, 20, 10, 0, 0, 2, 2, 2, 4, 0])
                tm_rows.append([r, 1, "gbr", "maritime_flank", 2, 1, 9, 20, 10, 0, 0, 1, 2, 1, 4, 0])

            # Commands covering all 7 Wave 4 tactical classes + appropriate context flags + human vs delegated
            for idx_c, tc in enumerate(TACTICAL_CLASSES):
                flag = (
                    "adverse_odds|low_hp" if tc == "fighting_withdrawal"
                    else "fortified_target|city_fort" if tc == "siege_breach"
                    else "exposed_flank|multi_axis" if tc == "encirclement_flank"
                    else "frontline"
                )
                is_del = 1 if idx_c >= 5 else 0
                kind_str = ("attack" if idx_c < 4 else "move") if is_del == 0 else ("3" if idx_c == 5 else "1")
                if wave4:
                    cmd_rows.append([step, r, seat, kind_str, 6500 + idx_c, 6510 + idx_c, -1, -1, tc, flag, is_del])
                else:
                    cmd_rows.append([step, r, seat, kind_str, 6500 + idx_c, 6510 + idx_c, -1, -1])
                step += 1
            # One quiet rear move by human + end turn + enemy AI attack
            if wave4:
                cmd_rows.append([step, r, seat, "move", 6100, 6101, -1, -1, "none", "", 0])
                step += 1
                cmd_rows.append([step, r, seat, "end", -1, -1, -1, -1, "none", "", 0])
                step += 1
                cmd_rows.append([step, r, 1, "3", 7000, 7001, -1, -1, "focus_fire", "frontline", 1])
                step += 1
            else:
                cmd_rows.append([step, r, 0, "move", 6100, 6101, -1, -1])
                step += 1
                cmd_rows.append([step, r, 0, "end", -1, -1, -1, -1])
                step += 1
                cmd_rows.append([step, r, 1, "3", 7000, 7001, -1, -1])
                step += 1

    _write_tsv(
        folder / "rounds.tsv",
        [
            "round", "seat", "country", "gold", "industry", "food", "tiles", "cities", "ports",
            "units", "ships", "strength", "kills", "flags", "city_gains", "city_losses", "mission",
            "sector", "target", "issued", "depot_stock", "manufacturing", "in_transit", "equipped",
            "units_created", "units_removed", "defeated", "reserve_city", "reserve_unit", "reserve_tile",
            "expedition_transport", "transport_tile", "expedition_ship", "ship_tile",
        ],
        round_rows,
    )
    _write_tsv(folder / "cities.tsv", ["round", "tile", "previous_seat", "new_seat", "held_since", "step"], city_rows)
    if wave4:
        _write_tsv(
            folder / "commands.tsv",
            ["step", "round", "seat", "kind", "source", "target", "card", "offer", "tactical_class", "context_flags", "delegated"],
            cmd_rows,
        )
        _write_tsv(
            folder / "theater-metrics.tsv",
            [
                "round", "seat", "country", "doctrine", "directive_count", "assigned_reserves",
                "support_sector", "support_money", "support_industry", "isolated_units", "disrupted_cities",
                "honors_count", "diplomatic_events", "hegemony_controlled", "hegemony_total", "hegemony_hold",
                "player_sector_units", "delegated_units",
            ],
            tm_rows,
        )
    else:
        _write_tsv(
            folder / "commands.tsv",
            ["step", "round", "seat", "kind", "source", "target", "card", "offer"],
            cmd_rows,
        )
        _write_tsv(
            folder / "theater-metrics.tsv",
            [
                "round", "seat", "country", "doctrine", "directive_count", "assigned_reserves",
                "support_sector", "support_money", "support_industry", "isolated_units", "disrupted_cities",
                "honors_count", "diplomatic_events", "hegemony_controlled", "hegemony_total", "hegemony_hold",
            ],
            tm_rows,
        )

    if with_narrative:
        _write_tsv(
            folder / "merit-ledger.tsv",
            ["round", "country", "commander_id", "unit_identity", "kind", "target_tile", "merit_points", "fact_key", "sector", "opponent_country", "causal_parent_index"],
            [
                [min(n_rounds, 3), 0, 101, 1001, "objective_captured", 5002, 50, "cap_5002", 6, 1, -1],
                [min(n_rounds, 6), 0, 101, 1001, "force_preserved", 5003, 35, "wdr_5003", 6, 1, 0],
                [min(n_rounds, 10), 0, 101, 1001, "major_victory", 5004, 80, "vic_5004", 6, 1, 1],
                [min(n_rounds, 14), 0, 102, 1002, "force_preserved", 5005, 30, "wdr_5005", 7, 1, -1],
            ],
        )
        _write_tsv(
            folder / "honors.tsv",
            ["round", "country", "country_name", "commander_id", "award_id", "title", "provenance", "source_note", "fact_summary", "source_merit_indices"],
            [
                [min(n_rounds, 11), 0, "fra", 101, "legion_d_honneur", "Legion of Honor", "historical", "source", "Led comeback", "0,1,2"],
                [min(n_rounds + 1, 15), 0, "fra", -1, "orig_unlinked", "Ceremonial", "game_original", "source", "No merit link", ""],
            ],
        )
        _write_tsv(
            folder / "diplomacy-events.tsv",
            ["round", "actor_a", "actor_b", "old_status", "new_status", "aid_money", "aid_industry", "reason"],
            [
                [min(n_rounds, 2), 0, 1, "neutral", "war", 0, 0, "border_crisis"],
                [min(n_rounds, 12), 0, 2, "allied", "allied", 40, 15, "coalition_relief_subsidy"],
            ],
        )
        _write_tsv(
            folder / "unit-lineage.tsv",
            ["unit_identity", "country", "army_type", "battles_fought", "cities_captured"],
            [
                [1001, 0, "guard_inf", 5, 2],
                [1002, 0, "hussar", 3, 0],
                [1003, 0, "militia", 1, 0],
            ],
        )
    return folder
