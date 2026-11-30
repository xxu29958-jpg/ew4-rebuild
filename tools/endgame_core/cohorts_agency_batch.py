"""Multi-run aggregators for Dim 5 (Agency), Dim 6 (Blunder Recovery), and batch dispatcher."""
from __future__ import annotations

from collections import defaultdict
import hashlib
import os
from pathlib import Path
import statistics
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple, Union

from .cohorts_skill_replay import compute_replayability_metrics, compute_skill_trace
from .combat_and_endgame import _extract_campaign_record
from .experience import experience_metrics
from .io_and_identity import (
    _folder_campaign_identity,
    _normalize_declared_seeds,
    _parse_id_set,
    _resolve_batch_path,
    _safe_float,
    _tsv_relation,
    jaccard_distance,
    records,
    round,
)


def _first_present(row: Dict[str, Any], keys: Sequence[str], default: Optional[float] = None) -> Optional[float]:
    for k in keys:
        if k in row and row[k] not in (None, ""):
            return _safe_float(row[k], 0.0 if default is None else default)
    return default


def _first_present_str(row: Dict[str, Any], keys: Sequence[str]) -> Optional[str]:
    for k in keys:
        if k in row and row[k] not in (None, ""):
            return str(row[k])
    return None


def _norm_pairwise_diff(a: float, b: float, scale_floor: float = 1.0) -> float:
    denom = max(scale_floor, abs(a), abs(b))
    return min(1.0, abs(a - b) / denom)


def _pareto_dominates(u_a: Sequence[float], u_b: Sequence[float], eps: float = 1e-9) -> bool:
    return (
        all(a >= b - eps for a, b in zip(u_a, u_b))
        and any(a > b + eps for a, b in zip(u_a, u_b))
    )


def compute_agency_metrics(
    counterfactual_tsv: Union[Path, str, Sequence[Dict[str, Any]]],
) -> Dict[str, Any]:
    """Dim 5 — Sid Meier Interesting Decisions: Causal Downstream Divergence & 4-Axis Pareto Non-Dominance."""
    source_tsv: Optional[str] = None
    if isinstance(counterfactual_tsv, (Path, str)):
        source_tsv = str(counterfactual_tsv)
        rows = list(records(Path(counterfactual_tsv)))
    else:
        rows = list(counterfactual_tsv)
    if not rows:
        raise ValueError("Empty counterfactual agency dataset")

    # Group by decision checkpoint if multiple checkpoints exist in the TSV
    groups: Dict[str, List[Dict[str, Any]]] = defaultdict(list)
    for row in rows:
        gid = _first_present_str(row, ("decision_id", "checkpoint", "case_id"))
        if gid is None:
            if any(k in row for k in ("seed", "seat", "round")):
                gid = f"{row.get('scenario', '')}:{row.get('seed', '')}:{row.get('seat', '')}:{row.get('round', '')}"
            else:
                gid = "default"
        groups[gid].append(row)

    decision_reports: List[Dict[str, Any]] = []
    for gid, g_rows in sorted(groups.items()):
        if len(g_rows) < 2:
            continue
        options = []
        for idx, r in enumerate(g_rows):
            opt_name = _first_present_str(
                r, ("option", "branch", "choice", "action", "doctrine", "label", "candidate_id")
            ) or f"opt_{idx}"

            city_set_str = _first_present_str(r, ("owned_cities", "captured_cities", "city_tiles", "city_set"))
            city_set = _parse_id_set(city_set_str) if city_set_str is not None else None
            city_val = _first_present(r, ("final_cities", "cities", "net_cities", "cities_delta", "axis_territory"), 0.0) or 0.0

            front_set_str = _first_present_str(r, ("front_tiles", "unit_tiles", "active_sectors", "target_tiles", "sectors"))
            front_set = _parse_id_set(front_set_str) if front_set_str is not None else None
            front_val = _first_present(r, ("front_shift", "front_progress", "front_score", "sector", "isolated_units"), 0.0) or 0.0

            str_val = _first_present(r, ("final_strength", "strength", "own_strength", "force_strength", "strength_delta", "axis_force"), 0.0) or 0.0

            econ_explicit = _first_present(r, ("econ_score", "economy_score", "economy", "treasury", "econ_delta", "axis_economy"))
            if econ_explicit is not None:
                econ_val = econ_explicit
            else:
                g_val = _first_present(r, ("final_gold", "gold", "money"), 0.0) or 0.0
                i_val = _first_present(r, ("final_industry", "industry"), 0.0) or 0.0
                f_val = _first_present(r, ("final_food", "food"), 0.0) or 0.0
                econ_val = g_val + i_val + 0.5 * f_val

            # 4-axis utility vector (all higher-is-better)
            u_territory = _first_present(r, ("axis_territory", "territory_score", "net_cities", "cities_delta", "final_cities", "cities"), city_val) or 0.0
            u_force = _first_present(r, ("axis_force", "force_score", "force_preservation", "strength_delta", "final_strength", "strength"), str_val) or 0.0
            u_economy = _first_present(r, ("axis_economy", "economy_score", "econ_delta", "econ_score"), econ_val) or 0.0
            u_coalition = _first_present(
                r,
                (
                    "axis_coalition", "axis_strategic", "axis_tempo", "coalition_score",
                    "ally_cities_delta", "ally_cities", "hegemony_controlled",
                    "objective_score", "enemy_losses", "kills", "front_security",
                ),
            )
            if u_coalition is None:
                iso = _first_present(r, ("isolated_units",), 0.0) or 0.0
                u_coalition = -iso

            options.append({
                "name": opt_name,
                "city_set": city_set,
                "city_val": city_val,
                "front_set": front_set,
                "front_val": front_val,
                "str_val": str_val,
                "econ_val": econ_val,
                "axes": (u_territory, u_force, u_economy, u_coalition),
            })

        cdd_city_pairs: List[float] = []
        cdd_front_pairs: List[float] = []
        cdd_str_pairs: List[float] = []
        cdd_econ_pairs: List[float] = []
        n_opt = len(options)

        for i in range(n_opt):
            for j in range(i + 1, n_opt):
                oi, oj = options[i], options[j]
                if oi["city_set"] is not None and oj["city_set"] is not None:
                    cdd_city_pairs.append(jaccard_distance(oi["city_set"], oj["city_set"]))
                else:
                    cdd_city_pairs.append(_norm_pairwise_diff(oi["city_val"], oj["city_val"], 1.0))

                if oi["front_set"] is not None and oj["front_set"] is not None:
                    cdd_front_pairs.append(jaccard_distance(oi["front_set"], oj["front_set"]))
                else:
                    cdd_front_pairs.append(_norm_pairwise_diff(oi["front_val"], oj["front_val"], 1.0))

                cdd_str_pairs.append(_norm_pairwise_diff(oi["str_val"], oj["str_val"], 10.0))
                cdd_econ_pairs.append(_norm_pairwise_diff(oi["econ_val"], oj["econ_val"], 10.0))

        cdd_city = sum(cdd_city_pairs) / len(cdd_city_pairs)
        cdd_front = sum(cdd_front_pairs) / len(cdd_front_pairs)
        cdd_str = sum(cdd_str_pairs) / len(cdd_str_pairs)
        cdd_econ = sum(cdd_econ_pairs) / len(cdd_econ_pairs)
        cdd_comp = 0.25 * (cdd_city + cdd_front + cdd_str + cdd_econ)

        # 4-Axis Pareto frontier & Opportunity Cost
        non_dominated: List[str] = []
        dominated_by: Dict[str, List[str]] = {}
        for i in range(n_opt):
            doms = [
                options[j]["name"]
                for j in range(n_opt)
                if i != j and _pareto_dominates(options[j]["axes"], options[i]["axes"])
            ]
            if not doms:
                non_dominated.append(options[i]["name"])
            else:
                dominated_by[options[i]["name"]] = doms

        pareto_ratio = len(non_dominated) / n_opt
        has_no_brainer = (len(non_dominated) == 1 and n_opt >= 2)

        # Opportunity cost: for each non-dominated option, max normalized sacrifice on any axis vs best option
        axis_max = [max(o["axes"][k] for o in options) for k in range(4)]
        axis_min = [min(o["axes"][k] for o in options) for k in range(4)]
        nd_set = set(non_dominated)
        opp_costs: List[float] = []
        for o in options:
            if o["name"] not in nd_set:
                continue
            sacrifices = []
            for k in range(4):
                span = axis_max[k] - axis_min[k]
                if span > 1e-9:
                    sacrifices.append((axis_max[k] - o["axes"][k]) / span)
            opp_costs.append(max(sacrifices) if sacrifices else 0.0)
        mean_opp_cost = sum(opp_costs) / len(opp_costs) if opp_costs else 0.0

        decision_reports.append({
            "decision_id": gid,
            "n_options": n_opt,
            "cdd_city": cdd_city,
            "cdd_front": cdd_front,
            "cdd_str": cdd_str,
            "cdd_econ": cdd_econ,
            "cdd_composite": cdd_comp,
            "pareto_non_dominated_count": len(non_dominated),
            "pareto_non_dominated_options": non_dominated,
            "dominated_options": dominated_by,
            "pareto_non_dominance_ratio": pareto_ratio,
            "has_no_brainer": has_no_brainer,
            "mean_opportunity_cost": mean_opp_cost,
        })

    if not decision_reports:
        raise ValueError("No counterfactual decision group had >= 2 options")

    n_dec = len(decision_reports)
    out_ag: Dict[str, Any] = {
        "precision_mode": "float64_unrounded",
        "decisions_evaluated": n_dec,
        "cdd_city": sum(d["cdd_city"] for d in decision_reports) / n_dec,
        "cdd_front": sum(d["cdd_front"] for d in decision_reports) / n_dec,
        "cdd_str": sum(d["cdd_str"] for d in decision_reports) / n_dec,
        "cdd_econ": sum(d["cdd_econ"] for d in decision_reports) / n_dec,
        "cdd_composite": sum(d["cdd_composite"] for d in decision_reports) / n_dec,
        "pareto_non_dominance_ratio": sum(d["pareto_non_dominance_ratio"] for d in decision_reports) / n_dec,
        "no_brainer_rate": sum(1 for d in decision_reports if d["has_no_brainer"]) / n_dec,
        "mean_opportunity_cost": sum(d["mean_opportunity_cost"] for d in decision_reports) / n_dec,
        "decisions": decision_reports,
    }
    if source_tsv is not None:
        out_ag["source_tsv"] = source_tsv
    return out_ag


def compute_blunder_recovery_metrics(
    clean_dir: Union[Path, str, Dict[str, Any]],
    blunder_local_dir: Union[Path, str, Dict[str, Any]],
    blunder_enhanced_dir: Union[Path, str, Dict[str, Any]],
    seat: Optional[int] = None,
    expected_seed: Optional[Union[str, int]] = None,
) -> Dict[str, Any]:
    """Dim 6 — Gomme & Bartle Mistake Recovery Elasticity R_rec."""
    clean = _extract_campaign_record(clean_dir, seat=seat)
    eff_seat = seat if seat is not None else clean["seat"]
    loc_seat_arg = eff_seat if (isinstance(blunder_local_dir, dict) and "seat" not in blunder_local_dir) else seat
    enh_seat_arg = eff_seat if (isinstance(blunder_enhanced_dir, dict) and "seat" not in blunder_enhanced_dir) else seat
    b_loc = _extract_campaign_record(blunder_local_dir, seat=loc_seat_arg)
    b_enh = _extract_campaign_record(blunder_enhanced_dir, seat=enh_seat_arg)

    c_seed = str(clean["seed"]).strip()
    l_seed = str(b_loc["seed"]).strip()
    e_seed = str(b_enh["seed"]).strip()
    seeds_match = (c_seed == l_seed == e_seed) and (
        expected_seed is None or c_seed == str(expected_seed).strip()
    )
    seats_match = (clean["seat"] == b_loc["seat"] == b_enh["seat"]) and all(
        rec.get("_exp_seat") in (None, clean["seat"]) for rec in (clean, b_loc, b_enh)
    )
    no_rec_mismatch = all(not rec.get("_identity_mismatch") for rec in (clean, b_loc, b_enh))
    loc_init_sha = b_loc.get("_initial_save_sha256")
    enh_init_sha = b_enh.get("_initial_save_sha256")
    if loc_init_sha is not None or enh_init_sha is not None:
        checkpoint_ok = (loc_init_sha is not None and loc_init_sha == enh_init_sha)
    else:
        checkpoint_ok = True
    triplet_valid = bool(seeds_match and seats_match and no_rec_mismatch and checkpoint_ok)

    u_clean = clean["score"]
    u_loc = b_loc["score"]
    u_enh = b_enh["score"]

    damage_local = u_clean - u_loc
    damage_enhanced = u_clean - u_enh
    recovery_gain = u_enh - u_loc
    blunder_effective = damage_local > 1e-6

    missing_rounds_any = any(rec.get("_missing_rounds_tsv") for rec in (clean, b_loc, b_enh))
    transient_witness: Optional[Dict[str, Any]] = None
    if not triplet_valid:
        r_rec: Optional[float] = None
        transient_alignment = "mismatched_campaign_identity"
    elif missing_rounds_any:
        r_rec = None
        transient_alignment = "missing_round_identity"
    elif blunder_effective:
        r_rec = recovery_gain / damage_local
        transient_alignment = "common_round"
    else:
        # Pair transient blunder troughs strictly by common campaign round (never raw array index).
        if clean.get("has_round_identity") and b_loc.get("has_round_identity"):
            c_pbr = clean.get("power_by_round") or {}
            l_pbr = b_loc.get("power_by_round") or {}
            shared_rounds = sorted(set(c_pbr.keys()) & set(l_pbr.keys()))
            best_round = max(shared_rounds, key=lambda r: (c_pbr[r] - l_pbr[r], -r)) if shared_rounds else None
            max_gap = (c_pbr[best_round] - l_pbr[best_round]) if best_round is not None else 0.0
            r_rec = (recovery_gain / max_gap) if max_gap > 1e-6 else None
            transient_alignment = "common_round"
            transient_witness = {
                "clean_power_by_round": {str(r): c_pbr[r] for r in sorted(c_pbr.keys())},
                "blunder_local_power_by_round": {str(r): l_pbr[r] for r in sorted(l_pbr.keys())},
                "shared_rounds": shared_rounds,
                "max_gap_round": best_round if max_gap > 1e-6 else None,
                "transient_gap": max_gap if max_gap > 1e-6 else None,
            }
        elif not (clean.get("power_curve") and b_loc.get("power_curve")):
            r_rec = None
            transient_alignment = "common_round"
            transient_witness = {
                "clean_power_by_round": {},
                "blunder_local_power_by_round": {},
                "shared_rounds": [],
                "max_gap_round": None,
                "transient_gap": None,
            }
        else:
            r_rec = None
            transient_alignment = "missing_round_identity"

    # Trough-to-final rebound inside enhanced run
    e_curve = b_enh.get("power_curve") or []
    trough_recovery = 0.0
    if len(e_curve) >= 2:
        trough = min(e_curve)
        peak_ref = max(max(e_curve), 1.0)
        trough_recovery = (e_curve[-1] - trough) / peak_ref

    out_br: Dict[str, Any] = {
        "precision_mode": "float64_unrounded",
        "transient_alignment": transient_alignment,
        "seat": eff_seat,
        "seed": clean["seed"],
        "clean_score": u_clean,
        "blunder_local_score": u_loc,
        "blunder_enhanced_score": u_enh,
        "clean_final_cities": clean["final_cities"],
        "blunder_local_final_cities": b_loc["final_cities"],
        "blunder_enhanced_final_cities": b_enh["final_cities"],
        "clean_survived": clean["survived"],
        "local_survived": b_loc["survived"],
        "enhanced_survived": b_enh["survived"],
        "blunder_damage_local": damage_local,
        "blunder_damage_enhanced": damage_enhanced,
        "recovery_gain_enhanced_vs_local": recovery_gain,
        "blunder_effective": blunder_effective,
        "recovery_elasticity": r_rec,
        "trough_recovery_enhanced": trough_recovery,
    }
    if not triplet_valid:
        out_br["triplet_valid"] = False
        out_br["clean_seed"] = c_seed
        out_br["blunder_local_seed"] = l_seed
        out_br["blunder_enhanced_seed"] = e_seed
        out_br["checkpoint_matched"] = checkpoint_ok
    if transient_witness is not None:
        out_br.update(transient_witness)
    if "folder" in clean and "folder" in b_loc and "folder" in b_enh:
        out_br["clean_folder"] = clean["folder"]
        out_br["blunder_local_folder"] = b_loc["folder"]
        out_br["blunder_enhanced_folder"] = b_enh["folder"]
    return out_br


def _same_campaign_observation(d1: Path, d2: Path) -> bool:
    if os.path.normcase(os.path.abspath(str(d1))) == os.path.normcase(os.path.abspath(str(d2))):
        return True
    if not (d1.is_dir() and d2.is_dir()):
        return False
    f1_fin = d1 / "final.ew4save"
    f2_fin = d2 / "final.ew4save"
    is_synth_1 = f1_fin.is_file() and f1_fin.stat().st_size == 8 and f1_fin.read_bytes() == b"EW4SYNTH"
    is_synth_2 = f2_fin.is_file() and f2_fin.stat().st_size == 8 and f2_fin.read_bytes() == b"EW4SYNTH"
    r1_exp = list(records(d1 / "experiment.tsv")) if (d1 / "experiment.tsv").is_file() else []
    r2_exp = list(records(d2 / "experiment.tsv")) if (d2 / "experiment.tsv").is_file() else []
    if is_synth_1 and is_synth_2 and r1_exp and r2_exp:
        if (r1_exp[0].get("seed"), r1_exp[0].get("tuning")) != (r2_exp[0].get("seed"), r2_exp[0].get("tuning")):
            return False
    cfg_keys = ("scenario", "seat", "seed", "player_policy", "enemy_policy", "domination", "steady", "tuning")
    exp_same_cfg = (
        not (r1_exp and r2_exp)
        or tuple(r1_exp[0].get(k, "") for k in cfg_keys) == tuple(r2_exp[0].get(k, "") for k in cfg_keys)
    )
    if not (r1_exp and r2_exp):
        f1_init = d1 / "initial.ew4save"
        f2_init = d2 / "initial.ew4save"
        if f1_init.is_file() and f2_init.is_file():
            if hashlib.sha256(f1_init.read_bytes()).hexdigest() != hashlib.sha256(f2_init.read_bytes()).hexdigest():
                exp_same_cfg = False
    has_non_synth_fin = f1_fin.is_file() and f2_fin.is_file() and not (is_synth_1 and is_synth_2)
    fin_rel = "EMPTY"
    if has_non_synth_fin:
        b1_fin = f1_fin.read_bytes()
        b2_fin = f2_fin.read_bytes()
        if b1_fin and b2_fin:
            if b1_fin == b2_fin:
                fin_rel = "EQUAL"
            elif exp_same_cfg and (b1_fin.startswith(b2_fin) or b2_fin.startswith(b1_fin)):
                fin_rel = "PREFIX"
            else:
                return False
    prim_rels: Dict[str, str] = {}
    for fn in ("commands.tsv", "rounds.tsv"):
        p1, p2 = d1 / fn, d2 / fn
        if p1.is_file() and p2.is_file():
            rel = _tsv_relation(p1, p2)
            prim_rels[fn] = rel
            if rel == "DISAGREE":
                return False
    aux_rels: Dict[str, str] = {}
    for fn in ("theater-metrics.tsv", "cities.tsv", "merit-ledger.tsv", "unit-lineage.tsv", "honors.tsv", "diplomacy-events.tsv"):
        p1, p2 = d1 / fn, d2 / fn
        if p1.is_file() and p2.is_file():
            rel = _tsv_relation(p1, p2)
            aux_rels[fn] = rel
            if rel == "DISAGREE":
                return False
    if fin_rel == "EQUAL" or "EQUAL" in prim_rels.values():
        return True
    if is_synth_1 and is_synth_2:
        if "PREFIX" in prim_rels.values() and exp_same_cfg:
            return True
        if not (d1 / "commands.tsv").is_file() or not (d2 / "commands.tsv").is_file():
            return exp_same_cfg
        return False
    if exp_same_cfg:
        if fin_rel == "PREFIX" or "PREFIX" in prim_rels.values():
            return True
        if any(rel in ("EQUAL", "PREFIX") for rel in aux_rels.values()):
            return True
    return False


def run_batch_metrics(
    spec: Dict[str, Any],
    cli_seat: Optional[int] = None,
    base_dir: Optional[Union[Path, str]] = None,
) -> Dict[str, Any]:
    """Run any combination of batch metric aggregators specified by JSON config."""
    bdir = Path(base_dir).resolve() if base_dir is not None else None
    out: Dict[str, Any] = {}
    has_outer_seat = "seat" in spec and spec["seat"] is not None
    outer_decl_seat: Optional[int] = int(spec["seat"]) if has_outer_seat else None
    active_streams = sum(
        bool(spec.get(k))
        for k in ("skill_trace", "tiers", "replayability", "blunder_recovery", "triplets")
    )
    outer_seeds = spec.get("seeds") if ("seeds" in spec and active_streams == 1) else None

    st_spec_key = "skill_trace" if ("skill_trace" in spec and spec["skill_trace"]) else (
        "tiers" if ("tiers" in spec and spec["tiers"]) else None
    )
    if st_spec_key is not None:
        st_cfg = spec[st_spec_key]
        if isinstance(st_cfg, dict) and "seat" in st_cfg and st_cfg["seat"] is not None:
            st_default_decl_seat: Optional[int] = int(st_cfg["seat"])
            st_env_conflict = has_outer_seat and outer_decl_seat != st_default_decl_seat
        else:
            st_default_decl_seat = outer_decl_seat
            st_env_conflict = False
        st_seeds = st_cfg["seeds"] if (isinstance(st_cfg, dict) and "seeds" in st_cfg) else outer_seeds
        tiers_raw = st_cfg["tiers"] if isinstance(st_cfg, dict) else st_cfg
        st_cli_conflict: Optional[str] = "outer seat conflicts with inner skill_trace seat" if st_env_conflict else None
        tiers_eff: Any = tiers_raw
        if isinstance(tiers_raw, list):
            tiers_eff = []
            for t in tiers_raw:
                if isinstance(t, dict):
                    t_decl = int(t["seat"]) if ("seat" in t and t["seat"] is not None) else st_default_decl_seat
                    if cli_seat is not None and t_decl is not None and t_decl != int(cli_seat) and st_cli_conflict is None:
                        st_cli_conflict = f"CLI --seat {cli_seat} conflicts with batch skill_trace seat"
                    t_eff_seat = int(cli_seat) if cli_seat is not None else t_decl
                    t_cdirs = t.get("case_dirs")
                    t_upd = dict(t)
                    if isinstance(t_cdirs, list):
                        t_upd["case_dirs"] = [_resolve_batch_path(cp, bdir) for cp in t_cdirs]
                    if t_eff_seat is not None:
                        t_upd["seat"] = t_eff_seat
                    tiers_eff.append(t_upd)
                else:
                    if cli_seat is not None and st_default_decl_seat is not None and st_default_decl_seat != int(cli_seat) and st_cli_conflict is None:
                        st_cli_conflict = f"CLI --seat {cli_seat} conflicts with batch skill_trace seat"
                    tiers_eff.append(t)
        st_seat = int(cli_seat) if cli_seat is not None else st_default_decl_seat
        st_res = compute_skill_trace(
            tiers_eff,
            seat=st_seat,
            expected_seeds=st_seeds,
            extra_cohort_error=st_cli_conflict,
        )
        out["skill_trace"] = st_res

    if "replayability" in spec and spec["replayability"]:
        rep_cfg = spec["replayability"]
        if isinstance(rep_cfg, dict) and "seat" in rep_cfg and rep_cfg["seat"] is not None:
            rep_decl_seat: Optional[int] = int(rep_cfg["seat"])
            rep_env_conflict = has_outer_seat and outer_decl_seat != rep_decl_seat
        else:
            rep_decl_seat = outer_decl_seat
            rep_env_conflict = False
        rep_seat = int(cli_seat) if cli_seat is not None else rep_decl_seat
        rep_seeds = rep_cfg["seeds"] if (isinstance(rep_cfg, dict) and "seeds" in rep_cfg) else outer_seeds
        rep_dirs_raw = rep_cfg["case_dirs"] if isinstance(rep_cfg, dict) else rep_cfg
        rep_dirs = [_resolve_batch_path(rp, bdir) for rp in rep_dirs_raw] if isinstance(rep_dirs_raw, list) else rep_dirs_raw
        rep_res = compute_replayability_metrics(rep_dirs, seat=rep_seat, expected_seeds=rep_seeds)
        if rep_env_conflict or (
            cli_seat is not None and rep_decl_seat is not None and rep_decl_seat != int(cli_seat)
        ):
            rep_res["cohort_valid"] = False
            rep_res["cohort_error"] = (
                "outer seat conflicts with inner replayability seat"
                if rep_env_conflict
                else f"CLI --seat {cli_seat} conflicts with batch replayability seat"
            )
            rep_res["seat"] = None
            for rk in (
                "focal_captured_city_jaccard_distance",
                "global_captured_city_jaccard_distance",
                "global_city_conqueror_jaccard_distance",
                "diplomatic_graph_jaccard_distance",
                "opening_axis_jsd",
                "focal_opening_sector_jsd",
                "focal_opening_target_jsd",
                "focal_city_milestone_levenshtein",
                "global_city_milestone_levenshtein",
                "doctrine_entropy_retention_ratio",
            ):
                rep_res[rk] = None
            rep_res["entropy_retention_curve"] = {}
        out["replayability"] = rep_res

    if "agency" in spec and spec["agency"]:
        ag_cfg = spec["agency"]
        ag_path = _resolve_batch_path(ag_cfg["tsv"] if isinstance(ag_cfg, dict) else ag_cfg, bdir)
        out["agency"] = compute_agency_metrics(ag_path)

    br_spec_key = "blunder_recovery" if ("blunder_recovery" in spec and spec["blunder_recovery"]) else (
        "triplets" if ("triplets" in spec and spec["triplets"]) else None
    )
    if br_spec_key is not None:
        br_cfg = spec[br_spec_key]
        if isinstance(br_cfg, dict) and "triplets" in br_cfg:
            if "seat" in br_cfg and br_cfg["seat"] is not None:
                br_default_decl_seat: Optional[int] = int(br_cfg["seat"])
                br_env_conflict = has_outer_seat and outer_decl_seat != br_default_decl_seat
            else:
                br_default_decl_seat = outer_decl_seat
                br_env_conflict = False
            br_seeds_raw = br_cfg["seeds"] if "seeds" in br_cfg else outer_seeds
            triplets = br_cfg["triplets"]
        else:
            br_default_decl_seat = outer_decl_seat
            br_env_conflict = False
            br_seeds_raw = outer_seeds
            triplets = br_cfg if isinstance(br_cfg, list) else [br_cfg]
        decl_br_seeds, decl_br_err = _normalize_declared_seeds(br_seeds_raw)
        br_results: List[Dict[str, Any]] = []
        for t in triplets:
            t_decl_seat = (
                int(t["seat"])
                if (isinstance(t, dict) and "seat" in t and t["seat"] is not None)
                else br_default_decl_seat
            )
            eff_t_seat = int(cli_seat) if cli_seat is not None else t_decl_seat
            r = compute_blunder_recovery_metrics(
                _resolve_batch_path(t["clean_dir"], bdir) if isinstance(t, dict) and "clean_dir" in t else t["clean_dir"],
                _resolve_batch_path(t["blunder_local_dir"], bdir) if isinstance(t, dict) and "blunder_local_dir" in t else t["blunder_local_dir"],
                _resolve_batch_path(t["blunder_enhanced_dir"], bdir) if isinstance(t, dict) and "blunder_enhanced_dir" in t else t["blunder_enhanced_dir"],
                seat=eff_t_seat,
                expected_seed=t.get("seed") if isinstance(t, dict) else None,
            )
            if br_env_conflict or (
                cli_seat is not None and t_decl_seat is not None and t_decl_seat != int(cli_seat)
            ):
                r["triplet_valid"] = False
                r["recovery_elasticity"] = None
                r["transient_alignment"] = "mismatched_campaign_identity"
            br_results.append(r)
        seen_br_campaigns: set[Tuple[int, str]] = set()
        seen_br_folders: set[str] = set()
        has_duplicate_campaign = False
        for r in br_results:
            ck = (int(r["seat"]), str(r["seed"]).strip())
            if ck in seen_br_campaigns:
                has_duplicate_campaign = True
            seen_br_campaigns.add(ck)
            for fk in ("clean_folder", "blunder_local_folder", "blunder_enhanced_folder"):
                if isinstance(r.get(fk), str) and r[fk].strip():
                    nf = os.path.normcase(os.path.abspath(r[fk]))
                    if nf in seen_br_folders:
                        has_duplicate_campaign = True
                    seen_br_folders.add(nf)
        has_invalid_triplet = any(r.get("triplet_valid") is False for r in br_results)
        has_seed_decl_mismatch = (
            decl_br_err is not None
            or (
                decl_br_seeds is not None
                and (
                    len(br_results) != len(decl_br_seeds)
                    or {str(r["seed"]).strip() for r in br_results} != set(decl_br_seeds)
                )
            )
        )
        has_missing_id = any(r.get("transient_alignment") == "missing_round_identity" for r in br_results)
        valid_r = [r["recovery_elasticity"] for r in br_results if r["recovery_elasticity"] is not None]
        if has_invalid_triplet or has_duplicate_campaign or has_seed_decl_mismatch:
            align_reason = (
                "mismatched_campaign_identity"
                if has_invalid_triplet
                else ("duplicate_campaign_identity" if has_duplicate_campaign else "mismatched_declared_seeds")
            )
            br_inv_out: Dict[str, Any] = {
                "precision_mode": "float64_unrounded",
                "transient_alignment": align_reason,
                "triplet_valid": False,
                "n_cases": len(br_results),
                "mean_recovery_elasticity": None,
                "enhanced_survival_rate": sum(1 for r in br_results if r["enhanced_survived"]) / max(1, len(br_results)),
                "cases": br_results,
            }
            if decl_br_seeds is not None:
                br_inv_out["declared_seeds"] = decl_br_seeds
            out["blunder_recovery"] = br_inv_out
        else:
            out["blunder_recovery"] = {
                "precision_mode": "float64_unrounded",
                "transient_alignment": "missing_round_identity" if has_missing_id else "common_round",
                "n_cases": len(br_results),
                "mean_recovery_elasticity": None if has_missing_id else (statistics.mean(valid_r) if valid_r else None),
                "enhanced_survival_rate": sum(1 for r in br_results if r["enhanced_survived"]) / max(1, len(br_results)),
                "cases": br_results,
            }

    if "experience_runs" in spec and spec["experience_runs"]:
        exp_items: List[Dict[str, Any]] = []
        seen_exp_runs: set[Tuple[str, int]] = set()
        seen_exp_dirs_by_seat: Dict[int, List[Path]] = defaultdict(list)
        pre_dirs_by_seat: Dict[int, List[Path]] = defaultdict(list)
        pre_seen_keys: set[Tuple[str, int]] = set()
        resolved_exp_specs: List[Tuple[Any, Optional[int]]] = []
        for item in spec["experience_runs"]:
            d_p = _resolve_batch_path(item["dir"] if isinstance(item, dict) else item, bdir)
            item_decl_seat = (
                int(item["seat"])
                if (isinstance(item, dict) and "seat" in item and item["seat"] is not None)
                else outer_decl_seat
            )
            if cli_seat is not None and item_decl_seat is not None and item_decl_seat != int(cli_seat):
                raise ValueError(
                    f"CLI --seat {cli_seat} conflicts with declared experience_runs seat {item_decl_seat}"
                )
            s_p = int(cli_seat) if cli_seat is not None else item_decl_seat
            resolved_exp_specs.append((d_p, s_p))
            cur_p = Path(d_p)
            if cur_p.is_dir():
                fid_pre = _folder_campaign_identity(cur_p)
                if not fid_pre.get("sidecar_conflict"):
                    hs = fid_pre.get("hint_seat")
                    eff_pre_s = int(s_p) if s_p is not None else (int(hs) if hs is not None else None)
                    if eff_pre_s is not None and (hs is None or int(hs) == eff_pre_s):
                        rk_pre = (os.path.normcase(os.path.abspath(str(d_p))), eff_pre_s)
                        if rk_pre in pre_seen_keys or any(
                            _same_campaign_observation(prev_d, cur_p) for prev_d in pre_dirs_by_seat[eff_pre_s]
                        ):
                            raise ValueError(f"Duplicate campaign observation {rk_pre} in experience_runs")
                        pre_seen_keys.add(rk_pre)
                        pre_dirs_by_seat[eff_pre_s].append(cur_p)
        for d_p, s_p in resolved_exp_specs:
            res_m = experience_metrics(d_p, seat=s_p)
            seat_m = int(res_m["seat"])
            cur_dir = Path(d_p)
            rk = (os.path.normcase(os.path.abspath(str(d_p))), seat_m)
            if rk in seen_exp_runs or any(_same_campaign_observation(prev_d, cur_dir) for prev_d in seen_exp_dirs_by_seat[seat_m]):
                raise ValueError(f"Duplicate campaign observation {rk} in experience_runs")
            seen_exp_runs.add(rk)
            seen_exp_dirs_by_seat[seat_m].append(cur_dir)
            exp_items.append(res_m)
        out["experience_runs"] = exp_items

    return out
