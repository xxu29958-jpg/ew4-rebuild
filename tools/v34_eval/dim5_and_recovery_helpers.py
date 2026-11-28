"""Round-aligned blunder recovery extractors and Dim 5 (Counterfactual Agency) evaluator."""
from __future__ import annotations

import json
from pathlib import Path
import re
import statistics
from typing import Any, Dict, List, Optional, Tuple, Union

from .common import (
    _case_int,
    _first_existing,
    _folder_campaign_identity_eval,
    _gate,
    _num_gate,
    _parse_metric_num,
    _read_json_checked,
    _resolve_json_member_path,
    _rollup_status,
    _round_display_floats,
    _sanitize_str,
    _strict_float,
    _strict_int,
    _unrounded_we,
)


def _extract_campaign_record_round_aligned(
    we,
    case_input: Any,
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Extract unrounded campaign score and campaign-round-keyed power series."""
    if isinstance(case_input, dict):
        has_explicit_seat = "seat" in case_input and case_input["seat"] is not None
        has_explicit_seed = "seed" in case_input and case_input["seed"] is not None
        s_id = int(case_input["seat"]) if has_explicit_seat else (seat if seat is not None else 0)
        pbr_raw = case_input.get("power_by_round")
        pcurve_raw = case_input.get("power_curve")
        rec_folder = case_input.get("folder")
        folder_id: Dict[str, Any] = {}
        if isinstance(rec_folder, str) and Path(rec_folder).is_dir():
            folder_id = _folder_campaign_identity_eval(we, Path(rec_folder))
            if folder_id.get("sidecar_conflict"):
                raise ValueError(str(folder_id["sidecar_conflict"]))
            if folder_id.get("exp_seed") is None or folder_id.get("exp_seat") is None:
                raise ValueError(f"missing experiment.tsv campaign identity in {rec_folder}")
            if has_explicit_seed and folder_id.get("exp_seed") and str(case_input["seed"]).strip() != str(folder_id["exp_seed"]):
                raise ValueError("campaign record seed disagrees with source folder experiment.tsv")
            if has_explicit_seat and folder_id.get("exp_seat") is not None and s_id != int(folder_id["exp_seat"]):
                raise ValueError("campaign record seat disagrees with source folder experiment.tsv")
        if isinstance(pbr_raw, dict) and pbr_raw:
            with _unrounded_we(we):
                rec = dict(we._extract_campaign_record(case_input, seat=s_id))
            if rec.get("_identity_mismatch"):
                raise ValueError(str(rec["_identity_mismatch"]))
            rec["power_by_round"] = {int(k): float(v) for k, v in pbr_raw.items()}
            rec["has_round_identity"] = True
            rec.update({k: folder_id.get(k.lstrip("_")) for k in ("_exp_seed", "_exp_seat", "_initial_save_sha256") if folder_id.get(k.lstrip("_")) is not None})
            return rec
        if isinstance(case_input.get("rounds"), list) and isinstance(pcurve_raw, list) and len(case_input["rounds"]) == len(pcurve_raw) and len(pcurve_raw) > 0:
            with _unrounded_we(we):
                rec = dict(we._extract_campaign_record(case_input, seat=s_id))
            if rec.get("_identity_mismatch"):
                raise ValueError(str(rec["_identity_mismatch"]))
            rec["power_by_round"] = {int(r): float(v) for r, v in zip(case_input["rounds"], pcurve_raw)}
            rec["has_round_identity"] = True
            rec.update({k: folder_id.get(k.lstrip("_")) for k in ("_exp_seed", "_exp_seat", "_initial_save_sha256") if folder_id.get(k.lstrip("_")) is not None})
            return rec
        if isinstance(rec_folder, str) and (Path(rec_folder) / "rounds.tsv").is_file():
            rebuilt = _extract_campaign_record_round_aligned(we, Path(rec_folder), seat=s_id if has_explicit_seat else seat)
            if has_explicit_seed and str(case_input["seed"]).strip() != str(rebuilt["seed"]).strip():
                raise ValueError("campaign record seed disagrees with source folder")
            if has_explicit_seat and rebuilt.get("_exp_seat") is not None and s_id != int(rebuilt["_exp_seat"]):
                raise ValueError("campaign record seat disagrees with source folder")
            if "score" in case_input and case_input["score"] is not None:
                sc_ov = _strict_float(case_input["score"])
                if sc_ov is None:
                    raise ValueError("non-numeric score override in campaign record")
                if abs(sc_ov - round(float(rebuilt["score"]), 4)) > 1e-4:
                    rebuilt["score"] = sc_ov
            return rebuilt
        with _unrounded_we(we):
            rec = dict(we._extract_campaign_record(case_input, seat=s_id))
        if rec.get("_identity_mismatch"):
            raise ValueError(str(rec["_identity_mismatch"]))
        rec["power_by_round"] = None
        rec["has_round_identity"] = False
        rec.update({k: folder_id.get(k.lstrip("_")) for k in ("_exp_seed", "_exp_seat", "_initial_save_sha256") if folder_id.get(k.lstrip("_")) is not None})
        return rec

    folder = Path(case_input)
    folder_id = _folder_campaign_identity_eval(we, folder)
    if folder_id.get("sidecar_conflict"):
        raise ValueError(str(folder_id["sidecar_conflict"]))
    exp_seed = folder_id.get("exp_seed")
    exp_seat = folder_id.get("exp_seat")
    if exp_seed is None or exp_seat is None:
        raise ValueError(f"missing experiment.tsv campaign identity in {folder}")
    if seat is not None and int(seat) != int(exp_seat):
        raise ValueError(f"requested seat {seat} disagrees with folder experiment.tsv seat {exp_seat}")
    s_id = seat if seat is not None else int(exp_seat)
    seed_str = str(exp_seed)

    seat_rows = [r for r in we.records(folder / "rounds.tsv") if int(r["seat"]) == s_id]
    if not seat_rows:
        raise ValueError(f"No rounds.tsv snapshots for seat {s_id} in {folder}")

    first, final = seat_rows[0], seat_rows[-1]
    init_c, fin_c = int(first["cities"]), int(final["cities"])
    init_str, fin_str = int(first["strength"]), int(final["strength"])
    fin_gold, fin_ind = int(final["gold"]), int(final["industry"])
    defeated = (int(final.get("defeated") or 0) != 0) or (fin_c == 0 and fin_str == 0)

    won: Optional[bool] = None
    vepw = getattr(we, "_verified_endgame_player_won", None)
    if callable(vepw):
        win_t_rec: Optional[int] = None
        if (folder / "cities.tsv").is_file() and (folder / "timing.tsv").is_file():
            t_pl = [int(r["round"]) for r in we.records(folder / "timing.tsv")]
            if t_pl:
                wf, wl = t_pl[-50:][0], t_pl[-50:][-1]
                win_t_rec = sum(1 for r in we.records(folder / "cities.tsv") if wf <= int(r["round"]) <= wl)
        won = vepw(folder, int(final["round"]), win_t_rec)
    elif (folder / "endgame.json").is_file():
        try:
            eg = json.loads((folder / "endgame.json").read_text(encoding="utf-8-sig"))
        except (OSError, ValueError):
            eg = None
        if isinstance(eg, dict) and eg.get("player_won") is not None:
            won = bool(eg["player_won"])

    outcome_bonus = 1000.0 if won is True else (-500.0 if (won is False or defeated) else 0.0)
    score = (
        100.0 * (fin_c - init_c)
        + 0.15 * (fin_str - init_str)
        + 0.05 * (fin_gold + fin_ind)
        + outcome_bonus
    )
    power_by_round = {int(r["round"]): 100.0 * int(r["cities"]) + 0.15 * int(r["strength"]) for r in seat_rows}
    ordered_rounds = sorted(power_by_round.keys())
    return {
        "seat": s_id,
        "seed": seed_str,
        "folder": str(folder),
        "score": score,
        "initial_cities": init_c,
        "final_cities": fin_c,
        "initial_strength": init_str,
        "final_strength": fin_str,
        "player_won": won,
        "survived": not defeated,
        "rounds": ordered_rounds,
        "power_by_round": power_by_round,
        "power_curve": [power_by_round[r] for r in ordered_rounds],
        "has_round_identity": True,
        "_exp_seed": exp_seed,
        "_exp_seat": exp_seat,
        "_initial_save_sha256": folder_id.get("initial_save_sha256"),
    }


def _compute_blunder_recovery_round_aligned(
    we,
    clean_dir: Any,
    blunder_local_dir: Any,
    blunder_enhanced_dir: Any,
    seat: Optional[int] = None,
    submitted_scores: Optional[Tuple[float, float, float]] = None,
    scores_are_unrounded: bool = False,
    reconcile_case_elasticity: Optional[Tuple[bool, Optional[float]]] = None,
    expected_seed: Optional[Any] = None,
) -> Tuple[Optional[float], Dict[str, Any]]:
    """Compute unrounded Gomme & Bartle R_rec pairing transient troughs by common campaign round."""
    clean = _extract_campaign_record_round_aligned(we, clean_dir, seat=seat)
    eff_seat = seat if seat is not None else clean["seat"]
    loc_seat_arg = eff_seat if (isinstance(blunder_local_dir, dict) and "seat" not in blunder_local_dir) else seat
    enh_seat_arg = eff_seat if (isinstance(blunder_enhanced_dir, dict) and "seat" not in blunder_enhanced_dir) else seat
    b_loc = _extract_campaign_record_round_aligned(we, blunder_local_dir, seat=loc_seat_arg)
    b_enh = _extract_campaign_record_round_aligned(we, blunder_enhanced_dir, seat=enh_seat_arg)

    c_seed = str(clean["seed"]).strip()
    l_seed = str(b_loc["seed"]).strip()
    e_seed = str(b_enh["seed"]).strip()
    if not (c_seed == l_seed == e_seed) or (expected_seed is not None and c_seed != str(expected_seed).strip()):
        raise ValueError("mismatched campaign seeds across blunder_recovery triplet")
    if not (clean["seat"] == b_loc["seat"] == b_enh["seat"]) or any(
        rec.get("_exp_seat") not in (None, clean["seat"]) for rec in (clean, b_loc, b_enh)
    ):
        raise ValueError("mismatched campaign seats across blunder_recovery triplet")
    loc_init_sha = b_loc.get("_initial_save_sha256")
    enh_init_sha = b_enh.get("_initial_save_sha256")
    if loc_init_sha is not None or enh_init_sha is not None:
        if loc_init_sha is None or loc_init_sha != enh_init_sha:
            raise ValueError("mismatched blunder resume checkpoints between local and enhanced runs")

    if submitted_scores is not None:
        if scores_are_unrounded:
            u_clean, u_loc, u_enh = float(submitted_scores[0]), float(submitted_scores[1]), float(submitted_scores[2])
        else:
            u_clean = float(submitted_scores[0]) if abs(float(submitted_scores[0]) - round(float(clean["score"]), 4)) > 1e-4 else float(clean["score"])
            u_loc = float(submitted_scores[1]) if abs(float(submitted_scores[1]) - round(float(b_loc["score"]), 4)) > 1e-4 else float(b_loc["score"])
            u_enh = float(submitted_scores[2]) if abs(float(submitted_scores[2]) - round(float(b_enh["score"]), 4)) > 1e-4 else float(b_enh["score"])
    else:
        u_clean = float(clean["score"])
        u_loc = float(b_loc["score"])
        u_enh = float(b_enh["score"])
    damage_local = u_clean - u_loc
    damage_enhanced = u_clean - u_enh
    recovery_gain = u_enh - u_loc
    blunder_effective = damage_local > 1e-6

    if blunder_effective:
        r_rec_raw: Optional[float] = recovery_gain / damage_local
        transient_alignment = "common_round"
        if reconcile_case_elasticity is not None and reconcile_case_elasticity[0]:
            re_sub = reconcile_case_elasticity[1]
            if re_sub is None:
                raise ValueError("null recovery_elasticity on effective blunder case")
            if scores_are_unrounded:
                if abs(re_sub - r_rec_raw) > 1e-9:
                    raise ValueError("recovery_elasticity disagrees with terminal scores")
            else:
                tol_eff = max(5e-4, 2e-4 * (1.0 + abs(r_rec_raw)) / max(abs(damage_local), 1e-3))
                if abs(re_sub - round(r_rec_raw, 4)) > tol_eff:
                    raise ValueError("legacy recovery_elasticity disagrees with terminal scores")
    else:
        if clean.get("has_round_identity") and b_loc.get("has_round_identity"):
            c_pbr = clean["power_by_round"] or {}
            l_pbr = b_loc["power_by_round"] or {}
            shared_rounds = sorted(set(c_pbr.keys()) & set(l_pbr.keys()))
            max_gap = max((c_pbr[r] - l_pbr[r] for r in shared_rounds), default=0.0)
            r_rec_raw = (recovery_gain / max_gap) if max_gap > 1e-6 else None
            transient_alignment = "common_round"
            if reconcile_case_elasticity is not None and reconcile_case_elasticity[0]:
                pos_gap = max(
                    (a - b for a, b in zip(clean.get("power_curve") or [], b_loc.get("power_curve") or [])),
                    default=0.0,
                )
                pos_re: Optional[float] = (recovery_gain / pos_gap) if pos_gap > 1e-6 else None
                re_sub = reconcile_case_elasticity[1]
                if re_sub is None:
                    if r_rec_raw is not None and pos_re is not None:
                        raise ValueError("null recovery_elasticity disagrees with positive source-folder transient gap")
                else:
                    if scores_are_unrounded:
                        if not any(cand is not None and abs(re_sub - cand) <= 1e-9 for cand in (r_rec_raw, pos_re)):
                            raise ValueError("recovery_elasticity disagrees with source-folder transient gap")
                    else:
                        if not any(cand is not None and abs(re_sub - round(cand, 4)) <= 5e-4 for cand in (r_rec_raw, pos_re)):
                            raise ValueError("legacy recovery_elasticity disagrees with source-folder transient gap")
        elif not (clean.get("power_curve") and b_loc.get("power_curve")):
            r_rec_raw = None
            transient_alignment = "common_round"
        else:
            r_rec_raw = None
            transient_alignment = "missing_round_identity"

    e_curve = b_enh.get("power_curve") or []
    trough_recovery = 0.0
    if len(e_curve) >= 2:
        trough = min(e_curve)
        peak_ref = max(max(e_curve), 1.0)
        trough_recovery = round((e_curve[-1] - trough) / peak_ref, 4)

    disp_case = {
        "transient_alignment": transient_alignment,
        "seat": eff_seat,
        "seed": clean["seed"],
        "clean_score": round(u_clean, 4),
        "blunder_local_score": round(u_loc, 4),
        "blunder_enhanced_score": round(u_enh, 4),
        "clean_final_cities": clean["final_cities"],
        "blunder_local_final_cities": b_loc["final_cities"],
        "blunder_enhanced_final_cities": b_enh["final_cities"],
        "clean_survived": clean["survived"],
        "local_survived": b_loc["survived"],
        "enhanced_survived": b_enh["survived"],
        "blunder_damage_local": round(damage_local, 4),
        "blunder_damage_enhanced": round(damage_enhanced, 4),
        "recovery_gain_enhanced_vs_local": round(recovery_gain, 4),
        "blunder_effective": blunder_effective,
        "recovery_elasticity": round(r_rec_raw, 4) if r_rec_raw is not None else None,
        "trough_recovery_enhanced": trough_recovery,
    }
    return r_rec_raw, disp_case


def eval_dim5_agency(
    we,
    agency_path: Optional[Path],
    gates_cfg: Dict[str, Any],
    research_root: Optional[Path] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 5: Strategic Agency (Counterfactual Opportunity Cost)"
    data: Optional[Dict[str, Any]] = None
    computed_from_native = False
    malformed_err: Optional[str] = None
    if agency_path is not None and agency_path.is_file():
        if agency_path.suffix.lower() == ".json":
            found, raw, err = _read_json_checked(agency_path)
            if found:
                if err is not None or not isinstance(raw, dict):
                    malformed_err = err or "malformed JSON root"
                else:
                    unwrapped_ag = False
                    if "agency" in raw and "cdd_composite" not in raw:
                        if not isinstance(raw["agency"], dict):
                            malformed_err = "malformed agency envelope"
                        else:
                            raw = raw["agency"]
                            unwrapped_ag = True
                    is_producer_ag = unwrapped_ag or ("decisions" in raw) or ("precision_mode" in raw) or ("cdd_city" in raw) or ("source_tsv" in raw)
                    if malformed_err is None and is_producer_ag:
                        decs_in = raw.get("decisions")
                        if not isinstance(decs_in, list) or not decs_in or not all(isinstance(d_it, dict) for d_it in decs_in):
                            malformed_err = "producer agency export lacks valid decisions list"
                        elif "decisions_evaluated" in raw and _strict_int(raw.get("decisions_evaluated")) != len(decs_in):
                            malformed_err = "agency decisions_evaluated disagrees with decisions length"
                        else:
                            d_cdds = [_strict_float(d_it.get("cdd_composite")) for d_it in decs_in]
                            hdr_cdd = _strict_float(raw.get("cdd_composite"))
                            if any(v is None for v in d_cdds) or hdr_cdd is None:
                                malformed_err = "non-numeric cdd_composite in agency decisions"
                            else:
                                exp_cdd = float(statistics.mean([float(v) for v in d_cdds if v is not None]))
                                tol_ag = 1e-9 if raw.get("precision_mode") == "float64_unrounded" else 2e-4
                                cmp_cdd = exp_cdd if raw.get("precision_mode") == "float64_unrounded" else round(exp_cdd, 4)
                                if abs(hdr_cdd - cmp_cdd) > tol_ag:
                                    malformed_err = "agency header cdd_composite disagrees with per-decision values"
                                else:
                                    for d_it in decs_in:
                                        if all(ax_k in d_it for ax_k in ("cdd_city", "cdd_front", "cdd_str", "cdd_econ")):
                                            ax_vals = [_strict_float(d_it.get(ax_k)) for ax_k in ("cdd_city", "cdd_front", "cdd_str", "cdd_econ")]
                                            if any(av is None for av in ax_vals):
                                                malformed_err = "non-numeric axis CDD in agency decision"
                                                break
                                            exp_dc = 0.25 * sum(float(av) for av in ax_vals if av is not None)
                                            cmp_dc = exp_dc if raw.get("precision_mode") == "float64_unrounded" else round(exp_dc, 4)
                                            if abs(float(_strict_float(d_it.get("cdd_composite")) or 0.0) - cmp_dc) > tol_ag:
                                                malformed_err = "agency decision cdd_composite disagrees with 4-axis CDD components"
                                                break
                    if malformed_err is None:
                        if is_producer_ag:
                            src_tsv = raw.get("source_tsv")
                            src_tsv_p = _resolve_json_member_path(src_tsv, agency_path, research_root) if isinstance(src_tsv, str) and src_tsv.strip() else None
                            if src_tsv_p is not None and src_tsv_p.is_file():
                                try:
                                    with _unrounded_we(we):
                                        rebuilt_ag = we.compute_agency_metrics(src_tsv_p)
                                    decs_reb = rebuilt_ag.get("decisions") or []
                                    decs_sub = raw.get("decisions") or []
                                    is_unr_ag = raw.get("precision_mode") == "float64_unrounded"
                                    tol_src_ag = 1e-9 if is_unr_ag else 2e-4
                                    if len(decs_reb) != len(decs_sub) or any(
                                        (
                                            ("decision_id" in ds and str(ds.get("decision_id")) != str(dr.get("decision_id")))
                                            or ("n_options" in ds and _strict_int(ds.get("n_options")) != int(dr["n_options"]))
                                            or ("pareto_non_dominated_count" in ds and _strict_int(ds.get("pareto_non_dominated_count")) != int(dr["pareto_non_dominated_count"]))
                                            or ("has_no_brainer" in ds and ds.get("has_no_brainer") is not bool(dr["has_no_brainer"]))
                                            or (
                                                "opportunity_cost" in ds and ds.get("opportunity_cost") is not None and (
                                                    _strict_float(ds.get("opportunity_cost")) is None
                                                    or abs(
                                                        float(_strict_float(ds.get("opportunity_cost")))  # type: ignore[arg-type]
                                                        - (float(dr["opportunity_cost"]) if is_unr_ag else round(float(dr["opportunity_cost"]), 4))
                                                    ) > tol_src_ag
                                                )
                                            )
                                            or abs(
                                                float(_strict_float(ds.get("cdd_composite")) or 0.0)
                                                - (float(dr["cdd_composite"]) if is_unr_ag else round(float(dr["cdd_composite"]), 4))
                                            ) > tol_src_ag
                                        )
                                        for ds, dr in zip(decs_sub, decs_reb)
                                    ):
                                        malformed_err = "agency decisions disagree with source_tsv"
                                    elif any(
                                        mk in raw and raw[mk] is not None and (
                                            _strict_float(raw.get(mk)) is None
                                            or abs(
                                                float(_strict_float(raw.get(mk)))  # type: ignore[arg-type]
                                                - (float(rebuilt_ag[mk]) if is_unr_ag else round(float(rebuilt_ag[mk]), 4))
                                            ) > tol_src_ag
                                        )
                                        for mk in ("cdd_composite", "pareto_non_dominance_ratio", "no_brainer_rate", "mean_opportunity_cost")
                                    ):
                                        malformed_err = "agency header metrics disagree with source_tsv"
                                    else:
                                        data = rebuilt_ag
                                        computed_from_native = True
                                except (OSError, ValueError, KeyError, TypeError) as exc:
                                    malformed_err = _sanitize_str(f"agency TSV error: {exc}")
                            elif raw.get("precision_mode") != "float64_unrounded":
                                malformed_err = "legacy rounded agency export lacks float64_unrounded precision"
                            else:
                                data = raw
                        else:
                            data = raw
        else:
            try:
                with _unrounded_we(we):
                    data = we.compute_agency_metrics(agency_path)
                computed_from_native = True
            except (OSError, ValueError, KeyError, TypeError) as exc:
                malformed_err = _sanitize_str(f"agency TSV error: {exc}")
    elif agency_path is not None and agency_path.is_dir():
        cand = _first_existing(agency_path, ["counterfactual_agency.tsv", "agency_combined.tsv", "results.tsv", "agency_summary.json"])
        if cand is not None:
            return eval_dim5_agency(we, cand, gates_cfg, research_root=research_root)

    if malformed_err is not None:
        gates = [
            _gate("D5_cdd_composite", dim_name, "cdd_composite", None, f">= {gates_cfg['d5_min_cdd_composite']}", False, malformed_err),
            _gate("D5_pareto_ratio", dim_name, "pareto_non_dominance_ratio", None, f">= {gates_cfg['d5_min_pareto_non_dominance_ratio']}", False, malformed_err),
            _gate("D5_no_brainer_rate", dim_name, "no_brainer_rate", None, f"<= {gates_cfg['d5_max_no_brainer_rate']}", False, malformed_err),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    if data is None:
        gates = [
            _gate("D5_cdd_composite", dim_name, "cdd_composite", None, f">= {gates_cfg['d5_min_cdd_composite']}", None),
            _gate("D5_pareto_ratio", dim_name, "pareto_non_dominance_ratio", None, f">= {gates_cfg['d5_min_pareto_non_dominance_ratio']}", None),
            _gate("D5_no_brainer_rate", dim_name, "no_brainer_rate", None, f"<= {gates_cfg['d5_max_no_brainer_rate']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    c_st, cdd, c_err = _parse_metric_num(data, ("cdd_composite",), lo=0.0, hi=1.0)
    p_st, pareto, p_err = _parse_metric_num(data, ("pareto_non_dominance_ratio",), lo=0.0, hi=1.0)
    n_st, nb, n_err = _parse_metric_num(data, ("no_brainer_rate",), lo=0.0, hi=1.0)
    decs = data.get("decisions")
    if isinstance(decs, list) and len(decs) > 0 and all(isinstance(d, dict) for d in decs):
        if p_st == "OK" and all(_strict_int(d.get("pareto_non_dominated_count")) is not None and (_strict_int(d.get("n_options")) or 0) > 0 for d in decs):
            exact_p = sum(int(d["pareto_non_dominated_count"]) / int(d["n_options"]) for d in decs) / len(decs)
            if abs(float(pareto) - exact_p) <= 1e-3:
                pareto = exact_p
            else:
                p_st, p_err = "INVALID", "pareto_non_dominance_ratio disagrees with per-decision counts"
        if n_st == "OK" and all(isinstance(d.get("has_no_brainer"), bool) for d in decs):
            exact_nb = sum(1 for d in decs if d["has_no_brainer"]) / len(decs)
            if abs(float(nb) - exact_nb) <= 1e-3:
                nb = exact_nb
            else:
                n_st, n_err = "INVALID", "no_brainer_rate disagrees with per-decision flags"

    disp_data = _round_display_floats(data, 4) if (computed_from_native or data.get("precision_mode") == "float64_unrounded") else data
    gates = [
        _num_gate("D5_cdd_composite", dim_name, "cdd_composite", c_st, cdd, c_err, f">= {gates_cfg['d5_min_cdd_composite']}", lambda x: x >= float(gates_cfg["d5_min_cdd_composite"])),
        _num_gate("D5_pareto_ratio", dim_name, "pareto_non_dominance_ratio", p_st, pareto, p_err, f">= {gates_cfg['d5_min_pareto_non_dominance_ratio']}", lambda x: x >= float(gates_cfg["d5_min_pareto_non_dominance_ratio"])),
        _num_gate("D5_no_brainer_rate", dim_name, "no_brainer_rate", n_st, nb, n_err, f"<= {gates_cfg['d5_max_no_brainer_rate']}", lambda x: x <= float(gates_cfg["d5_max_no_brainer_rate"])),
    ]
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_data, "gates": gates}
