"""Dimension 7 evaluator: Replayability & Narrative Divergence."""
from __future__ import annotations

from collections import Counter, defaultdict
import copy
import os
from pathlib import Path
import re
import statistics
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .common import (
    _discover_observation_dirs,
    _first_existing,
    _folder_campaign_identity_eval,
    _gate,
    _num_gate,
    _parse_declared_seeds_eval,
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


def eval_dim7_replayability(
    we,
    rep_source: Optional[Path],
    gates_cfg: Dict[str, Any],
    seat: Optional[int],
    output_dir: Optional[Path] = None,
    research_root: Optional[Path] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 7: Replayability & Narrative Divergence"
    data: Optional[Dict[str, Any]] = None
    computed_from_native = False
    malformed_err: Optional[str] = None
    cohort_meta: Dict[str, Any] = {}

    def _accept_rep_dict(raw_d: Dict[str, Any], rep_json_file: Optional[Path] = None) -> None:
        nonlocal data, computed_from_native, malformed_err, cohort_meta
        unwrapped_rep = False
        has_outer_rep_seat = "seat" in raw_d and raw_d["seat"] is not None
        outer_rep_seat_raw = raw_d.get("seat")
        has_outer_rep_seeds = "seeds" in raw_d and raw_d["seeds"] is not None
        outer_rep_seeds_raw = raw_d.get("seeds")
        if "replayability" in raw_d and "global_captured_city_jaccard_distance" not in raw_d:
            if not isinstance(raw_d["replayability"], dict):
                malformed_err = "malformed replayability envelope"
                return
            raw_d = raw_d["replayability"]
            unwrapped_rep = True
        if raw_d.get("cohort_valid") is False or raw_d.get("cohort_error"):
            err_s = _sanitize_str(str(raw_d.get("cohort_error") or "invalid replayability cohort"))
            cohort_meta = {
                "cohort_valid": False,
                "cohort_error": err_s,
                "n_seeds": _strict_int(raw_d.get("n_seeds")),
                "n_runs": _strict_int(raw_d.get("n_runs")),
                "n_seats": _strict_int(raw_d.get("n_seats")),
                "seat": _strict_int(raw_d.get("seat")) if raw_d.get("seat") is not None else None,
            }
            if isinstance(raw_d.get("missing_experiment_dirs"), list):
                cohort_meta["missing_experiment_dirs"] = [str(x) for x in raw_d["missing_experiment_dirs"]]
            if isinstance(raw_d.get("conflicting_experiment_dirs"), list):
                cohort_meta["conflicting_experiment_dirs"] = [str(x) for x in raw_d["conflicting_experiment_dirs"]]
            if isinstance(raw_d.get("distinct_seeds"), list):
                cohort_meta["distinct_seeds"] = [str(x) for x in raw_d["distinct_seeds"]]
            if isinstance(raw_d.get("observed_seats"), list):
                cohort_meta["observed_seats"] = [_strict_int(x) for x in raw_d["observed_seats"] if _strict_int(x) is not None]
            malformed_err = err_s
            return
        if seat is not None and seat < 0:
            malformed_err = "invalid CLI --seat override"
            return
        eff_rep_seat: Optional[int] = seat
        if "seat" in raw_d and raw_d["seat"] is not None:
            s_rep_v = _strict_int(raw_d["seat"])
            if s_rep_v is None or s_rep_v < 0:
                malformed_err = "invalid seat in replayability"
                return
            if has_outer_rep_seat and _strict_int(outer_rep_seat_raw) != s_rep_v:
                malformed_err = "outer seat conflicts with inner replayability seat"
                return
            if seat is not None and s_rep_v != seat:
                malformed_err = f"CLI --seat {seat} conflicts with serialized replayability seat {s_rep_v}"
                return
            eff_rep_seat = s_rep_v
        elif has_outer_rep_seat:
            s_rep_v = _strict_int(outer_rep_seat_raw)
            if s_rep_v is None or s_rep_v < 0:
                malformed_err = "invalid outer seat in replayability"
                return
            if seat is not None and s_rep_v != seat:
                malformed_err = f"CLI --seat {seat} conflicts with outer replayability seat {s_rep_v}"
                return
            eff_rep_seat = s_rep_v
        if "observed_seats" in raw_d and raw_d["observed_seats"] is not None:
            if not isinstance(raw_d["observed_seats"], list) or any(_strict_int(x) is None or int(x) < 0 for x in raw_d["observed_seats"]):
                malformed_err = "malformed observed_seats in replayability"
                return
            obs_s_hdr = sorted({int(x) for x in raw_d["observed_seats"]})
            if len(obs_s_hdr) > 1 or (eff_rep_seat is not None and obs_s_hdr and obs_s_hdr != [eff_rep_seat]):
                malformed_err = "observed_seats conflicts with focal replayability seat"
                return
        decl_rep_seeds: Optional[List[str]] = None
        if "seeds" in raw_d and raw_d["seeds"] is not None:
            decl_rep_seeds, malformed_err = _parse_declared_seeds_eval(raw_d["seeds"])
            if malformed_err is not None:
                return
        elif "declared_seeds" in raw_d and raw_d["declared_seeds"] is not None:
            decl_rep_seeds, malformed_err = _parse_declared_seeds_eval(raw_d["declared_seeds"])
            if malformed_err is not None:
                return
        elif ("seeds" in raw_d and raw_d["seeds"] is None) or ("declared_seeds" in raw_d and raw_d["declared_seeds"] is None):
            malformed_err = "null seeds list in replayability"
            return
        elif has_outer_rep_seeds:
            decl_rep_seeds, malformed_err = _parse_declared_seeds_eval(outer_rep_seeds_raw)
            if malformed_err is not None:
                return
        if "n_seeds" in raw_d:
            ns_hdr = _strict_int(raw_d.get("n_seeds"))
            if ns_hdr is None or ns_hdr < 2:
                malformed_err = "replayability requires n_seeds >= 2"
                return
            if decl_rep_seeds is not None and ns_hdr != len(decl_rep_seeds):
                malformed_err = "replayability n_seeds disagrees with declared seeds list"
                return
        is_producer_rep = (
            unwrapped_rep
            or ("case_dirs" in raw_d)
            or ("precision_mode" in raw_d)
            or ("focal_opening_sector_jsd" in raw_d)
        )
        if is_producer_rep:
            if "case_dirs" in raw_d:
                c_dirs_chk = raw_d.get("case_dirs")
                if not isinstance(c_dirs_chk, list) or len(c_dirs_chk) < 2 or not all(isinstance(p, str) and p.strip() for p in c_dirs_chk):
                    malformed_err = "producer replayability export lacks valid case_dirs list"
                    return
                if "n_seeds" in raw_d and _strict_int(raw_d.get("n_seeds")) != len(c_dirs_chk):
                    malformed_err = "replayability n_seeds disagrees with case_dirs length"
                    return
                if decl_rep_seeds is not None and len(decl_rep_seeds) != len(c_dirs_chk):
                    malformed_err = "replayability case_dirs length disagrees with declared seeds list"
                    return
                norm_c_dirs = [os.path.normcase(os.path.abspath(p)) for p in c_dirs_chk]
                if len(norm_c_dirs) != len(set(norm_c_dirs)):
                    malformed_err = "duplicate case_dirs in replayability cohort"
                    return
            elif unwrapped_rep:
                malformed_err = "producer replayability envelope lacks case_dirs list"
                return
        if "entropy_retention_curve" in raw_d and raw_d["entropy_retention_curve"] is not None:
            ec_raw = raw_d["entropy_retention_curve"]
            if not isinstance(ec_raw, dict):
                malformed_err = "malformed entropy_retention_curve"
                return
            if ec_raw:
                cp_rounds: List[Tuple[int, str, Dict[str, Any]]] = []
                for ek, ev_obj in ec_raw.items():
                    if not isinstance(ek, str) or not re.fullmatch(r"R[1-9]\d*", ek) or not isinstance(ev_obj, dict):
                        malformed_err = "malformed checkpoint entry in entropy_retention_curve"
                        return
                    cp_rounds.append((int(ek[1:]), ek, ev_obj))
                cp_rounds.sort(key=lambda item: item[0])
                n_seeds_hdr = _strict_int(raw_d.get("n_seeds")) if "n_seeds" in raw_d else None
                prev_reach: Optional[int] = None
                for _, _, ev_obj in cp_rounds:
                    if "seeds_reaching_round" in ev_obj and ev_obj["seeds_reaching_round"] is not None:
                        srr = _strict_int(ev_obj.get("seeds_reaching_round"))
                        if srr is None or srr < 2 or (n_seeds_hdr is not None and srr > n_seeds_hdr) or (prev_reach is not None and srr > prev_reach):
                            malformed_err = "inconsistent seeds_reaching_round in entropy_retention_curve"
                            return
                        prev_reach = srr
                h_first_raw = cp_rounds[0][2].get("mean_doctrine_entropy_bits")
                h_last_raw = cp_rounds[-1][2].get("mean_doctrine_entropy_bits")
                h_first = _strict_float(h_first_raw) if h_first_raw is not None else None
                h_last = _strict_float(h_last_raw) if h_last_raw is not None else None
                if (h_first_raw is not None and h_first is None) or (h_last_raw is not None and h_last is None):
                    malformed_err = "non-numeric mean_doctrine_entropy_bits in entropy_retention_curve"
                    return
                is_unr_rep = raw_d.get("precision_mode") == "float64_unrounded"
                if h_first is not None and h_last is not None and h_first > 1e-9:
                    exp_ret = h_last / h_first
                    sub_ret = _strict_float(raw_d.get("doctrine_entropy_retention_ratio"))
                    tol_ret = 1e-9 if is_unr_rep else max(5e-4, 2e-4 * (1.0 + abs(exp_ret)) / max(h_first, 1e-3))
                    cmp_ret = exp_ret if is_unr_rep else round(exp_ret, 4)
                    if sub_ret is None or abs(sub_ret - cmp_ret) > tol_ret:
                        malformed_err = "doctrine_entropy_retention_ratio disagrees with entropy_retention_curve"
                        return
                elif raw_d.get("doctrine_entropy_retention_ratio") is not None:
                    malformed_err = "non-null doctrine_entropy_retention_ratio with undefined checkpoint curve"
                    return
        if is_producer_rep:
            c_dirs = raw_d.get("case_dirs")
            is_unr_rep = raw_d.get("precision_mode") == "float64_unrounded"
            if isinstance(c_dirs, list) and len(c_dirs) >= 2:
                c_paths = [_resolve_json_member_path(p, rep_json_file, research_root) for p in c_dirs]
                any_dir_on_disk = any(p.is_dir() for p in c_paths)
                all_dirs_on_disk = all(p.is_dir() for p in c_paths)
                if any_dir_on_disk:
                    on_disk_pairs = [(fp, _folder_campaign_identity_eval(we, fp)) for fp in c_paths if fp.is_dir()]
                    on_disk_fids = [fid for _, fid in on_disk_pairs]
                    eff_hint_seeds_ev: List[Optional[str]] = [
                        fid.get("cohort_seed", fid.get("hint_seed"))
                        for fid in on_disk_fids
                    ]
                    conflict_idx_ev: set[int] = {
                        idx for idx, fid in enumerate(on_disk_fids) if fid.get("sidecar_conflict")
                    }
                    first_save_ev: Dict[str, int] = {}
                    first_r1doc_ev: Dict[str, int] = {}
                    for idx, fid in enumerate(on_disk_fids):
                        sv_sha = fid.get("initial_save_sha256")
                        if isinstance(sv_sha, str) and sv_sha:
                            if sv_sha in first_save_ev:
                                p_idx = first_save_ev[sv_sha]
                                if eff_hint_seeds_ev[idx] != eff_hint_seeds_ev[p_idx]:
                                    conflict_idx_ev.add(idx)
                                if eff_hint_seeds_ev[idx] is not None:
                                    eff_hint_seeds_ev[idx] = eff_hint_seeds_ev[p_idx]
                            else:
                                first_save_ev[sv_sha] = idx
                        r1_sig = fid.get("r1doc_sig")
                        if isinstance(r1_sig, str) and r1_sig:
                            if r1_sig in first_r1doc_ev:
                                p_idx = first_r1doc_ev[r1_sig]
                                if eff_hint_seeds_ev[idx] != eff_hint_seeds_ev[p_idx]:
                                    conflict_idx_ev.add(idx)
                                if eff_hint_seeds_ev[idx] is not None:
                                    eff_hint_seeds_ev[idx] = eff_hint_seeds_ev[p_idx]
                            else:
                                first_r1doc_ev[r1_sig] = idx
                    obs_seeds = [s for s in eff_hint_seeds_ev if s is not None]
                    distinct_seeds = sorted(set(obs_seeds))
                    obs_seats = [int(fid["hint_seat"]) for fid in on_disk_fids if fid.get("hint_seat") is not None]
                    distinct_seats = sorted(set(obs_seats))
                    missing_exp_eval = [
                        str(p)
                        for p, fid in on_disk_pairs
                        if fid.get("exp_seed") is None or fid.get("exp_seat") is None
                    ]
                    conflicting_exp_eval = [str(on_disk_pairs[idx][0]) for idx in sorted(conflict_idx_ev)]
                    rep_id_reasons: List[str] = []
                    if len({f["scenario"] for f in on_disk_fids if f.get("scenario")}) > 1:
                        rep_id_reasons.append("replayability cohort mixes scenarios")
                    if conflicting_exp_eval:
                        rep_id_reasons.append("conflicting campaign sidecar metadata across replayability case_dirs")
                    if missing_exp_eval:
                        rep_id_reasons.append("incomplete campaign seed metadata across replayability case_dirs")
                    if len(distinct_seeds) < len(obs_seeds) or (all_dirs_on_disk and len(distinct_seeds) < len(c_paths)):
                        rep_id_reasons.append(f"replayability cohort has {len(distinct_seeds)} distinct seed(s) across {len(c_paths)} runs")
                    if len(distinct_seats) > 1:
                        rep_id_reasons.append(f"cross-seat replayability cohort mixes seats {distinct_seats}")
                    elif eff_rep_seat is not None and distinct_seats and eff_rep_seat != distinct_seats[0]:
                        rep_id_reasons.append(f"replayability seat {eff_rep_seat} disagrees with folder experiment.tsv seat {distinct_seats[0]}")
                    if decl_rep_seeds is not None:
                        if not set(obs_seeds).issubset(set(decl_rep_seeds)) or (all_dirs_on_disk and set(distinct_seeds) != set(decl_rep_seeds)):
                            rep_id_reasons.append("replayability source folder seeds disagree with declared seeds list")
                    if rep_id_reasons:
                        err_id = "; ".join(rep_id_reasons)
                        cohort_meta = {
                            "cohort_valid": False,
                            "cohort_error": err_id,
                            "missing_experiment_dirs": missing_exp_eval,
                            "distinct_seeds": distinct_seeds,
                            "observed_seats": distinct_seats,
                            "n_seeds": len(distinct_seeds),
                            "n_runs": len(c_paths),
                            "n_seats": len(distinct_seats),
                            "seat": (
                                eff_rep_seat
                                if (eff_rep_seat is not None and distinct_seats == [eff_rep_seat])
                                else (distinct_seats[0] if len(distinct_seats) == 1 else None)
                            ),
                        }
                        if conflicting_exp_eval:
                            cohort_meta["conflicting_experiment_dirs"] = conflicting_exp_eval
                        malformed_err = err_id
                        return
                    resolved_rep_seat = eff_rep_seat if eff_rep_seat is not None else (distinct_seats[0] if distinct_seats else 0)
                    all_have_rounds = all((p / "rounds.tsv").is_file() for p in c_paths)
                    all_have_cities = all((p / "cities.tsv").is_file() for p in c_paths)
                    all_have_tm = all((p / "theater-metrics.tsv").is_file() for p in c_paths)
                    all_have_dip = all((p / "diplomacy-events.tsv").is_file() for p in c_paths)
                    any_have_dip = any((p / "diplomacy-events.tsv").is_file() for p in c_paths)
                    if (
                        all_dirs_on_disk
                        and all_have_rounds
                        and all_have_cities
                        and all_have_tm
                        and (all_have_dip or (not any_have_dip and raw_d.get("diplomatic_graph_jaccard_distance") is None))
                    ):
                        try:
                            with _unrounded_we(we):
                                rebuilt_rep = we.compute_replayability_metrics(
                                    c_paths, seat=resolved_rep_seat, expected_seeds=decl_rep_seeds
                                )
                            if rebuilt_rep.get("cohort_valid") is False:
                                err_rb = _sanitize_str(str(rebuilt_rep.get("cohort_error") or "invalid replayability cohort"))
                                cohort_meta = {
                                    "cohort_valid": False,
                                    "cohort_error": err_rb,
                                    "missing_experiment_dirs": list(rebuilt_rep.get("missing_experiment_dirs") or []),
                                    "distinct_seeds": list(rebuilt_rep.get("distinct_seeds") or []),
                                    "observed_seats": list(rebuilt_rep.get("observed_seats") or []),
                                    "n_seeds": _strict_int(rebuilt_rep.get("n_seeds")),
                                    "n_runs": _strict_int(rebuilt_rep.get("n_runs")),
                                    "n_seats": _strict_int(rebuilt_rep.get("n_seats")),
                                    "seat": rebuilt_rep.get("seat"),
                                }
                                if rebuilt_rep.get("conflicting_experiment_dirs"):
                                    cohort_meta["conflicting_experiment_dirs"] = list(rebuilt_rep["conflicting_experiment_dirs"])
                                malformed_err = err_rb
                                return
                            tol_src_rep = 1e-9 if is_unr_rep else 2e-4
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
                                if rk not in raw_d and rk not in (
                                    "focal_captured_city_jaccard_distance",
                                    "global_captured_city_jaccard_distance",
                                    "global_city_milestone_levenshtein",
                                    "doctrine_entropy_retention_ratio",
                                ):
                                    continue
                                reb_v = rebuilt_rep.get(rk)
                                sub_raw = raw_d.get(rk)
                                if reb_v is None:
                                    if sub_raw is not None:
                                        malformed_err = f"replayability {rk} disagrees with case_dirs"
                                        return
                                else:
                                    rv_sub = _strict_float(sub_raw)
                                    cmp_rv = float(reb_v) if is_unr_rep else round(float(reb_v), 4)
                                    if rv_sub is None or abs(rv_sub - cmp_rv) > tol_src_rep:
                                        malformed_err = f"replayability {rk} disagrees with case_dirs"
                                        return
                            if "entropy_retention_curve" in raw_d and raw_d["entropy_retention_curve"] is not None:
                                ec_sub = raw_d["entropy_retention_curve"]
                                ec_reb = rebuilt_rep.get("entropy_retention_curve") or {}
                                if not isinstance(ec_sub, dict) or set(ec_sub.keys()) != set(ec_reb.keys()):
                                    malformed_err = "replayability entropy_retention_curve checkpoints disagree with case_dirs"
                                    return
                                tol_cp_bits = 1e-9 if is_unr_rep else 1e-3
                                for ep_k, ep_reb in ec_reb.items():
                                    ep_sub = ec_sub[ep_k]
                                    if not isinstance(ep_sub, dict):
                                        malformed_err = "malformed checkpoint in replayability entropy_retention_curve"
                                        return
                                    for ik in (
                                        "seeds_reaching_round",
                                        "diverse_doctrine_nations",
                                        "diverse_focus_sector_nations",
                                        "diverse_target_nations",
                                    ):
                                        if ik in ep_sub and _strict_int(ep_sub.get(ik)) != int(ep_reb[ik]):
                                            malformed_err = f"replayability entropy_retention_curve[{ep_k}].{ik} disagrees with case_dirs"
                                            return
                                    for fk in (
                                        "mean_doctrine_entropy_bits",
                                        "mean_focus_sector_entropy_bits",
                                        "mean_target_entropy_bits",
                                    ):
                                        if fk in ep_sub:
                                            reb_fv = ep_reb.get(fk)
                                            sub_fv_raw = ep_sub.get(fk)
                                            if reb_fv is None:
                                                if sub_fv_raw is not None:
                                                    malformed_err = f"replayability entropy_retention_curve[{ep_k}].{fk} disagrees with case_dirs"
                                                    return
                                            else:
                                                sub_fv = _strict_float(sub_fv_raw)
                                                cmp_fv = float(reb_fv) if is_unr_rep else round(float(reb_fv), 3)
                                                if sub_fv is None or abs(sub_fv - cmp_fv) > tol_cp_bits:
                                                    malformed_err = f"replayability entropy_retention_curve[{ep_k}].{fk} disagrees with case_dirs"
                                                    return
                            data = rebuilt_rep
                            computed_from_native = True
                        except (OSError, ValueError, KeyError, TypeError) as exc:
                            malformed_err = _sanitize_str(f"replayability compute error: {exc}")
                    else:
                        if not is_unr_rep:
                            malformed_err = "legacy rounded replayability export lacks float64_unrounded precision"
                            return
                        try:
                            def _mean_pw_rep(items: Sequence[Any], dist_fn) -> float:
                                vals_pw = [
                                    dist_fn(items[i], items[j])
                                    for i in range(len(items))
                                    for j in range(i + 1, len(items))
                                ]
                                return (sum(vals_pw) / len(vals_pw)) if vals_pw else 0.0

                            verified_d = copy.deepcopy(raw_d)
                            verified_d["case_dirs"] = [str(cp) for cp in c_paths]
                            with _unrounded_we(we):
                                # 1. cities.tsv family
                                if all_dirs_on_disk and all_have_cities:
                                    focal_sets: List[set[int]] = []
                                    global_sets: List[set[int]] = []
                                    conq_sets: List[set[Tuple[int, int]]] = []
                                    f_miles: List[List[str]] = []
                                    g_miles: List[List[str]] = []
                                    for fp in c_paths:
                                        c_rows = list(we.records(fp / "cities.tsv"))
                                        c_rows.sort(key=lambda r: (we._safe_int(r.get("round"), 0), we._safe_int(r.get("step"), 0)))
                                        fc: set[int] = set()
                                        gc_s: set[int] = set()
                                        gq_s: set[Tuple[int, int]] = set()
                                        fs: List[str] = []
                                        gs: List[str] = []
                                        for r in c_rows:
                                            tile = int(r["tile"])
                                            prev_s = int(r["previous_seat"])
                                            new_s = int(r["new_seat"])
                                            gc_s.add(tile)
                                            gq_s.add((tile, new_s))
                                            gt = f"{tile}:{new_s}"
                                            if not gs or gs[-1] != gt:
                                                gs.append(gt)
                                            if new_s == resolved_rep_seat:
                                                fc.add(tile)
                                            if new_s == resolved_rep_seat or prev_s == resolved_rep_seat:
                                                ft = f"{tile}:{new_s}"
                                                if not fs or fs[-1] != ft:
                                                    fs.append(ft)
                                        focal_sets.append(fc)
                                        global_sets.append(gc_s)
                                        conq_sets.append(gq_s)
                                        f_miles.append(fs)
                                        g_miles.append(gs)
                                    city_reb = {
                                        "focal_captured_city_jaccard_distance": _mean_pw_rep(focal_sets, we.jaccard_distance),
                                        "global_captured_city_jaccard_distance": _mean_pw_rep(global_sets, we.jaccard_distance),
                                        "global_city_conqueror_jaccard_distance": _mean_pw_rep(conq_sets, we.jaccard_distance),
                                        "focal_city_milestone_levenshtein": _mean_pw_rep(f_miles, we.normalized_levenshtein_distance),
                                        "global_city_milestone_levenshtein": _mean_pw_rep(g_miles, we.normalized_levenshtein_distance),
                                    }
                                    for ck_m, cv_reb in city_reb.items():
                                        if ck_m in raw_d or ck_m in (
                                            "focal_captured_city_jaccard_distance",
                                            "global_captured_city_jaccard_distance",
                                            "global_city_milestone_levenshtein",
                                        ):
                                            cv_sub = _strict_float(raw_d.get(ck_m))
                                            if cv_sub is None or abs(cv_sub - cv_reb) > 1e-9:
                                                malformed_err = f"replayability {ck_m} disagrees with case_dirs cities.tsv"
                                                return
                                        verified_d[ck_m] = cv_reb
                                else:
                                    for ck_m in (
                                        "focal_captured_city_jaccard_distance",
                                        "global_captured_city_jaccard_distance",
                                        "global_city_conqueror_jaccard_distance",
                                        "focal_city_milestone_levenshtein",
                                        "global_city_milestone_levenshtein",
                                    ):
                                        verified_d[ck_m] = None

                                # 2. diplomacy-events.tsv family
                                if all_dirs_on_disk and all_have_dip:
                                    dip_sets: List[set[Tuple[int, int, str, str]]] = []
                                    for fp in c_paths:
                                        edges: set[Tuple[int, int, str, str]] = set()
                                        for r in we.records(fp / "diplomacy-events.tsv"):
                                            a = we._safe_int(r.get("actor_a", r.get("country_a", -1)), -1)
                                            b = we._safe_int(r.get("actor_b", r.get("country_b", -1)), -1)
                                            new_st = str(r.get("new_status", "")).strip().lower()
                                            reason = str(r.get("reason", "")).strip().lower()
                                            edges.add((a, b, new_st, reason))
                                        dip_sets.append(edges)
                                    dip_reb = _mean_pw_rep(dip_sets, we.jaccard_distance)
                                    if "diplomatic_graph_jaccard_distance" in raw_d:
                                        dv_sub = _strict_float(raw_d.get("diplomatic_graph_jaccard_distance"))
                                        if dv_sub is None or abs(dv_sub - dip_reb) > 1e-9:
                                            malformed_err = "replayability diplomatic_graph_jaccard_distance disagrees with case_dirs"
                                            return
                                    verified_d["diplomatic_graph_jaccard_distance"] = dip_reb
                                else:
                                    verified_d["diplomatic_graph_jaccard_distance"] = None

                                # 3. rounds.tsv family
                                exp_checkpoints: List[int] = []
                                rounds_curve_reb: Dict[str, Dict[str, Any]] = {}
                                if all_dirs_on_disk and all_have_rounds:
                                    oa_glob_l: List[Counter[Tuple[int, str]]] = []
                                    os_foc_l: List[Counter[str]] = []
                                    ot_foc_l: List[Counter[str]] = []
                                    sec_rs: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
                                    tgt_rs: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
                                    run_max_r: List[int] = []
                                    for fp in c_paths:
                                        oa_g: Counter[Tuple[int, str]] = Counter()
                                        os_f: Counter[str] = Counter()
                                        ot_f: Counter[str] = Counter()
                                        mr = 1
                                        for r in we.records(fp / "rounds.tsv"):
                                            rnd = int(r["round"])
                                            cs = int(r["seat"])
                                            if rnd > mr:
                                                mr = rnd
                                            sec = str(r.get("sector", "-1")).strip()
                                            tgt = str(r.get("target", "-1")).strip()
                                            if 1 <= rnd <= 5:
                                                if sec != "-1":
                                                    oa_g[(cs, sec)] += 1
                                                if cs == resolved_rep_seat:
                                                    if sec != "-1":
                                                        os_f[sec] += 1
                                                    if tgt != "-1":
                                                        ot_f[tgt] += 1
                                            if rnd in (1, 2, 6, 12, 24, 36):
                                                sec_rs[rnd][cs][sec] += 1
                                                tgt_rs[rnd][cs][tgt] += 1
                                        run_max_r.append(mr)
                                        oa_glob_l.append(oa_g)
                                        os_foc_l.append(os_f)
                                        ot_foc_l.append(ot_f)
                                    open_reb = {
                                        "opening_axis_jsd": _mean_pw_rep(oa_glob_l, we.jensen_shannon_divergence),
                                        "focal_opening_sector_jsd": _mean_pw_rep(os_foc_l, we.jensen_shannon_divergence),
                                        "focal_opening_target_jsd": _mean_pw_rep(ot_foc_l, we.jensen_shannon_divergence),
                                    }
                                    for ok_m, ov_reb in open_reb.items():
                                        if ok_m in raw_d:
                                            ov_sub = _strict_float(raw_d.get(ok_m))
                                            if ov_sub is None or abs(ov_sub - ov_reb) > 1e-9:
                                                malformed_err = f"replayability {ok_m} disagrees with case_dirs rounds.tsv"
                                                return
                                        verified_d[ok_m] = ov_reb
                                    exp_checkpoints = [
                                        ep for ep in (1, 2, 6, 12, 24, 36)
                                        if sum(1 for mr in run_max_r if mr >= ep) >= 2
                                    ]
                                    for ep in exp_checkpoints:
                                        sec_h = [we.shannon_entropy_bits(c) for c in sec_rs[ep].values() if sum(c.values()) > 0]
                                        tgt_h = [we.shannon_entropy_bits(c) for c in tgt_rs[ep].values() if sum(c.values()) > 0]
                                        rounds_curve_reb[f"R{ep}"] = {
                                            "seeds_reaching_round": sum(1 for mr in run_max_r if mr >= ep),
                                            "mean_focus_sector_entropy_bits": statistics.mean(sec_h) if sec_h else 0.0,
                                            "diverse_focus_sector_nations": sum(1 for h in sec_h if h > 0.0),
                                            "mean_target_entropy_bits": statistics.mean(tgt_h) if tgt_h else 0.0,
                                            "diverse_target_nations": sum(1 for h in tgt_h if h > 0.0),
                                        }
                                    if "entropy_retention_curve" in raw_d and raw_d["entropy_retention_curve"] is not None:
                                        ec_sub = raw_d["entropy_retention_curve"]
                                        if not isinstance(ec_sub, dict) or set(ec_sub.keys()) != set(rounds_curve_reb.keys()):
                                            malformed_err = "replayability entropy_retention_curve checkpoints disagree with case_dirs rounds.tsv"
                                            return
                                        for ep_k, r_reb in rounds_curve_reb.items():
                                            ep_sub = ec_sub[ep_k]
                                            if not isinstance(ep_sub, dict):
                                                malformed_err = "malformed checkpoint in replayability entropy_retention_curve"
                                                return
                                            for ik in ("seeds_reaching_round", "diverse_focus_sector_nations", "diverse_target_nations"):
                                                if ik in ep_sub and _strict_int(ep_sub.get(ik)) != int(r_reb[ik]):
                                                    malformed_err = f"replayability entropy_retention_curve[{ep_k}].{ik} disagrees with case_dirs rounds.tsv"
                                                    return
                                            for fk in ("mean_focus_sector_entropy_bits", "mean_target_entropy_bits"):
                                                if fk in ep_sub:
                                                    sfv = _strict_float(ep_sub.get(fk))
                                                    if sfv is None or abs(sfv - float(r_reb[fk])) > 1e-9:
                                                        malformed_err = f"replayability entropy_retention_curve[{ep_k}].{fk} disagrees with case_dirs rounds.tsv"
                                                        return
                                else:
                                    for ok_m in ("opening_axis_jsd", "focal_opening_sector_jsd", "focal_opening_target_jsd"):
                                        verified_d[ok_m] = None

                                # 4. theater-metrics.tsv family (Doctrine curve & retention gate)
                                if all_dirs_on_disk and all_have_tm:
                                    doc_rs: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
                                    tm_max_r: List[int] = []
                                    for fp in c_paths:
                                        mr_tm = 0
                                        for r in we.records(fp / "theater-metrics.tsv"):
                                            rnd = int(r["round"])
                                            if rnd > mr_tm:
                                                mr_tm = rnd
                                            if rnd in (1, 2, 6, 12, 24, 36):
                                                doc_rs[rnd][int(r["seat"])][r["doctrine"]] += 1
                                        tm_max_r.append(mr_tm)
                                    doc_cps = (
                                        exp_checkpoints
                                        if (all_dirs_on_disk and all_have_rounds)
                                        else [ep for ep in (1, 2, 6, 12, 24, 36) if sum(1 for mr in tm_max_r if mr >= ep) >= 2]
                                    )
                                    doc_curve_reb: Dict[str, Dict[str, Any]] = {}
                                    for ep in doc_cps:
                                        doc_h = [we.shannon_entropy_bits(c) for c in doc_rs[ep].values() if sum(c.values()) > 0]
                                        doc_curve_reb[f"R{ep}"] = {
                                            "seeds_reaching_round": (
                                                rounds_curve_reb[f"R{ep}"]["seeds_reaching_round"]
                                                if f"R{ep}" in rounds_curve_reb
                                                else sum(1 for mr in tm_max_r if mr >= ep)
                                            ),
                                            "mean_doctrine_entropy_bits": statistics.mean(doc_h) if doc_h else None,
                                            "diverse_doctrine_nations": sum(1 for h in doc_h if h > 0.0) if doc_h else 0,
                                        }
                                    exp_ret_tm: Optional[float] = None
                                    if doc_cps:
                                        hf_tm = doc_curve_reb[f"R{doc_cps[0]}"]["mean_doctrine_entropy_bits"]
                                        hl_tm = doc_curve_reb[f"R{doc_cps[-1]}"]["mean_doctrine_entropy_bits"]
                                        if hf_tm is not None and hl_tm is not None and hf_tm > 1e-9:
                                            exp_ret_tm = hl_tm / hf_tm
                                    sub_ret_tm = raw_d.get("doctrine_entropy_retention_ratio")
                                    if exp_ret_tm is None:
                                        if sub_ret_tm is not None:
                                            malformed_err = "replayability doctrine_entropy_retention_ratio disagrees with case_dirs theater-metrics.tsv"
                                            return
                                    else:
                                        sr_f = _strict_float(sub_ret_tm)
                                        if sr_f is None or abs(sr_f - exp_ret_tm) > 1e-9:
                                            malformed_err = "replayability doctrine_entropy_retention_ratio disagrees with case_dirs theater-metrics.tsv"
                                            return
                                    if "entropy_retention_curve" in raw_d and raw_d["entropy_retention_curve"] is not None:
                                        ec_sub = raw_d["entropy_retention_curve"]
                                        if not isinstance(ec_sub, dict) or set(ec_sub.keys()) != set(doc_curve_reb.keys()):
                                            malformed_err = "replayability entropy_retention_curve checkpoints disagree with case_dirs theater-metrics.tsv"
                                            return
                                        for ep_k, d_reb in doc_curve_reb.items():
                                            ep_sub = ec_sub[ep_k]
                                            if not isinstance(ep_sub, dict):
                                                malformed_err = "malformed checkpoint in replayability entropy_retention_curve"
                                                return
                                            if "diverse_doctrine_nations" in ep_sub and _strict_int(ep_sub.get("diverse_doctrine_nations")) != int(d_reb["diverse_doctrine_nations"]):
                                                malformed_err = f"replayability entropy_retention_curve[{ep_k}].diverse_doctrine_nations disagrees with case_dirs theater-metrics.tsv"
                                                return
                                            if "mean_doctrine_entropy_bits" in ep_sub:
                                                reb_db = d_reb["mean_doctrine_entropy_bits"]
                                                sub_db_raw = ep_sub.get("mean_doctrine_entropy_bits")
                                                if reb_db is None:
                                                    if sub_db_raw is not None:
                                                        malformed_err = f"replayability entropy_retention_curve[{ep_k}].mean_doctrine_entropy_bits disagrees with case_dirs theater-metrics.tsv"
                                                        return
                                                else:
                                                    sub_db = _strict_float(sub_db_raw)
                                                    if sub_db is None or abs(sub_db - float(reb_db)) > 1e-9:
                                                        malformed_err = f"replayability entropy_retention_curve[{ep_k}].mean_doctrine_entropy_bits disagrees with case_dirs theater-metrics.tsv"
                                                        return
                                    merged_curve: Dict[str, Dict[str, Any]] = {}
                                    for ep in doc_cps:
                                        ep_k = f"R{ep}"
                                        r_part = rounds_curve_reb.get(ep_k)
                                        merged_curve[ep_k] = {
                                            "seeds_reaching_round": doc_curve_reb[ep_k]["seeds_reaching_round"],
                                            "mean_doctrine_entropy_bits": doc_curve_reb[ep_k]["mean_doctrine_entropy_bits"],
                                            "diverse_doctrine_nations": doc_curve_reb[ep_k]["diverse_doctrine_nations"],
                                            "mean_focus_sector_entropy_bits": r_part["mean_focus_sector_entropy_bits"] if r_part else None,
                                            "diverse_focus_sector_nations": r_part["diverse_focus_sector_nations"] if r_part else None,
                                            "mean_target_entropy_bits": r_part["mean_target_entropy_bits"] if r_part else None,
                                            "diverse_target_nations": r_part["diverse_target_nations"] if r_part else None,
                                        }
                                    verified_d["doctrine_entropy_retention_ratio"] = exp_ret_tm
                                    verified_d["entropy_retention_curve"] = merged_curve
                                else:
                                    verified_d["doctrine_entropy_retention_ratio"] = None
                                    if all_dirs_on_disk and all_have_rounds and rounds_curve_reb:
                                        verified_d["entropy_retention_curve"] = {
                                            ep_k: {
                                                "seeds_reaching_round": r_part["seeds_reaching_round"],
                                                "mean_doctrine_entropy_bits": None,
                                                "diverse_doctrine_nations": None,
                                                "mean_focus_sector_entropy_bits": r_part["mean_focus_sector_entropy_bits"],
                                                "diverse_focus_sector_nations": r_part["diverse_focus_sector_nations"],
                                                "mean_target_entropy_bits": r_part["mean_target_entropy_bits"],
                                                "diverse_target_nations": r_part["diverse_target_nations"],
                                            }
                                            for ep_k, r_part in rounds_curve_reb.items()
                                        }
                                    else:
                                        verified_d["entropy_retention_curve"] = {}
                            data = verified_d
                            computed_from_native = True
                        except (OSError, ValueError, KeyError, TypeError) as exc:
                            malformed_err = _sanitize_str(f"replayability partial verify error: {exc}")
                elif not is_unr_rep:
                    malformed_err = "legacy rounded replayability export lacks float64_unrounded precision"
                else:
                    data = dict(raw_d, case_dirs=[str(cp) for cp in c_paths])
            elif not is_unr_rep:
                malformed_err = "legacy rounded replayability export lacks float64_unrounded precision"
            else:
                data = raw_d
        else:
            data = raw_d

    if rep_source is not None and rep_source.is_file():
        found, raw, err = _read_json_checked(rep_source)
        if found:
            if err is not None or not isinstance(raw, dict):
                malformed_err = err or "malformed JSON root"
            else:
                _accept_rep_dict(raw, rep_source)
    elif rep_source is not None and rep_source.is_dir():
        seed_dirs = _discover_observation_dirs(rep_source, exclude_dir=output_dir)
        if len(seed_dirs) >= 2:
            try:
                with _unrounded_we(we):
                    nat_rep = we.compute_replayability_metrics(seed_dirs, seat=seat)
                if nat_rep.get("cohort_valid") is False:
                    err_nat = _sanitize_str(str(nat_rep.get("cohort_error") or "invalid replayability cohort"))
                    cohort_meta = {
                        "cohort_valid": False,
                        "cohort_error": err_nat,
                        "missing_experiment_dirs": list(nat_rep.get("missing_experiment_dirs") or []),
                        "distinct_seeds": list(nat_rep.get("distinct_seeds") or []),
                        "observed_seats": list(nat_rep.get("observed_seats") or []),
                        "n_seeds": _strict_int(nat_rep.get("n_seeds")),
                        "n_runs": _strict_int(nat_rep.get("n_runs")),
                        "n_seats": _strict_int(nat_rep.get("n_seats")),
                        "seat": nat_rep.get("seat"),
                    }
                    if nat_rep.get("conflicting_experiment_dirs"):
                        cohort_meta["conflicting_experiment_dirs"] = list(nat_rep["conflicting_experiment_dirs"])
                    malformed_err = err_nat
                else:
                    data = nat_rep
                    computed_from_native = True
            except (OSError, ValueError, KeyError, TypeError) as exc:
                malformed_err = _sanitize_str(f"replayability compute error: {exc}")
        else:
            precomp = _first_existing(rep_source, ["replayability_summary.json", "replayability.json"], exclude_dir=output_dir)
            if precomp is not None:
                found, raw, err = _read_json_checked(precomp)
                if err is not None or not isinstance(raw, dict):
                    malformed_err = err or "malformed JSON root"
                else:
                    _accept_rep_dict(raw, precomp)

    if malformed_err is not None:
        gates = [
            _gate("D7_focal_city_jaccard", dim_name, "focal_captured_city_jaccard_distance", None, f">= {gates_cfg['d7_min_focal_city_jaccard']}", False, malformed_err),
            _gate("D7_global_city_jaccard", dim_name, "global_captured_city_jaccard_distance", None, f">= {gates_cfg['d7_min_global_city_jaccard']}", False, malformed_err),
            _gate("D7_milestone_levenshtein", dim_name, "global_city_milestone_levenshtein", None, f">= {gates_cfg['d7_min_global_milestone_levenshtein']}", False, malformed_err),
            _gate("D7_doctrine_retention", dim_name, "doctrine_entropy_retention_ratio", None, f">= {gates_cfg['d7_min_doctrine_retention_ratio']}", False, malformed_err),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": cohort_meta, "gates": gates}

    if data is None:
        gates = [
            _gate("D7_focal_city_jaccard", dim_name, "focal_captured_city_jaccard_distance", None, f">= {gates_cfg['d7_min_focal_city_jaccard']}", None),
            _gate("D7_global_city_jaccard", dim_name, "global_captured_city_jaccard_distance", None, f">= {gates_cfg['d7_min_global_city_jaccard']}", None),
            _gate("D7_milestone_levenshtein", dim_name, "global_city_milestone_levenshtein", None, f">= {gates_cfg['d7_min_global_milestone_levenshtein']}", None),
            _gate("D7_doctrine_retention", dim_name, "doctrine_entropy_retention_ratio", None, f">= {gates_cfg['d7_min_doctrine_retention_ratio']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    jf_st, jf, jf_err = _parse_metric_num(data, ("focal_captured_city_jaccard_distance",), lo=0.0, hi=1.0)
    jg_st, jg, jg_err = _parse_metric_num(data, ("global_captured_city_jaccard_distance",), lo=0.0, hi=1.0)
    lv_st, lev, lv_err = _parse_metric_num(data, ("global_city_milestone_levenshtein",), lo=0.0, hi=1.0)
    rt_st, ret, rt_err = _parse_metric_num(data, ("doctrine_entropy_retention_ratio",), lo=0.0)

    disp_data = _round_display_floats(data, 4) if (computed_from_native or data.get("precision_mode") == "float64_unrounded") else data
    gates = [
        _num_gate("D7_focal_city_jaccard", dim_name, "focal_captured_city_jaccard_distance", jf_st, jf, jf_err, f">= {gates_cfg['d7_min_focal_city_jaccard']}", lambda x: x >= float(gates_cfg["d7_min_focal_city_jaccard"])),
        _num_gate("D7_global_city_jaccard", dim_name, "global_captured_city_jaccard_distance", jg_st, jg, jg_err, f">= {gates_cfg['d7_min_global_city_jaccard']}", lambda x: x >= float(gates_cfg["d7_min_global_city_jaccard"])),
        _num_gate("D7_milestone_levenshtein", dim_name, "global_city_milestone_levenshtein", lv_st, lev, lv_err, f">= {gates_cfg['d7_min_global_milestone_levenshtein']}", lambda x: x >= float(gates_cfg["d7_min_global_milestone_levenshtein"])),
        _num_gate("D7_doctrine_retention", dim_name, "doctrine_entropy_retention_ratio", rt_st, ret, rt_err, f">= {gates_cfg['d7_min_doctrine_retention_ratio']}", lambda x: x >= float(gates_cfg["d7_min_doctrine_retention_ratio"])),
    ]
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_data, "gates": gates}
