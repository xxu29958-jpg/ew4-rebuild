"""Endgame save/snapshot verification and campaign record extraction."""
from __future__ import annotations

from collections import Counter
import hashlib
import json
from pathlib import Path
from typing import Any, Dict, List, Optional, Union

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
    seats = {}
    for row in records(folder / "rounds.tsv"):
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
    final_round = max(int(row["round"]) for row in seats.values())
    if any(int(row["round"]) != final_round for row in seats.values()):
        raise ValueError(f"Incomplete final country snapshot in {folder}")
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


def _verified_endgame_player_won(
    folder: Path,
    final_snap_round: Optional[int],
    win_transfers: Optional[int],
) -> Optional[bool]:
    rounds_p = folder / "rounds.tsv"
    if rounds_p.is_file():
        try:
            raw_r = rounds_p.read_bytes()
        except OSError:
            return None
        if not raw_r or not raw_r.endswith((b"\n", b"\r")):
            return None
        r_seats: Dict[int, int] = {}
        for r_row in records(rounds_p):
            r_seats[int(r_row["seat"])] = int(r_row["round"])
        if not r_seats or any(rv != max(r_seats.values()) for rv in r_seats.values()):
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
