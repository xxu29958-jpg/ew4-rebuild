"""Endgame save/snapshot verification and campaign record extraction."""
from __future__ import annotations

from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
from typing import Any, Dict, List, Optional, Sequence, Union
import zlib

from .io_and_identity import (
    _folder_campaign_identity,
    _power_index,
    _safe_float,
    _safe_int,
    records,
    round,
)


def endgame_report(folder: Union[Path, str], window: int = 50) -> Dict[str, Any]:
    folder = Path(folder)
    if window <= 0:
        raise ValueError("The observation window must be positive")
    if not (folder / "final.ew4save").is_file():
        raise ValueError(f"Missing final game save in {folder}")
    steps = int((folder / "steps.txt").read_text(encoding="utf-8-sig").strip())
    played = [int(row["round"]) for row in records(folder / "timing.tsv")]
    if not played:
        raise ValueError(f"No played rounds in {folder}")
    window_rounds = played[-window:]
    first_round, last_round = window_rounds[0], window_rounds[-1]
    round_rows_all = list(records(folder / "rounds.tsv"))
    seats = {}
    for row in round_rows_all:
        seats[int(row["seat"])] = row

    control = {}
    for row in records(folder / "cities.tsv"):
        if not first_round <= int(row["round"]) <= last_round:
            continue
        tile, before, after = (int(row[key]) for key in ("tile", "previous_seat", "new_seat"))
        if tile not in control:
            control[tile] = [before]
        if control[tile][-1] != before:
            raise ValueError(f"Broken city ownership history at hex {tile}, step {row['step']}")
        control[tile].append(after)

    # Backward compatibility: early observations omit both the defeat flag and the remnant ledger.
    # Ownership and unit counts remain observable in those runs.
    if not seats or not _has_complete_terminal_country_snapshot(folder, round_rows_all, played_rounds=played):
        raise ValueError(f"Incomplete final country snapshot in {folder}")
    final_round = max(int(row["round"]) for row in seats.values())
    without_cities = {seat: row for seat, row in seats.items() if int(row["cities"]) == 0 and int(row["units"]) > 0}
    actions = {seat: Counter() for seat in without_cities}
    if actions:
        for row in records(folder / "commands.tsv"):
            seat = int(row["seat"])
            if seat not in actions or not first_round <= int(row["round"]) <= last_round:
                continue
            kind = row["kind"]
            if kind in ("1", "move") and row["source"] != row["target"]:
                actions[seat]["marches"] += 1
            if kind in ("3", "10", "attack", "steady_attack"):
                actions[seat]["attacks"] += 1
    cityless = []
    for seat, row in sorted(without_cities.items()):
        cityless.append({"country": row["country"], "seat": seat, "units": int(row["units"]),
                        "ports": int(row["ports"]), "gold": int(row["gold"]), "food": int(row["food"]),
                        "marches": actions[seat]["marches"], "attacks": actions[seat]["attacks"]})
    return {
        "observed_steps": steps,
        "first_played_round": first_round, "last_played_round": last_round, "final_snapshot_round": final_round,
        "countries_holding_cities": sum(int(r["cities"]) > 0 for r in seats.values()),
        "surviving_countries": (sum(int(r["defeated"]) == 0 for r in seats.values())
                                if "defeated" in next(iter(seats.values())) else None),
        "city_transfers": sum(len(owners) - 1 for owners in control.values()),
        "distinct_cities_transferred": len(control),
        "cities_with_changed_final_owner": sum(owners[0] != owners[-1] for owners in control.values()),
        "city_history": [{"tile": tile, "owners": owners} for tile, owners in sorted(control.items())],
        "countries_with_troops_but_no_cities": cityless,
    }


def _decode_save_battle_round(save_path: Path) -> Optional[int]:
    """Decode state.battle.round from a CRC-verified EW4CPPS save file."""
    if not save_path.is_file():
        return None
    try:
        b = save_path.read_bytes()
    except OSError:
        return None
    if len(b) < 200 or not b.startswith(b"EW4CPPS\x00"):
        return None
    ver, = struct.unpack_from("<I", b, 8)
    if ver < 1 or ver == 17 or ver > 28:
        return None
    exp_crc, = struct.unpack_from("<I", b, len(b) - 4)
    if (zlib.crc32(memoryview(b)[:-4]) & 0xFFFFFFFF) != exp_crc:
        return None

    end_cands: List[int] = []
    pos_crc = len(b) - 4
    if ver >= 9:
        if b[pos_crc - 1] == 0:
            end_cands.append(pos_crc - 1)
        if pos_crc >= 13 and b[pos_crc - 13] == 1:
            end_cands.append(pos_crc - 13)
    else:
        end_cands.append(pos_crc)

    ai_ends: List[int] = []
    tail_fixed = 128 + (8 if ver >= 21 else 0) + 8 + 16
    for vp_start in end_cands:
        if ver >= 6:
            if vp_start >= 1 + tail_fixed + 16 and b[vp_start - 1] == 0:
                ai_ends.append(vp_start - 1 - tail_fixed)
            for n_sh in range(0, 16):
                sh_start = vp_start - 5 - n_sh * 116
                if sh_start < tail_fixed + 16:
                    break
                if b[sh_start] == 1 and struct.unpack_from("<I", b, sh_start + 1)[0] == n_sh:
                    ai_ends.append(sh_start - tail_fixed)
        elif vp_start >= tail_fixed + 16:
            ai_ends.append(vp_start - tail_fixed)

    def _try_parse_from(start_off: int, target_end: int) -> Optional[int]:
        o = start_off
        if o + 17 > target_end:
            return None
        gm, rnd, rlim, vmode = struct.unpack_from("<iiii", b, o)
        o += 16
        if not (0 <= gm <= 16 and 1 <= rnd <= 100000 and 0 <= rlim <= 100000 and 0 <= vmode <= 16):
            return None
        pw_has = b[o]
        o += 1
        if pw_has > 1:
            return None
        if pw_has == 1:
            if o >= target_end or b[o] > 1:
                return None
            o += 1
        if o + 4 > target_end:
            return None
        n_ev, = struct.unpack_from("<I", b, o)
        o += 4
        if n_ev > 4096 or o + n_ev * 41 > target_end:
            return None
        for i in range(n_ev):
            if b[o + i * 41 + 40] > 1:
                return None
        o += n_ev * 41
        if o + 8 > target_end:
            return None
        c_med, n_tav = struct.unpack_from("<iI", b, o)
        o += 8
        if c_med < 0 or n_tav > 1024 or o + n_tav * 108 > target_end:
            return None
        o += n_tav * 108
        if ver >= 11:
            if o + 4 > target_end:
                return None
            n_cc, = struct.unpack_from("<I", b, o)
            o += 4
            if n_cc > 4096 or o + n_cc * 4 > target_end:
                return None
            o += n_cc * 4
        if ver >= 22:
            if o + 8 > target_end:
                return None
            emode, _gver = struct.unpack_from("<iI", b, o)
            o += 8
            if emode not in (0, 1, 2) or o + 4 > target_end:
                return None
            n_req, = struct.unpack_from("<I", b, o)
            o += 4
            if n_req > 4096 or o + n_req * 4 + 23 > target_end:
                return None
            o += n_req * 4 + 16
            if b[o] > 1:
                return None
            o += 5
            if b[o] > 1 or b[o + 1] > 1:
                return None
            o += 2
        if o + 9 > target_end:
            return None
        o += 8
        for opt_sz in ([4] + ([4] if ver >= 3 else []) + ([16] if ver >= 4 else [])):
            if o >= target_end or b[o] > 1:
                return None
            p_fl = b[o]
            o += 1
            if p_fl:
                if o + opt_sz > target_end:
                    return None
                o += opt_sz
        if o + 8 > target_end:
            return None
        o += 8
        if ver >= 2:
            if o + 4 > target_end:
                return None
            n_cr, = struct.unpack_from("<I", b, o)
            o += 4
            if n_cr > 4096 or o + n_cr * 4 + 4 > target_end:
                return None
            o += n_cr * 4
            n_rc, = struct.unpack_from("<I", b, o)
            o += 4
            if n_rc > 4096:
                return None
            for _ in range(n_rc):
                fixed_cs = 4 + 53 + (8 if ver >= 2 else 0)
                if o + fixed_cs > target_end or b[o + 4 + 48] > 1:
                    return None
                o += fixed_cs
                if ver >= 21:
                    if o >= target_end or b[o] > 1:
                        return None
                    tr_p = b[o]
                    o += 1
                    if tr_p:
                        if o + 8 > target_end:
                            return None
                        slen, = struct.unpack_from("<I", b, o + 4)
                        o += 8
                        if slen > 4096 or o + slen > target_end:
                            return None
                        o += slen
        if o >= target_end or b[o] > 1:
            return None
        if b[o] == 1:
            if o + 26 > target_end or b[o + 25] > 1:
                return None
            o += 26
        else:
            o += 1
        if o >= target_end or b[o] > 1:
            return None
        o += 25 if b[o] == 1 else 1
        return rnd if o == target_end else None

    found: set[int] = set()
    for ae in ai_ends:
        lo = max(16, ae - 65536)
        for cand in range(ae - 30, lo - 1, -1):
            r_val = _try_parse_from(cand, ae)
            if r_val is not None:
                found.add(r_val)
                break
    return next(iter(found)) if len(found) == 1 else None


def _file_ends_with_newline(fp: Path) -> bool:
    if not fp.is_file():
        return False
    try:
        sz = fp.stat().st_size
        if sz <= 0:
            return False
        with fp.open("rb") as fh:
            fh.seek(sz - 1)
            return fh.read(1) in (b"\n", b"\r")
    except OSError:
        return False


def _has_complete_terminal_country_snapshot(
    folder: Path,
    round_rows: Optional[Sequence[Dict[str, str]]] = None,
    *,
    played_rounds: Optional[Sequence[int]] = None,
    max_cmd_round: Optional[int] = None,
    city_events: Optional[Sequence[Dict[str, str]]] = None,
) -> bool:
    rounds_p = folder / "rounds.tsv"
    if not _file_ends_with_newline(rounds_p):
        return False
    r_list = list(round_rows) if round_rows is not None else list(records(rounds_p))
    if not r_list:
        return False
    seat_counts: Counter[int] = Counter()
    last_round_by_seat: Dict[int, int] = {}
    last_defeated_by_seat: Dict[int, int] = {}
    first_seat: Optional[int] = None
    first_seat_rounds: List[int] = []
    for row in r_list:
        s_id = int(row["seat"])
        rnd = int(row["round"])
        if first_seat is None:
            first_seat = s_id
        if s_id == first_seat:
            first_seat_rounds.append(rnd)
        seat_counts[s_id] += 1
        last_round_by_seat[s_id] = rnd
        last_defeated_by_seat[s_id] = _safe_int(row.get("defeated"), 0)

    if len(set(seat_counts.values())) != 1:
        return False
    n_snaps = next(iter(seat_counts.values()))
    if n_snaps < 2:
        return False
    final_snap_round = max(last_round_by_seat.values())
    if any(rv != final_snap_round for rv in last_round_by_seat.values()):
        return False
    cnt_at_final = sum(1 for rv in first_seat_rounds if rv == final_snap_round)

    timing_p = folder / "timing.tsv"
    if timing_p.is_file():
        t_rnds = list(played_rounds) if played_rounds is not None else [int(r["round"]) for r in records(timing_p)]
        if not t_rnds or n_snaps < len(t_rnds) + 1 or final_snap_round < max(t_rnds):
            return False

    commands_p = folder / "commands.tsv"
    if commands_p.is_file():
        if max_cmd_round is None:
            max_cmd_round = max((int(r["round"]) for r in records(commands_p)), default=0)
        if max_cmd_round > 0 and not (
            final_snap_round > max_cmd_round or (final_snap_round == max_cmd_round and cnt_at_final >= 2)
        ):
            return False

    tm_p = folder / "theater-metrics.tsv"
    has_hegemony_win = False
    if tm_p.is_file():
        tm_counts: Counter[int] = Counter()
        max_tm_r = 0
        for tr in records(tm_p):
            ts = int(tr["seat"])
            tr_r = int(tr["round"])
            tm_counts[ts] += 1
            if tr_r > max_tm_r:
                max_tm_r = tr_r
            if (
                tr_r == final_snap_round
                and _safe_int(tr.get("hegemony_total"), 0) > 0
                and _safe_int(tr.get("hegemony_controlled"), 0) >= _safe_int(tr.get("hegemony_total"), 0)
                and _safe_int(tr.get("hegemony_hold"), 0) >= 2
            ):
                has_hegemony_win = True
        if tm_counts and (n_snaps < max(tm_counts.values()) or final_snap_round < max_tm_r):
            return False

    cities_p = folder / "cities.tsv"
    if cities_p.is_file():
        c_list = city_events if city_events is not None else list(records(cities_p))
        max_ci_r = max((int(r["round"]) for r in c_list), default=0)
        if max_ci_r > 0 and final_snap_round < max_ci_r:
            return False

    ct_p = folder / "country-turns.tsv"
    max_ct_next = 0
    if ct_p.is_file():
        ct_list = list(records(ct_p))
        max_ct_r = max((int(r["round"]) for r in ct_list), default=0)
        max_ct_next = max((_safe_int(r.get("next_step"), 0) for r in ct_list), default=0)
        if max_ct_r > 0 and not (
            final_snap_round > max_ct_r or (final_snap_round == max_ct_r and cnt_at_final >= 2)
        ):
            return False

    eg_p = folder / "endgame.json"
    has_bound_eg = False
    if eg_p.is_file():
        try:
            eg_obj = json.loads(eg_p.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError):
            eg_obj = None
        if isinstance(eg_obj, dict):
            eg_fsr = _safe_int(eg_obj.get("final_snapshot_round"), 0)
            if eg_fsr > 0:
                if final_snap_round < eg_fsr:
                    return False
                if final_snap_round == eg_fsr:
                    has_bound_eg = True

    has_bound_steps = False
    steps_p = folder / "steps.txt"
    if steps_p.is_file():
        try:
            rec_steps: Optional[int] = int(steps_p.read_text(encoding="utf-8-sig").strip())
        except (OSError, ValueError):
            rec_steps = None
        if rec_steps is not None and rec_steps >= 0:
            if ct_p.is_file() and rec_steps > 0 and max_ct_next < rec_steps:
                return False
            if rec_steps == 0 or (ct_p.is_file() and max_ct_next >= rec_steps):
                has_bound_steps = True

    has_bound_final_save = False
    final_save_p = folder / "final.ew4save"
    if final_save_p.is_file():
        try:
            fs_head = final_save_p.open("rb").read(8)
            fs_size = final_save_p.stat().st_size
        except OSError:
            fs_head, fs_size = b"", 0
        if fs_head == b"EW4CPPS\x00":
            saved_round = _decode_save_battle_round(final_save_p)
            if saved_round is not None:
                if final_snap_round != saved_round:
                    return False
                has_bound_final_save = True
        elif fs_size > 0:
            has_bound_final_save = True

    has_obs_limit_reached = False
    exp_p = folder / "experiment.tsv"
    if exp_p.is_file():
        exp_r = list(records(exp_p))
        if exp_r and str(exp_r[0].get("observation_rounds", "")).strip():
            obs_lim = _safe_int(exp_r[0].get("observation_rounds"), 0)
            if obs_lim > 0 and final_snap_round >= obs_lim + 1:
                has_obs_limit_reached = True
    has_game_over = (
        cnt_at_final >= 2
        or sum(1 for dv in last_defeated_by_seat.values() if dv == 0) <= 1
        or has_hegemony_win
    )
    return bool(has_bound_final_save or has_bound_steps or has_bound_eg or has_obs_limit_reached or has_game_over)


def _verified_endgame_player_won(
    folder: Path,
    final_snap_round: Optional[int],
    win_transfers: Optional[int],
    *,
    _snap_verified: bool = False,
) -> Optional[bool]:
    if not _snap_verified and (folder / "rounds.tsv").is_file():
        if not _has_complete_terminal_country_snapshot(folder):
            return None
    endgame_path = folder / "endgame.json"
    if endgame_path.is_file():
        try:
            eg = json.loads(endgame_path.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError):
            eg = None
        if isinstance(eg, dict) and eg.get("player_won") is not None:
            ok = True
            if final_snap_round is not None and "final_snapshot_round" in eg and eg["final_snapshot_round"] != final_snap_round:
                ok = False
            if win_transfers is not None and "city_transfers" in eg and eg["city_transfers"] != win_transfers:
                ok = False
            steps_p = folder / "steps.txt"
            if steps_p.is_file() and "observed_steps" in eg:
                try:
                    if eg["observed_steps"] != int(steps_p.read_text(encoding="utf-8-sig").strip()):
                        ok = False
                except ValueError:
                    ok = False
            if ok:
                return bool(eg["player_won"])
    if (
        (folder / "final.ew4save").is_file()
        and (folder / "steps.txt").is_file()
        and (folder / "timing.tsv").is_file()
        and (folder / "rounds.tsv").is_file()
        and (folder / "cities.tsv").is_file()
        and (folder / "commands.tsv").is_file()
    ):
        try:
            rep = endgame_report(folder)
        except ValueError as exc:
            if "Incomplete final country snapshot" in str(exc):
                return None
            raise
        if rep.get("player_won") is not None:
            return bool(rep["player_won"])
    return None


def _extract_campaign_record(
    case_input: Union[Path, str, Dict[str, Any]],
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Compute unified composite campaign score U_i(T_k, s) and trajectory stats."""
    if isinstance(case_input, dict):
        has_explicit_seat = "seat" in case_input and case_input["seat"] is not None
        has_explicit_seed = "seed" in case_input and case_input["seed"] is not None
        s_id = int(case_input["seat"]) if has_explicit_seat else (seat if seat is not None else 0)
        seed = str(case_input["seed"]).strip() if has_explicit_seed else "unknown"
        pbr_raw = case_input.get("power_by_round")
        power_curve = [float(x) for x in case_input.get("power_curve", [])]
        power_by_round: Optional[Dict[int, float]] = None
        has_round_identity = False
        rec_folder = case_input.get("folder")
        folder_id: Dict[str, Any] = {}
        if isinstance(rec_folder, str) and Path(rec_folder).is_dir():
            folder_id = _folder_campaign_identity(Path(rec_folder))
        if isinstance(pbr_raw, dict) and pbr_raw:
            power_by_round = {int(k): float(v) for k, v in pbr_raw.items()}
            has_round_identity = True
        elif (
            isinstance(case_input.get("rounds"), list)
            and len(case_input["rounds"]) == len(power_curve)
            and len(power_curve) > 0
        ):
            power_by_round = {int(r): float(v) for r, v in zip(case_input["rounds"], power_curve)}
            has_round_identity = True
        else:
            if isinstance(rec_folder, str) and (Path(rec_folder) / "rounds.tsv").is_file():
                rebuilt = _extract_campaign_record(Path(rec_folder), seat=s_id if has_explicit_seat else seat)
                if has_explicit_seed and seed != str(rebuilt["seed"]).strip():
                    rebuilt["_identity_mismatch"] = f"declared seed {seed} != folder seed {rebuilt['seed']}"
                if has_explicit_seat and rebuilt.get("_exp_seat") is not None and s_id != int(rebuilt["_exp_seat"]):
                    rebuilt["_identity_mismatch"] = f"declared seat {s_id} != folder seat {rebuilt['_exp_seat']}"
                if "score" in case_input and case_input["score"] is not None:
                    # Only keep caller override if it differs materially from rounded folder score
                    if abs(float(case_input["score"]) - round(rebuilt["score"], 4)) > 1e-4:
                        rebuilt["score"] = float(case_input["score"])
                return rebuilt
        if not has_explicit_seed and folder_id.get("exp_seed"):
            seed = str(folder_id["exp_seed"])
        id_mismatch: Optional[str] = None
        if folder_id.get("sidecar_conflict"):
            id_mismatch = str(folder_id["sidecar_conflict"])
        elif isinstance(rec_folder, str) and Path(rec_folder).is_dir() and (
            folder_id.get("exp_seed") is None or folder_id.get("exp_seat") is None
        ):
            id_mismatch = f"missing experiment.tsv campaign identity in {rec_folder}"
        elif has_explicit_seed and folder_id.get("exp_seed") and seed != str(folder_id["exp_seed"]):
            id_mismatch = f"declared seed {seed} != folder seed {folder_id['exp_seed']}"
        elif has_explicit_seat and folder_id.get("exp_seat") is not None and s_id != int(folder_id["exp_seat"]):
            id_mismatch = f"declared seat {s_id} != folder seat {folder_id['exp_seat']}"
        if "score" in case_input and case_input["score"] is not None:
            score = float(case_input["score"])
            init_c = _safe_int(case_input.get("initial_cities"), 0)
            fin_c = _safe_int(case_input.get("final_cities"), init_c)
            init_str = _safe_int(case_input.get("initial_strength"), 0)
            fin_str = _safe_int(case_input.get("final_strength"), init_str)
            won = case_input.get("player_won")
            defeated = bool(case_input.get("defeated", False))
            out_rec = {
                "seat": s_id,
                "seed": seed,
                "score": score,
                "initial_cities": init_c,
                "final_cities": fin_c,
                "initial_strength": init_str,
                "final_strength": fin_str,
                "player_won": won,
                "survived": not defeated and (fin_c > 0 or fin_str > 0),
                "power_curve": power_curve,
                "power_by_round": power_by_round,
                "has_round_identity": has_round_identity,
                "_exp_seed": folder_id.get("exp_seed"),
                "_exp_seat": folder_id.get("exp_seat"),
                "_r1doc_sig": folder_id.get("r1doc_sig"),
                "_initial_save_sha256": folder_id.get("initial_save_sha256"),
                "_identity_mismatch": id_mismatch,
            }
            if isinstance(rec_folder, str):
                out_rec["folder"] = rec_folder
            return out_rec
        init_c = _safe_int(case_input.get("initial_cities"), 0)
        fin_c = _safe_int(case_input.get("final_cities"), init_c)
        init_str = _safe_int(case_input.get("initial_strength"), 0)
        fin_str = _safe_int(case_input.get("final_strength"), init_str)
        fin_gold = _safe_int(case_input.get("final_gold"), 0)
        fin_ind = _safe_int(case_input.get("final_industry"), 0)
        won = case_input.get("player_won")
        defeated = bool(case_input.get("defeated", False))
        outcome_bonus = 1000.0 if won is True else (-500.0 if (won is False or defeated) else 0.0)
        score = (
            100.0 * (fin_c - init_c)
            + 0.15 * (fin_str - init_str)
            + 0.05 * (fin_gold + fin_ind)
            + outcome_bonus
        )
        out_rec2 = {
            "seat": s_id,
            "seed": seed,
            "score": score,
            "initial_cities": init_c,
            "final_cities": fin_c,
            "initial_strength": init_str,
            "final_strength": fin_str,
            "player_won": won,
            "survived": not defeated and (fin_c > 0 or fin_str > 0),
            "power_curve": power_curve,
            "power_by_round": power_by_round,
            "has_round_identity": has_round_identity,
            "_exp_seed": folder_id.get("exp_seed"),
            "_exp_seat": folder_id.get("exp_seat"),
            "_r1doc_sig": folder_id.get("r1doc_sig"),
            "_initial_save_sha256": folder_id.get("initial_save_sha256"),
            "_identity_mismatch": id_mismatch,
        }
        if isinstance(rec_folder, str):
            out_rec2["folder"] = rec_folder
        return out_rec2

    folder = Path(case_input)
    folder_id = _folder_campaign_identity(folder)
    exp_seed = folder_id.get("exp_seed")
    exp_seat = folder_id.get("exp_seat")
    hint_seed = folder_id.get("hint_seed")
    hint_seat = folder_id.get("hint_seat")
    s_id = seat if seat is not None else (int(hint_seat) if hint_seat is not None else 0)
    seed = str(hint_seed) if hint_seed is not None else folder.name
    raw_id_mismatch: Optional[str] = None
    if folder_id.get("sidecar_conflict"):
        raw_id_mismatch = str(folder_id["sidecar_conflict"])
    elif exp_seed is None or exp_seat is None:
        raw_id_mismatch = f"missing experiment.tsv campaign identity in {folder}"
    elif seat is not None and int(seat) != int(exp_seat):
        raw_id_mismatch = f"requested seat {seat} != folder seat {exp_seat}"

    rounds_tsv = folder / "rounds.tsv"
    if not rounds_tsv.is_file():
        return {
            "seat": s_id,
            "seed": seed,
            "folder": str(folder),
            "score": 0.0,
            "initial_cities": 0,
            "final_cities": 0,
            "initial_strength": 0,
            "final_strength": 0,
            "player_won": None,
            "survived": False,
            "rounds": [],
            "power_curve": [],
            "power_by_round": None,
            "has_round_identity": False,
            "_missing_rounds_tsv": True,
            "_exp_seed": exp_seed,
            "_exp_seat": exp_seat,
            "_r1doc_sig": folder_id.get("r1doc_sig"),
            "_initial_save_sha256": folder_id.get("initial_save_sha256"),
            "_identity_mismatch": raw_id_mismatch,
        }

    seat_rows = [r for r in records(rounds_tsv) if int(r["seat"]) == s_id]
    if not seat_rows:
        raise ValueError(f"No rounds.tsv snapshots for seat {s_id} in {folder}")

    first, final = seat_rows[0], seat_rows[-1]
    init_c, fin_c = int(first["cities"]), int(final["cities"])
    init_str, fin_str = int(first["strength"]), int(final["strength"])
    fin_gold, fin_ind = int(final["gold"]), int(final["industry"])
    defeated = _safe_int(final.get("defeated"), 0) != 0 or (fin_c == 0 and fin_str == 0)

    win_t_rec: Optional[int] = None
    if (folder / "cities.tsv").is_file() and (folder / "timing.tsv").is_file():
        t_pl = [int(r["round"]) for r in records(folder / "timing.tsv")]
        if t_pl:
            wf, wl = t_pl[-50:][0], t_pl[-50:][-1]
            win_t_rec = sum(1 for r in records(folder / "cities.tsv") if wf <= int(r["round"]) <= wl)
    won = _verified_endgame_player_won(folder, int(final["round"]), win_t_rec)

    outcome_bonus = 1000.0 if won is True else (-500.0 if (won is False or defeated) else 0.0)
    score = (
        100.0 * (fin_c - init_c)
        + 0.15 * (fin_str - init_str)
        + 0.05 * (fin_gold + fin_ind)
        + outcome_bonus
    )
    power_by_round = {int(r["round"]): _power_index(int(r["cities"]), int(r["strength"])) for r in seat_rows}
    ordered_rounds = sorted(power_by_round.keys())
    power_curve = [power_by_round[r] for r in ordered_rounds]
    return {
        "seat": s_id,
        "seed": seed,
        "folder": str(folder),
        "score": score,
        "initial_cities": init_c,
        "final_cities": fin_c,
        "initial_strength": init_str,
        "final_strength": fin_str,
        "player_won": won,
        "survived": not defeated,
        "rounds": ordered_rounds,
        "power_curve": power_curve,
        "power_by_round": power_by_round,
        "has_round_identity": True,
        "_exp_seed": exp_seed,
        "_exp_seat": exp_seat,
        "_r1doc_sig": folder_id.get("r1doc_sig"),
        "_initial_save_sha256": folder_id.get("initial_save_sha256"),
        "_identity_mismatch": raw_id_mismatch,
    }
