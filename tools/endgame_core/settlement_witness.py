"""Facts recoverable from the native recorder's ordered commits and battle settlement."""
from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re

from .combat_and_endgame import _snapshot_matches_save
from .io_and_identity import _folder_campaign_identity, records


TABLES = ("experiment.tsv", "rounds.tsv", "theater-metrics.tsv", "timing.tsv", "country-turns.tsv",
          "commands.tsv", "cities.tsv", "merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv",
          "unit-lineage.tsv", "isolated-forces.tsv")
WINNER_METRICS = ("ludii_drama", "max_comeback_deficit", "global_lead_changes_per_30r")


def integer(value):
    try:
        return int(value) if isinstance(value, (int, str)) and not isinstance(value, bool) else None
    except (TypeError, ValueError):
        return None


def _file_state(path, count):
    if not path.is_file():
        return "ABSENT", False
    with path.open("rb") as stream:
        if not stream.seek(0, 2):
            return "EMPTY", False
        stream.seek(-1, 2)
        if stream.read(1) != b"\n":
            return "UNCLOSED_PARTIAL", False
    return ("COMMITTED_PREFIX" if count else "HEADER_ONLY"), True


def _table_cursor(path, rows):
    state, newline = _file_state(path, len(rows))
    last = rows[-1] if rows else {}
    step_key = "next_step" if path.name == "country-turns.tsv" else "step"
    return dict(state=state, newline=newline, rows=len(rows),
                last_round=integer(last.get("round")), last_step=integer(last.get(step_key)))


def _frames(rows, seats, opening):
    """A committed prefix consists of whole ordered rosters, plus at most one closing repeat."""
    width = len(seats)
    blocks, tail = [], []
    for i in range(0, len(rows), width or 1):
        block = rows[i:i + width] if width else []
        ids = [integer(r.get("seat")) for r in block]
        rnd = integer(block[0].get("round")) if block else None
        if ids != seats[:len(ids)] or any(integer(r.get("round")) != rnd for r in block):
            return blocks, ids, False
        if rnd != opening + len(blocks) and not (
            blocks and rnd == opening + len(blocks) - 1 and i + width >= len(rows)
        ):
            return blocks, ids, False
        if len(block) != width or not width:
            tail = ids
            break
        blocks.append(block)
    return blocks, tail, True


def _hegemony(row):
    total, controlled, hold = (integer(row.get(k)) for k in ("hegemony_total", "hegemony_controlled", "hegemony_hold"))
    if None in (total, controlled, hold):
        return None
    return 0 < total <= controlled and hold >= 2


def _flag_hold(blocks, seat):
    first, previous, last = blocks[0], blocks[-2], blocks[-1]
    if int(last[0]["round"]) != int(previous[0]["round"]) + 1:
        return False
    if any(integer(row.get("flags")) is None for block in (first, previous, last) for row in block):
        return False
    total = sum(int(r["flags"]) for r in first)
    rivals = {int(r["seat"]) for r in first if int(r["seat"]) != seat and int(r["flags"]) > 0}
    return total > 0 and bool(rivals) and all(
        sum(int(r["flags"]) for r in block) == total
        and any(int(r["seat"]) == seat and integer(r.get("defeated")) == 0 and int(r["flags"]) > 0 for r in block)
        and all(int(r["flags"]) == 0 for r in block if int(r["seat"]) in rivals)
        for block in (previous, last)
    )


def _roster_condition(blocks, focal, strict, hegemony_mode, focal_heg):
    last = {int(r["seat"]): r for r in blocks[-1]}
    alive = integer(last[focal].get("defeated")) if focal in last else None
    if alive is None:
        return None
    if alive != 0:
        return False, "human_eliminated"
    others = [row for s, row in last.items() if s != focal]
    if strict is True and all(integer(r.get("tiles")) == 0 for r in others):
        return True, "global_conquest"
    if strict is False and all(integer(r.get("defeated")) == 1 for r in others):
        return True, "elimination"
    if hegemony_mode and (focal_heg is True or (focal_heg is None and _flag_hold(blocks, focal))):
        return True, "hegemony_objectives"
    return None


def _save_condition(saved):
    won, human = saved["player_won"], saved["human_seat"]
    if won is None or human is None:
        return None
    if saved["game_mode"] in (1, 2) and saved["round"] > saved["battle_round_limit"]:
        return "battle_round_limit_exceeded" if not won else None
    if saved["game_mode"] == 3:
        return None
    lost = saved["defeated"]
    if lost.get(human) and not won:
        return "human_eliminated"
    if saved["entry_mode"] == 2 or saved["continuing"]:
        if won and all(not v[3] for s, v in saved["countries"].items() if s != human):
            return "global_conquest"
    elif won and all(v for s, v in lost.items() if s != human):
        return "elimination"
    elif saved["theater_diplomacy"] and saved["entry_mode"] == 1:
        if won and saved["hegemony_achieved"]:
            return "hegemony_objectives"
    elif saved["domination"] == 0 and saved["allied_flags"] is not None:
        if not saved["theater_diplomacy"] and saved["group_opponents"] == 0:
            return None
        if won and saved["unallied_flags"] == 0:
            return "alliance_objectives"
        if not won and saved["allied_flags"] == 0:
            return "all_objectives_lost"
    return None


@dataclass
class Settlement:
    tables: dict
    metadata: dict
    snapshot_closed: bool
    timing_closed: bool
    played: list
    observed_play: set
    closing_round: int | None


def _verified_report(folder, steps, played_bound, last, same, roster, cities, diagnostics):
    """A JSON outcome must identify a terminal position and agree with independently held coordinates."""
    path = folder / "endgame.json"
    if not path.is_file():
        return None
    try:
        report = json.loads(path.read_bytes())
    except (ValueError, UnicodeError):
        return None
    if not isinstance(report, dict) or type(report.get("player_won")) is not bool:
        return None
    end, played, count = (integer(report.get(k)) for k in ("final_snapshot_round", "last_played_round", "observed_steps"))
    if None in (end, played, count) or end not in (played, played + 1) or count < 0 or played < 1:
        return None
    if steps is not None and steps != count:
        diagnostics.append(f"endgame.json.observed_steps={count} disagrees with steps.txt={steps}")
        return None
    if played_bound > played:
        diagnostics.append(f"endgame.json.last_played_round={played} precedes recorded round {played_bound}")
        return None
    if last is not None and (not roster or last != end or same != (end == played)):
        return None
    if cities is not None and "city_transfers" in report:
        first = integer(report.get("first_played_round")) or max(1, played - 49)
        if sum(first <= int(r["round"]) <= played for r in cities) != report["city_transfers"]:
            return None
    return report


@dataclass
class CommittedHorizon:
    tables: dict
    files: dict
    opening: int
    limit: int
    steps: int | None
    blocks: list
    snapshot: bool
    observed: set
    max_frame: int
    strict: bool | None
    hegemony_mode: bool
    focal_heg: dict
    turn_bound: bool
    saved: dict | None
    synthetic: bool
    metadata: dict
    conflicts: list
    missing: list


def committed_horizon(folder, seat, identity):
    saved = identity.get("_final_save")
    tables = {n: list(records(folder / n)) if (folder / n).is_file() else [] for n in TABLES}
    files = {n: _table_cursor(folder / n, rows) for n, rows in tables.items()}
    steps_path = folder / "steps.txt"
    state, nl = _file_state(steps_path, 1)
    steps = None
    conflicts = []
    missing = [f"{name} has a torn tail" for name, cursor in files.items() if cursor["state"] == "UNCLOSED_PARTIAL"]
    if nl:
        digits = steps_path.read_bytes().removeprefix(b"\xef\xbb\xbf")
        if re.fullmatch(rb"[0-9]+\r?\n", digits):
            steps = int(digits)
        else:
            conflicts.append("steps.txt does not contain one newline-committed nonnegative integer")
    if state in ("EMPTY", "UNCLOSED_PARTIAL"):
        missing.append(f"steps.txt has no committed terminal step ({state})")
    files["steps.txt"] = dict(state=state, newline=nl, last_step=steps)
    for n in ("commands.tsv", "cities.tsv", "country-turns.tsv"):
        step_key = "next_step" if n == "country-turns.tsv" else "step"
        largest = max((integer(r.get(step_key)) or 0 for r in tables[n]), default=0)
        if steps is not None and largest > steps:
            conflicts.append(f"{n}.{step_key}={largest} exceeds steps.txt={steps}")

    initial = folder / "initial.ew4save"
    initial_state = "ABSENT"
    if initial.is_file():
        initial_state = ("COMMITTED_PREFIX" if identity["init_round"] is not None else
                         "UNCLOSED_PARTIAL" if initial.stat().st_size else "EMPTY")
    files["initial.ew4save"] = dict(state=initial_state, round=identity["init_round"])
    save_path = folder / "final.ew4save"
    synthetic = save_path.is_file() and save_path.read_bytes() == b"EW4SYNTH"
    save_state = "ABSENT"
    if save_path.is_file():
        save_state = "COMMITTED_PREFIX" if saved or synthetic else (
            "UNCLOSED_PARTIAL" if save_path.stat().st_size else "EMPTY")
        if not saved and not synthetic:
            missing.append("final.ew4save lacks a decodable CRC-verified checkpoint")
    files["final.ew4save"] = dict(state=save_state, round=saved["round"] if saved else None,
                                    player_won=saved["player_won"] if saved else None)
    cache = folder / "endgame.json"
    cache_state = "ABSENT"
    if cache.is_file():
        cache_state = "EMPTY" if not cache.stat().st_size else "UNCLOSED_PARTIAL"
        try:
            if isinstance(json.loads(cache.read_bytes()), dict):
                cache_state = "COMMITTED_PREFIX"
        except (ValueError, UnicodeError):
            pass
    files["endgame.json"] = dict(state=cache_state)
    exp = next(iter(tables["experiment.tsv"]), {})
    limit = integer(exp.get("observation_rounds")) or 0
    dom = integer(exp.get("domination", exp.get("world_domination")))
    if dom is None and saved:
        dom = saved["domination"]
    strict = (dom != 0 if dom is not None else None)
    if saved and saved.get("continuing"):
        strict = True
    hegemony_mode = strict is False and (
        (saved["entry_mode"] == 1 and saved["theater_diplomacy"]) if saved and saved.get("entry_mode") is not None
        else identity.get("scenario") in ("world1805-theater.btl", "world1805-v3.btl"))
    rounds, theater, timing, turns = (tables[n] for n in ("rounds.tsv", "theater-metrics.tsv", "timing.tsv", "country-turns.tsv"))
    timing_seq = [int(r["round"]) for r in timing]
    opening = identity["init_round"] or next((int(rows[0]["round"]) for rows in (rounds, timing, theater) if rows), 1)
    seats = identity["snapshot_seats"]
    if seats is None:
        known_world = identity.get("scenario") in ("world1805-theater.btl", "world1805-v3.btl")
        if known_world and exp.get("content") != "synth" and (
                identity.get("native_recording") or len(str(exp.get("content", exp.get("content_id", "")))) == 64):
            seats = range(32)
        else:
            # The first repeated seat or a round transition delimits an entire opening roster.
            seats = set()
            for row in rounds or theater:
                s = int(row["seat"])
                if s in seats or int(row["round"]) != opening:
                    break
                seats.add(s)
            else:
                if len(seats) != 32 and exp.get("content") != "synth":
                    seats = set(range(32)) if known_world else set()
            if exp.get("content") == "synth":
                seats |= {0, 1}
    seats = sorted(seats)
    blocks, tail, sequence_ok = _frames(rounds, seats, opening)
    tblocks, ttail, theater_seq_ok = _frames(theater, seats, opening)
    snap_seq = [int(b[0]["round"]) for b in blocks]
    tsnap_seq = [int(b[0]["round"]) for b in tblocks]
    snapshot = bool(len(blocks) >= 2 and sequence_ok and not tail and files["rounds.tsv"]["newline"])
    if tail:
        missing.append("rounds.tsv has an incomplete closing roster")
    if rounds and not sequence_ok:
        missing.append("rounds.tsv has a discontinuous round or seat sequence")
    focal_rows = {int(r["round"]): r for r in theater if int(r["seat"]) == seat}
    focal_heg = {r: _hegemony(row) for r, row in focal_rows.items()}
    turn_end = files["country-turns.tsv"]["last_step"]
    turn_round = files["country-turns.tsv"]["last_round"]
    from .observatory_and_synth import _focal_interval_status
    _, bad_turns = _focal_interval_status(folder / "country-turns.tsv", seat, steps, set(), None, turns,
                                          allow_split=bool(turns and "focal_seat" not in turns[0])) if turns else (None, False)
    bound_turn = files["country-turns.tsv"]["newline"] and not bad_turns and steps is not None and (
        steps == 0 or (steps > 0 and turn_end == steps))
    observed = set(timing_seq)
    observed.update(int(r["round"]) for n in ("commands.tsv", "country-turns.tsv") for r in tables[n])
    observed.update(int(r["round"]) - int(integer(r.get("step")) == 0) for r in tables["cities.tsv"])
    # Snapshot/complete() event rows can be at the next opening. They do not imply that round was played.
    max_frame = max((int(r["round"]) for n in ("rounds.tsv", "theater-metrics.tsv", "merit-ledger.tsv",
                    "honors.tsv", "isolated-forces.tsv", "diplomacy-events.tsv") for r in tables[n]), default=0)
    committed_rounds = []
    for i, rnd in enumerate(timing_seq):
        if rnd != opening + i:
            conflicts.append(f"timing.tsv row {i+2} has round {rnd}, expected {opening+i}")
            break
        committed_rounds.append(rnd)
    ticks = [integer(row.get(key)) for row in timing[:len(committed_rounds)] for key in ("planning_ticks", "settlements")]
    ai_tick_sum = sum(ticks) if committed_rounds and all(v is not None and v >= 0 for v in ticks) else None
    experiment_hash = hashlib.sha256((folder / "experiment.tsv").read_bytes()).hexdigest() if exp else None
    roster_digests = [hashlib.sha256(json.dumps(b, sort_keys=True, separators=(",", ":")).encode()).hexdigest() for b in blocks]
    horizon = dict(experiment_sha256=experiment_hash, roster_digests=roster_digests, files=files, opening_round=opening, observation_rounds=limit, roster_width=len(seats),
                   recorded_terminal_steps=steps, last_closed_turn_step=turn_end, last_closed_turn_round=turn_round,
                   focal_closed_windows=[[int(r[k]) for k in ("round", "first_step", "next_step")] for r in turns
                                         if int(r["country"]) == seat] if not bad_turns else [],
                   committed_timing_rounds=committed_rounds, ai_tick_sum=ai_tick_sum,
                   snapshot_rounds=snap_seq, partial_tail_seats=tail, theater_snapshot_rounds=tsnap_seq,
                   theater_partial_tail_seats=ttail, theater_sequence_valid=theater_seq_ok,
                   focal_theater_by_round={str(r): [integer(row.get(k)) for k in
                       ("hegemony_controlled", "hegemony_total", "hegemony_hold")] for r, row in focal_rows.items()})
    return CommittedHorizon(tables, files, opening, limit, steps, blocks, snapshot, observed, max_frame,
                            strict, hegemony_mode, focal_heg, bound_turn, saved, synthetic, horizon, conflicts, missing)


@dataclass
class Closure:
    snapshot: bool
    timing: bool
    played: list
    closing_round: int | None
    timing_witnesses: list
    usable_save: dict | None
    cached: dict | None
    condition: tuple | None
    theater_win: bool
    campaign_ended: bool | None
    outcome_conflicts: list


def termination_and_closure(folder, seat, h):
    files, tables, saved = h.files, h.tables, h.saved
    steps, limit, opening, max_frame = h.steps, h.limit, h.opening, h.max_frame
    blocks, snapshot, synthetic = h.blocks, h.snapshot, h.synthetic
    snap_seq = h.metadata["snapshot_rounds"]
    timing_seq = [int(r["round"]) for r in tables["timing.tsv"]]
    last = snap_seq[-1] if snap_seq else None
    same = len(blocks) >= 2 and last == snap_seq[-2]
    high = max(h.observed, default=0)
    turn_round, bound_turn = h.metadata["last_closed_turn_round"], h.turn_bound
    strict, hegemony_mode, focal_heg = h.strict, h.hegemony_mode, h.focal_heg
    missing, conflicts = h.missing, []
    candidate = snap_seq[-2] if len(blocks) >= 2 else None
    roster_at_horizon = snapshot and high <= candidate and max_frame <= last
    cond = _roster_condition(blocks, seat, strict, hegemony_mode, focal_heg.get(last)) if roster_at_horizon else None
    # An extra non-focal theater row cannot refute a settlement proved by the closing roster.
    shaped = roster_at_horizon and (cond is not None or len(tables["theater-metrics.tsv"]) <= len(tables["rounds.tsv"]))
    save_matches = bool(snapshot and saved and _snapshot_matches_save(
        {int(r["seat"]): r for r in blocks[-1]}, last, saved))
    save_usable = saved and (not snapshot or save_matches) and max_frame <= saved["round"] and high <= saved["round"]
    if saved and snapshot and not save_matches:
        missing.append("rounds.tsv last complete roster does not match final.ew4save")
    if saved and shaped and not save_matches and (same or last == limit + 1):
        conflicts.append("rounds.tsv closing country state disagrees with final.ew4save")
    focal_end = max(focal_heg, default=0)
    theater_win = bool(hegemony_mode and focal_heg.get(focal_end) and focal_end >= max(high, max_frame))
    if theater_win and cond is None:
        cond = True, "hegemony_objectives"
    cached = _verified_report(folder, steps, high, last, same, shaped, tables["cities.tsv"] if files["cities.tsv"]["newline"] else None, h.conflicts)
    if cached and saved and (cached["player_won"] != saved["player_won"] or cached["final_snapshot_round"] != saved["round"]):
        conflicts.append("endgame.json.player_won or final_snapshot_round disagrees with final.ew4save")
    if cond and saved and save_usable and cond[0] != saved["player_won"]:
        conflicts.append(f"{cond[1]} in telemetry disagrees with final.ew4save.player_won")
    if cond and cached and cond[0] != cached["player_won"]:
        conflicts.append(f"{cond[1]} in telemetry disagrees with endgame.json.player_won")

    snap_cap = bool(shaped and limit > 0 and last == limit + 1)
    contiguous = bool(timing_seq and timing_seq == list(range(opening, timing_seq[-1] + 1)))
    rlast = timing_seq[-1] if timing_seq else None
    timing_cap = bool(limit > 0 and rlast == limit)
    snap_rule = bool(shaped and (same or cond))
    snap_turn = shaped and bound_turn and (steps == 0 or turn_round == candidate)
    snap_closed = bool(shaped and (save_matches or snap_rule or snap_cap or snap_turn or cached or synthetic))
    # A checkpoint which disagrees with an opening at the very same round cannot close that roster.
    if saved and not save_matches:
        snap_closed = False
    timing_witness = []
    if contiguous and files["timing.tsv"]["newline"] and high <= rlast and max_frame <= rlast + 1:
        if save_usable and saved["round"] in (rlast, rlast + 1) and (not snap_closed or candidate == rlast):
            timing_witness.append("final.ew4save")
        if bound_turn and (steps == 0 or turn_round == rlast):
            timing_witness.append("country-turns.tsv + steps.txt")
        if timing_cap:
            timing_witness.append("experiment.tsv observation limit")
        if snap_rule and candidate == rlast:
            timing_witness.append("closing roster settlement")
        if synthetic and snapshot and shaped and candidate == rlast:
            timing_witness.append("synthetic fixture")
    timing_closed = bool(timing_witness)
    played = list(timing_seq) if timing_closed else (
        snap_seq[:-1] if snap_closed and timing_seq == snap_seq[:len(timing_seq)] else [])
    if (save_usable and saved["player_won"] is not None) or cached or cond or (same and shaped) or synthetic:
        ended = True
    elif snap_cap or (timing_closed and timing_cap) or (
            save_usable and saved["player_won"] is None and limit > 0 and saved["round"] == limit + 1):
        ended = False
    else:
        ended = None
    if conflicts and not (ended and cached and save_usable and saved["player_won"] is not None):
        ended = None
    h.conflicts.extend(conflicts)
    return Closure(snap_closed, timing_closed, played, last if snap_closed else None,
                   timing_witness, saved if save_usable else None, cached, cond, theater_win, ended, conflicts)


def winner_and_condition(seat, h, closure):
    won = winner = condition = winner_source = None
    saved, cached, cond = closure.usable_save, closure.cached, closure.condition
    if closure.outcome_conflicts or closure.campaign_ended is not True:
        return won, winner, condition, winner_source
    if saved and saved["player_won"] is not None:
        won, winner_source = saved["player_won"], "final.ew4save"
    elif cached:
        won, winner_source = cached["player_won"], "endgame.json"
    elif cond:
        won = cond[0]
        winner_source = "theater-metrics.tsv focal seat" if closure.theater_win else "rounds.tsv"
    if won is True:
        winner = seat
        condition = cond[1] if cond else None
        if condition is None and saved:
            condition = _save_condition(saved)
        if condition is None and cached and cached.get("settlement_witness_version") == 1:
            label = cached.get("victory_condition")
            if label in ("global_conquest", "elimination", "hegemony_objectives", "alliance_objectives"):
                condition = label
    elif won is False:
        if closure.snapshot:
            roster = h.blocks[-1]
            alive = [int(r["seat"]) for r in roster if integer(r.get("defeated")) == 0] if all(
                integer(r.get("defeated")) is not None for r in roster) else None
            owners = [int(r["seat"]) for r in roster if integer(r.get("tiles")) and int(r["tiles"]) > 0]
        elif saved:
            alive = [s for s, defeated in saved["defeated"].items() if not defeated]
            owners = [s for s, values in saved["countries"].items() if values[3] > 0]
        else:
            alive = owners = None
        condition = _save_condition(saved) if saved else None
        if h.strict and owners is not None and len(owners) == 1 and owners[0] != seat:
            winner, condition = owners[0], "ai_global_conquest"
        elif alive is not None and len(alive) == 1 and alive[0] != seat:
            winner, condition = alive[0], "ai_elimination"
        elif alive is not None and len(alive) > 1 and condition in (None, "human_eliminated"):
            condition = "human_defeated_multi_survivor"
        elif condition is None and cond:
            condition = cond[1]
    return won, winner, condition, winner_source


def settlement_witness(folder: Path, seat=None, identity=None):
    folder = Path(folder)
    identity = identity if identity is not None else _folder_campaign_identity(folder, requested_seat=seat)
    seat = identity.get("hint_seat") if seat is None else seat
    h = committed_horizon(folder, seat, identity)
    closure = termination_and_closure(folder, seat, h)
    ended = closure.campaign_ended
    won, winner, condition, winner_source = winner_and_condition(seat, h, closure)
    missing, conflicts = h.missing, h.conflicts
    if ended is None:
        missing.append("missing_campaign_end_witness")
    if not closure.played:
        missing.append("missing_observed_duration_witness")
    if winner is None:
        missing.append("observation_censored" if ended is False else "missing_proved_winner")
    obs = dict(campaign_ended=ended, observation_censored=ended is False,
               termination_status=("evidence_conflict" if conflicts else
                                   {True: "ended", False: "observation_censored", None: "unknown"}[ended]),
               player_won=won, eventual_winner_seat=winner, victory_condition=condition, winner_witness=winner_source,
               missing_witness_reasons=missing, conflict_reasons=conflicts, outcome_conflict_reasons=closure.outcome_conflicts,
               committed_step=h.steps,
               committed_timing_round=next(reversed(h.metadata["committed_timing_rounds"]), None),
               played_rounds=len(closure.played) if closure.played else None,
               played_rounds_upper_bound=h.limit - h.opening + 1 if h.limit >= h.opening else None,
               settlement_witness_version=1, committed_horizon=h.metadata, timing_end_witnesses=closure.timing_witnesses,
               terminal_absent_fields=(list(WINNER_METRICS) + ["eventual_winner_seat"] if winner is None and
                                       (ended is False or (won is False and condition == "human_defeated_multi_survivor")) else []),
               rounds_sha256=hashlib.sha256((folder/"rounds.tsv").read_bytes()).hexdigest() if closure.snapshot else None)
    return Settlement(h.tables, obs, closure.snapshot, closure.timing, closure.played, h.observed, closure.closing_round)
