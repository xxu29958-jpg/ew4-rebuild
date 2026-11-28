"""Multi-seed telemetry observatory diff and synthetic test campaign builder."""
from __future__ import annotations

import csv
from pathlib import Path
import statistics
from typing import Any, Dict, Optional, Sequence, Tuple, Union

from .cohorts_skill_replay import compute_replayability_metrics
from .experience import experience_metrics
from .io_and_identity import TACTICAL_CLASSES, round


def _check_unterminated_identity_tails(
    folder: Path,
    recorded: Optional[Tuple[str, str, str, str]],
    init_sv: Optional[Dict[str, Any]],
    fin_sv: Optional[Dict[str, Any]],
    save_seed: Optional[str],
    init_seed: Optional[str],
) -> Optional[str]:
    from .io_and_identity import _RECORDING_FIELDS, _tsv_fieldnames, _uint32, records
    refs: list[Tuple[Optional[str], Optional[str], Optional[str], Optional[str]]] = []
    if recorded is not None:
        refs.append(recorded)
    if init_sv or fin_sv:
        sv_seat = fin_sv.get("human_seat") if (fin_sv and fin_sv.get("human_seat") is not None) else (init_sv.get("human_seat") if init_sv else None)
        sv_scen = (init_sv.get("world_scenario") if init_sv else None) or (fin_sv.get("world_scenario") if fin_sv else None)
        sv_seed = save_seed if save_seed is not None else (
            "" if (init_sv and init_sv.get("world_scenario") and init_sv.get("strategy_rng") is not None and init_seed is None) else None
        )
        refs.append((str(sv_seat) if sv_seat is not None else None, sv_seed, None, sv_scen))
    exp_p = folder / "experiment.tsv"
    exp_rows = list(records(exp_p)) if exp_p.is_file() else []
    if len(exp_rows) == 1 and None not in exp_rows[0]:
        er = exp_rows[0]
        if "advisor_seed" in er:
            refs.append((er.get("seat"), er.get("seed"), er.get("advisor_seed"), er.get("scenario")))
        else:
            refs.append((er.get("seat") or None, er.get("seed") or None, None, er.get("scenario") or None))

    def _u32_prefix(s: str) -> bool:
        return s == "" or s == "0" or (s[0] in "123456789" and s.isascii() and s.isdigit() and int(s) <= 0xFFFFFFFF)

    seen_exact: list[Optional[str]] = [None, None, None, None]
    seen_pref: list[str] = ["", "", "", ""]
    for name in ("rounds.tsv", "country-turns.tsv", "commands.tsv"):
        path = folder / name
        if not path.is_file():
            continue
        raw = path.read_bytes()
        if raw.endswith((b"\n", b"\r")) or max(raw.rfind(b"\n"), raw.rfind(b"\r")) < 0:
            continue
        fields = _tsv_fieldnames(path)
        if "focal_seat" not in fields:
            continue
        tail_b = raw[max(raw.rfind(b"\n"), raw.rfind(b"\r")) + 1 :]
        if not tail_b:
            continue
        dec = None
        for trim in range(4):
            try:
                dec = (tail_b[:-trim] if trim else tail_b).decode("utf-8")
                break
            except UnicodeDecodeError:
                continue
        if dec is None:
            return f"Invalid recording identity in {path}"
        parts = dec.split("\t")
        m = len(parts)
        if m > len(fields):
            return f"Invalid recording identity in {path}"
        for ri, fname in enumerate(_RECORDING_FIELDS):
            if fname not in fields or (ci := fields.index(fname)) >= m:
                continue
            val = parts[ci]
            if ci < m - 1:
                ok_fmt = _uint32(val) if ri in (0, 2) else ((val == "" or _uint32(val)) if ri == 1 else bool(val))
                if not ok_fmt:
                    return f"Invalid recording identity in {path}"
                if any(ref[ri] is not None and val != ref[ri] for ref in refs):
                    return f"Conflicting recording identity in {path}"
                if (seen_exact[ri] is not None and seen_exact[ri] != val) or (seen_pref[ri] and not val.startswith(seen_pref[ri])):
                    return f"Conflicting recording identity in {path}"
                seen_exact[ri] = val
            else:
                if ri in (0, 1, 2) and not _u32_prefix(val):
                    return f"Invalid recording identity in {path}"
                if any(ref[ri] is not None and not ref[ri].startswith(val) for ref in refs):
                    return f"Conflicting recording identity in {path}"
                if (seen_exact[ri] is not None and not seen_exact[ri].startswith(val)) or (
                    seen_pref[ri] and not (seen_pref[ri].startswith(val) or val.startswith(seen_pref[ri]))
                ):
                    return f"Conflicting recording identity in {path}"
                if len(val) > len(seen_pref[ri]):
                    seen_pref[ri] = val
    return None


def compute_observatory_diff(
    baseline_dirs: Sequence[Union[Path, str]],
    candidate_dirs: Sequence[Union[Path, str]],
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Non-blocking Multi-Seed Gameplay Telemetry Observatory diff (distribution & phase-space comparison without pass/fail gates)."""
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
                [3, 0, 101, 1001, "objective_captured", 5002, 50, "cap_5002", 6, 1, -1],
                [6, 0, 101, 1001, "force_preserved", 5003, 35, "wdr_5003", 6, 1, 0],
                [10, 0, 101, 1001, "major_victory", 5004, 80, "vic_5004", 6, 1, 1],
                [14, 0, 102, 1002, "force_preserved", 5005, 30, "wdr_5005", 7, 1, -1],
            ],
        )
        _write_tsv(
            folder / "honors.tsv",
            ["round", "country", "country_name", "commander_id", "award_id", "title", "provenance", "source_note", "fact_summary", "source_merit_indices"],
            [
                [11, 0, "fra", 101, "legion_d_honneur", "Legion of Honor", "historical", "source", "Led comeback", "0,1,2"],
                [15, 0, "fra", -1, "orig_unlinked", "Ceremonial", "game_original", "source", "No merit link", ""],
            ],
        )
        _write_tsv(
            folder / "diplomacy-events.tsv",
            ["round", "actor_a", "actor_b", "old_status", "new_status", "aid_money", "aid_industry", "reason"],
            [
                [2, 0, 1, "neutral", "war", 0, 0, "border_crisis"],
                [12, 0, 2, "allied", "allied", 40, 15, "coalition_relief_subsidy"],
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
