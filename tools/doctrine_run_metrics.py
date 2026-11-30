"""Classify recorded commands and extract doctrine behavior and fitness inputs."""
from __future__ import annotations
import csv
import math
from pathlib import Path
from typing import Any, Dict, List, Tuple

COMMAND_KIND_MAP: Dict[str, str] = {
    "1": "move",
    "move": "move",
    "3": "attack",
    "attack": "attack",
    "10": "attack",  # steady_attack
    "steady_attack": "attack",
    "4": "card",
    "card": "card",
    "9": "commander",
    "commander": "commander",
    "11": "manufacture",
    "manufacture": "manufacture",
    "12": "dispatch",
    "dispatch": "dispatch",
    "13": "trade",
    "trade": "trade",
    "15": "reform",
    "reform": "reform",
    "17": "repair",
    "repair": "repair",
    "end": "end",
}

DEFAULT_R7_SAMPLE_DIR = Path(
    r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\historical-dice-survival\seed_1805"
)

QUADRANT_ARCHETYPES: Tuple[Tuple[str, Tuple[float, float], Tuple[Tuple[float, float], Tuple[float, float]]], ...] = (
    ("continental_push", (0.80, 0.20), ((0.50, 1.00), (0.00, 0.50))),
    ("defensive_depth", (0.20, 0.20), ((0.00, 0.50), (0.00, 0.50))),
    ("maritime_flank", (0.80, 0.80), ((0.50, 1.00), (0.50, 1.00))),
    ("coalition_support", (0.25, 0.80), ((0.00, 0.50), (0.50, 1.00))),
)


def _clamp01(x: float) -> float:
    return max(0.0, min(1.0, float(x)))


def _safe_float(row: Dict[str, str], key: str, default: float = 0.0) -> float:
    raw = row.get(key)
    if raw is None or raw == "":
        return default
    try:
        v = float(raw)
        return v if math.isfinite(v) else default
    except ValueError:
        return default


# ---------------------------------------------------------------------------
# 1. Real-Log Phenotypic Behavioral Descriptor & Performance Extractor
# ---------------------------------------------------------------------------

def extract_run_metrics(outdir: Path, seat: int) -> Dict[str, Any]:
    """Extract phenotypic BDs (BD1, BD2, BD3 in [0, 1]) and raw score J from real EW4 logs.

    Gracefully supports both current R7 TSV schemas and future Wave 1/4 enriched columns
    in rounds.tsv, commands.tsv, cities.tsv, theater-metrics.tsv, and isolated-forces.tsv.
    """
    outdir = Path(outdir)
    rounds_path = outdir / "rounds.tsv"
    if not rounds_path.is_file():
        raise FileNotFoundError(f"Missing rounds.tsv in {outdir}")

    seat_rounds: List[Dict[str, str]] = []
    max_global_round = 1
    with rounds_path.open("r", encoding="utf-8", newline="") as fh:
        for row in csv.DictReader(fh, delimiter="\t"):
            r_num = int(_safe_float(row, "round", 1))
            if r_num > max_global_round:
                max_global_round = r_num
            if int(_safe_float(row, "seat", -1)) == seat:
                seat_rounds.append(row)

    if not seat_rounds:
        raise ValueError(f"Seat {seat} not found in {rounds_path}")

    r0 = seat_rounds[0]
    rf = seat_rounds[-1]
    country_tag = r0.get("country", f"seat_{seat}")
    n_rounds = len(seat_rounds)

    # Commands breakdown
    cmd_counts: Dict[str, int] = {
        "move": 0, "attack": 0, "card": 0, "trade": 0, "reform": 0,
        "repair": 0, "manufacture": 0, "dispatch": 0, "commander": 0, "end": 0,
    }
    commands_path = outdir / "commands.tsv"
    if commands_path.is_file():
        with commands_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) != seat:
                    continue
                norm = COMMAND_KIND_MAP.get((row.get("kind") or "").strip(), "other")
                if norm in cmd_counts:
                    cmd_counts[norm] += 1

    # City flip counts from cities.tsv
    cities_gained_log = 0
    cities_lost_log = 0
    cities_path = outdir / "cities.tsv"
    if cities_path.is_file():
        with cities_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "new_seat", -1)) == seat:
                    cities_gained_log += 1
                if int(_safe_float(row, "previous_seat", -1)) == seat:
                    cities_lost_log += 1

    # Theater metrics
    tm_rows: List[Dict[str, str]] = []
    tm_path = outdir / "theater-metrics.tsv"
    if tm_path.is_file():
        with tm_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) == seat:
                    tm_rows.append(row)

    # Isolated forces fallback
    iso_rows_count = 0
    iso_path = outdir / "isolated-forces.tsv"
    if iso_path.is_file():
        with iso_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) == seat:
                    iso_rows_count += 1

    # Aggregate statistics from rounds.tsv
    init_cities = max(1.0, _safe_float(r0, "cities", 1.0))
    fin_cities = _safe_float(rf, "cities", 0.0)
    init_str = max(1.0, _safe_float(r0, "strength", 1.0))
    fin_str = _safe_float(rf, "strength", 0.0)
    final_kills = _safe_float(rf, "kills", 0.0)
    defeated = _safe_float(rf, "defeated", 0.0) > 0.5

    total_city_gains = max(sum(_safe_float(r, "city_gains") for r in seat_rounds), float(cities_gained_log))
    total_units_removed = sum(_safe_float(r, "units_removed") for r in seat_rounds)
    total_units_created = sum(_safe_float(r, "units_created") for r in seat_rounds)
    mean_units = sum(_safe_float(r, "units") for r in seat_rounds) / max(1, n_rounds)
    mean_ships = sum(_safe_float(r, "ships") for r in seat_rounds) / max(1, n_rounds)
    advance_rounds = sum(1 for r in seat_rounds if int(_safe_float(r, "mission", 1)) == 0)
    expedition_rounds = sum(
        1 for r in seat_rounds
        if _safe_float(r, "expedition_transport") > 0 or _safe_float(r, "expedition_ship") > 0
    )
    depot_active_rounds = sum(
        1 for r in seat_rounds
        if _safe_float(r, "manufacturing") > 0 or _safe_float(r, "depot_stock") > 0
    )
    alive_rounds = sum(1 for r in seat_rounds if _safe_float(r, "defeated") < 0.5)

    # Aggregate statistics from theater-metrics.tsv (with Wave 1/4 enriched optional column support)
    if tm_rows:
        mean_dirs = sum(_safe_float(r, "directive_count") for r in tm_rows) / len(tm_rows)
        mean_reserves = sum(_safe_float(r, "assigned_reserves") for r in tm_rows) / len(tm_rows)
        mean_support_money = sum(_safe_float(r, "support_money") for r in tm_rows) / len(tm_rows)
        mean_support_ind = sum(_safe_float(r, "support_industry") for r in tm_rows) / len(tm_rows)
        mean_isolated = sum(_safe_float(r, "isolated_units") for r in tm_rows) / len(tm_rows)
        max_heg_ctrl = max(_safe_float(r, "hegemony_controlled") for r in tm_rows)
        max_heg_tot = max(_safe_float(r, "hegemony_total") for r in tm_rows)
        max_dip_events = max(_safe_float(r, "diplomatic_events") for r in tm_rows)
        has_adv_dir = "advance_directives" in tm_rows[0]
        if has_adv_dir:
            tot_d = sum(max(0.0, _safe_float(r, "directive_count")) for r in tm_rows)
            adv_d = sum(max(0.0, _safe_float(r, "advance_directives")) for r in tm_rows)
            adv_directive_frac = (adv_d / tot_d) if tot_d > 0 else (advance_rounds / max(1, n_rounds))
        else:
            adv_directive_frac = advance_rounds / max(1, n_rounds)
        has_aid_sent = "aid_sent" in tm_rows[0]
        aid_sent_avg = (
            sum(_safe_float(r, "aid_sent") for r in tm_rows) / len(tm_rows)
            if has_aid_sent else 0.0
        )
        has_econ_ratio = "econ_spend_ratio" in tm_rows[0]
        enriched_econ_ratio = (
            sum(_safe_float(r, "econ_spend_ratio") for r in tm_rows) / len(tm_rows)
            if has_econ_ratio else None
        )
    else:
        mean_dirs = 1.0
        mean_reserves = 0.0
        mean_support_money = 0.0
        mean_support_ind = 0.0
        mean_isolated = iso_rows_count / max(1, n_rounds)
        max_heg_ctrl = 0.0
        max_heg_tot = 0.0
        max_dip_events = 0.0
        adv_directive_frac = advance_rounds / max(1, n_rounds)
        aid_sent_avg = 0.0
        enriched_econ_ratio = None

    # --- BD1: Operational Aggression & Tempo in [0, 1] ---
    combat_moves = cmd_counts["attack"] + cmd_counts["move"] + cmd_counts["repair"]
    attack_frac = cmd_counts["attack"] / max(1, combat_moves)
    attack_tempo = _clamp01(attack_frac / 0.35)
    capture_tempo = _clamp01((total_city_gains / max(1.0, n_rounds)) / 0.60)
    bd1 = _clamp01(0.45 * _clamp01(adv_directive_frac) + 0.35 * attack_tempo + 0.20 * capture_tempo)

    # --- BD2: Maritime/Coalition Projection vs Continental Concentration in [0, 1] ---
    naval_share = _clamp01((mean_ships / max(1.0, mean_units)) / 0.32)
    theater_spread = _clamp01(max(0.0, mean_dirs - 1.0) / 6.5)
    coalition_signal = _clamp01(
        0.50 * (expedition_rounds / max(1, n_rounds))
        + 0.30 * _clamp01((max_dip_events + aid_sent_avg / 50.0) / 6.0)
        + 0.20 * _clamp01(mean_reserves / 4.0)
    )
    bd2 = _clamp01(0.48 * naval_share + 0.32 * theater_spread + 0.20 * coalition_signal)

    # --- BD3: Economic-to-Military Investment Ratio in [0, 1] ---
    econ_cmds = (
        cmd_counts["trade"] + cmd_counts["reform"] + cmd_counts["repair"]
        + cmd_counts["manufacture"] + cmd_counts["dispatch"]
    )
    total_active_cmds = sum(v for k, v in cmd_counts.items() if k != "end")
    econ_cmd_share = _clamp01((econ_cmds / max(1, total_active_cmds)) / 0.14)
    support_invest = _clamp01((mean_support_money + mean_support_ind) / 85.0)
    depot_invest = _clamp01(depot_active_rounds / max(1, n_rounds))
    if enriched_econ_ratio is not None:
        bd3 = _clamp01(0.50 * _clamp01(enriched_econ_ratio) + 0.30 * econ_cmd_share + 0.20 * support_invest)
    else:
        bd3 = _clamp01(0.50 * econ_cmd_share + 0.35 * support_invest + 0.15 * depot_invest)

    # --- Raw Faction Performance Score J_{s, sigma}(w) ---
    norm_city_delta = max(-1.0, min(2.0, (fin_cities - init_cities) / init_cities))
    log_kd = max(-2.5, min(2.5, math.log((final_kills + 1.0) / (total_units_removed + 1.0))))
    norm_str_delta = max(-1.0, min(2.5, (fin_str - init_str) / init_str))
    if max_heg_tot > 0.0:
        heg_progress = max_heg_ctrl / max_heg_tot
    else:
        heg_progress = _clamp01(fin_cities / max(1.0, init_cities * 1.5))
    survival_term = 1.0 if not defeated else -1.5 * (1.0 - alive_rounds / max(1.0, max_global_round))
    isolation_penalty = 0.35 * min(2.0, mean_isolated / max(1.0, mean_units))

    raw_score = (
        2.00 * norm_city_delta
        + 0.45 * log_kd
        + 0.65 * norm_str_delta
        + 0.85 * heg_progress
        + 0.75 * survival_term
        - isolation_penalty
    )

    return {
        "seat": seat,
        "country": country_tag,
        "rounds": n_rounds,
        "bd": [bd1, bd2, bd3],
        "bd1_aggression": bd1,
        "bd2_maritime_coalition": bd2,
        "bd3_economy_ratio": bd3,
        "score": raw_score,
        "components": {
            "norm_city_delta": norm_city_delta,
            "log_kd": log_kd,
            "norm_str_delta": norm_str_delta,
            "hegemony_progress": heg_progress,
            "survival_term": survival_term,
            "isolation_penalty": isolation_penalty,
            "init_cities": init_cities,
            "final_cities": fin_cities,
            "final_kills": final_kills,
            "units_created": total_units_created,
            "units_removed": total_units_removed,
            "defeated": defeated,
            "commands": cmd_counts,
        },
    }
