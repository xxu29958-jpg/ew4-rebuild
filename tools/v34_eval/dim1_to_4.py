"""Dimension evaluators for Dim 1 (Skill Trace), Dim 2 (Tactical), Dim 3 (Tension), and Dim 4 (War Pacing)."""
from __future__ import annotations

from pathlib import Path
import statistics
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .common import (
    _case_int,
    _first_existing,
    _gate,
    _mean_or_none,
    _num_gate,
    _parse_declared_seeds_eval,
    _parse_metric_num,
    _raw_mean_or_none,
    _read_json_checked,
    _resolve_json_member_path,
    _rollup_status,
    _round_display_floats,
    _sanitize_str,
    _short_for_late_choke,
    _strict_float,
    _strict_int,
    _unrounded_we,
)


def eval_dim1_skill_trace(
    we,
    skill_path: Optional[Path],
    gates_cfg: Dict[str, Any],
    seat: Optional[int],
    research_root: Optional[Path] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 1: Skill Expression (Skill Trace)"
    data: Optional[Dict[str, Any]] = None
    computed_from_native = False
    malformed_err: Optional[str] = None
    if skill_path is not None and skill_path.is_file():
        found, raw, err = _read_json_checked(skill_path)
        if found:
            if err is not None or not isinstance(raw, dict):
                malformed_err = err or "malformed JSON root"
            else:
                unwrapped_st = False
                has_outer_st_seat = "seat" in raw and raw["seat"] is not None
                outer_st_seat_raw = raw.get("seat")
                has_outer_st_seeds = "seeds" in raw and raw["seeds"] is not None
                outer_st_seeds_raw = raw.get("seeds")
                if "skill_trace" in raw and "ols_slope_beta" not in raw and "tiers" not in raw:
                    if not isinstance(raw["skill_trace"], dict):
                        malformed_err = "malformed skill_trace envelope"
                    else:
                        raw = raw["skill_trace"]
                        unwrapped_st = True
                manifest_st_seat: Optional[int] = None
                eff_st_seat: Optional[int] = seat
                if seat is not None and seat < 0:
                    malformed_err = "invalid CLI --seat override"
                if malformed_err is None:
                    if raw.get("cohort_valid") is False or raw.get("cohort_error"):
                        malformed_err = _sanitize_str(str(raw.get("cohort_error") or "invalid skill_trace cohort"))
                if malformed_err is None:
                    if "seat" in raw and raw["seat"] is not None:
                        s_st_v = _strict_int(raw["seat"])
                        if s_st_v is None or s_st_v < 0:
                            malformed_err = "invalid batch seat in skill_trace"
                        elif has_outer_st_seat and _strict_int(outer_st_seat_raw) != s_st_v:
                            malformed_err = "outer seat conflicts with inner skill_trace seat"
                        else:
                            manifest_st_seat = s_st_v
                    elif has_outer_st_seat:
                        s_st_v = _strict_int(outer_st_seat_raw)
                        if s_st_v is None or s_st_v < 0:
                            malformed_err = "invalid outer seat in skill_trace"
                        else:
                            manifest_st_seat = s_st_v
                decl_st_seeds: Optional[List[str]] = None
                if malformed_err is None:
                    if "seeds" in raw and raw["seeds"] is not None:
                        decl_st_seeds, malformed_err = _parse_declared_seeds_eval(raw["seeds"])
                    elif "declared_seeds" in raw and raw["declared_seeds"] is not None:
                        decl_st_seeds, malformed_err = _parse_declared_seeds_eval(raw["declared_seeds"])
                    elif ("seeds" in raw and raw["seeds"] is None) or ("declared_seeds" in raw and raw["declared_seeds"] is None):
                        malformed_err = "null seeds list in skill_trace"
                    elif has_outer_st_seeds:
                        decl_st_seeds, malformed_err = _parse_declared_seeds_eval(outer_st_seeds_raw)
                if malformed_err is None:
                    if "tiers" in raw and "ols_slope_beta" not in raw:
                        tiers_m = raw.get("tiers")
                        if not isinstance(tiers_m, list) or len(tiers_m) < 2 or not all(isinstance(t_it, dict) and "case_dirs" in t_it for t_it in tiers_m):
                            malformed_err = "skill_trace manifest requires >= 2 tier dicts with case_dirs"
                        elif "n_tiers" in raw and _strict_int(raw.get("n_tiers")) != len(tiers_m):
                            malformed_err = "skill_trace n_tiers disagrees with tiers length"
                        elif any(_strict_int(t_it.get("tier_idx")) is None for t_it in tiers_m) or len({_strict_int(t_it.get("tier_idx")) for t_it in tiers_m}) != len(tiers_m):
                            malformed_err = "missing or duplicate tier_idx in skill_trace manifest"
                        else:
                            tiers_resolved: List[Dict[str, Any]] = []
                            for t_it in tiers_m:
                                if "seat" in t_it and t_it["seat"] is not None:
                                    ts_v = _strict_int(t_it["seat"])
                                    if ts_v is None or ts_v < 0:
                                        malformed_err = "invalid or conflicting per-tier seat in skill_trace manifest"
                                        break
                                    t_decl_s: Optional[int] = ts_v
                                else:
                                    t_decl_s = manifest_st_seat
                                if seat is not None and t_decl_s is not None and t_decl_s != seat:
                                    malformed_err = f"CLI --seat {seat} conflicts with skill_trace seat {t_decl_s}"
                                    break
                                t_eff_s = seat if seat is not None else t_decl_s
                                t_upd = dict(t_it)
                                if isinstance(t_it.get("case_dirs"), list):
                                    t_upd["case_dirs"] = [
                                        str(_resolve_json_member_path(cp, skill_path, research_root)) if isinstance(cp, (str, Path)) else cp
                                        for cp in t_it["case_dirs"]
                                    ]
                                if t_eff_s is not None:
                                    t_upd["seat"] = t_eff_s
                                tiers_resolved.append(t_upd)
                            if malformed_err is None:
                                try:
                                    with _unrounded_we(we):
                                        st_computed = we.compute_skill_trace(
                                            tiers_resolved,
                                            seat=seat if seat is not None else manifest_st_seat,
                                            expected_seeds=decl_st_seeds,
                                        )
                                    if st_computed.get("cohort_valid") is False or st_computed.get("cohort_error"):
                                        malformed_err = _sanitize_str(str(st_computed.get("cohort_error") or "invalid skill_trace cohort"))
                                    elif decl_st_seeds is not None:
                                        for t_sum in st_computed.get("tiers", []):
                                            obs_t_seeds = {k.split(":", 1)[1] for k in (t_sum.get("scores_by_seed") or {}).keys() if ":" in k}
                                            if obs_t_seeds != set(decl_st_seeds):
                                                malformed_err = "skill_trace tier seeds disagree with manifest seeds list"
                                                break
                                    if malformed_err is None:
                                        data = st_computed
                                        computed_from_native = True
                                except (OSError, ValueError, KeyError, TypeError) as exc:
                                    malformed_err = _sanitize_str(f"skill trace compute error: {exc}")
                    elif (
                        "ols_slope_beta" in raw
                        or unwrapped_st
                        or "adjacent_comparisons" in raw
                        or "n_tiers" in raw
                    ):
                        if seat is not None and manifest_st_seat is not None and manifest_st_seat != seat:
                            malformed_err = f"CLI --seat {seat} conflicts with skill_trace seat {manifest_st_seat}"
                        else:
                            eff_st_seat = seat if seat is not None else manifest_st_seat
                        is_producer_st = (
                            unwrapped_st
                            or ("adjacent_comparisons" in raw)
                            or ("n_tiers" in raw)
                            or ("precision_mode" in raw)
                            or ("tiers" in raw)
                        )
                        if malformed_err is not None:
                            pass
                        elif is_producer_st:
                            tiers_p = raw.get("tiers")
                            if raw.get("precision_mode") != "float64_unrounded":
                                malformed_err = "legacy rounded skill_trace export lacks float64_unrounded precision"
                            elif not isinstance(tiers_p, list) or len(tiers_p) < 2 or not all(isinstance(t_it, dict) for t_it in tiers_p):
                                malformed_err = "producer skill_trace export lacks valid tiers list"
                            elif "n_tiers" in raw and _strict_int(raw.get("n_tiers")) != len(tiers_p):
                                malformed_err = "skill_trace n_tiers disagrees with tiers length"
                            else:
                                rebuilt_tiers: List[Tuple[int, str, List[Dict[str, Any]]]] = []
                                st_tiers_ok = True
                                seen_t_idx: set[int] = set()
                                tier_pair_sets: List[set[Tuple[int, str]]] = []
                                all_s_ints: set[int] = set()
                                for idx_t, t_it in enumerate(tiers_p):
                                    t_idx_v = _strict_int(t_it.get("tier_idx"))
                                    sbs = t_it.get("scores_by_seed")
                                    if t_idx_v is None or t_idx_v in seen_t_idx or not isinstance(sbs, dict) or not sbs:
                                        st_tiers_ok = False
                                        break
                                    seen_t_idx.add(t_idx_v)
                                    if "n_runs" in t_it and _strict_int(t_it.get("n_runs")) != len(sbs):
                                        st_tiers_ok = False
                                        break
                                    synth_recs: List[Dict[str, Any]] = []
                                    cur_pairs: set[Tuple[int, str]] = set()
                                    for sk, sv in sbs.items():
                                        fv = _strict_float(sv)
                                        if fv is None or not isinstance(sk, str) or not sk:
                                            st_tiers_ok = False
                                            break
                                        s_part, seed_part = (sk.split(":", 1) if ":" in sk else ("0", sk))
                                        s_int = _case_int(s_part)
                                        seed_part = seed_part.strip()
                                        if s_int is None or not seed_part or (s_int, seed_part) in cur_pairs:
                                            st_tiers_ok = False
                                            break
                                        if eff_st_seat is not None and s_int != eff_st_seat:
                                            st_tiers_ok = False
                                            break
                                        cur_pairs.add((s_int, seed_part))
                                        all_s_ints.add(s_int)
                                        synth_recs.append({"seat": s_int, "seed": seed_part, "score": fv})
                                    if not st_tiers_ok:
                                        break
                                    if "mean_score" in t_it and t_it["mean_score"] is not None:
                                        ms_v = _strict_float(t_it.get("mean_score"))
                                        if ms_v is None or abs(ms_v - float(statistics.mean([r["score"] for r in synth_recs]))) > 1e-9:
                                            st_tiers_ok = False
                                            break
                                    tier_pair_sets.append(cur_pairs)
                                    rebuilt_tiers.append((t_idx_v, str(t_it.get("tier_name", f"T{idx_t}")), synth_recs))
                                if not st_tiers_ok:
                                    malformed_err = "producer skill_trace tiers lack valid or consistent scores_by_seed records"
                                elif len(all_s_ints) > 1 or any(ps != tier_pair_sets[0] for ps in tier_pair_sets[1:]):
                                    malformed_err = "mismatched campaign (seat, seed) population across skill_trace tiers"
                                elif decl_st_seeds is not None and {sp for _, sp in tier_pair_sets[0]} != set(decl_st_seeds):
                                    malformed_err = "skill_trace tier seeds disagree with declared seeds list"
                                else:
                                    try:
                                        with _unrounded_we(we):
                                            rebuilt_st = we.compute_skill_trace(rebuilt_tiers, expected_seeds=decl_st_seeds)
                                        if rebuilt_st.get("cohort_valid") is False:
                                            malformed_err = _sanitize_str(str(rebuilt_st.get("cohort_error") or "invalid skill_trace cohort"))
                                        else:
                                            b_sub = _strict_float(raw.get("ols_slope_beta"))
                                            r_sub = _strict_float(raw.get("spearman_rho_tier_means"))
                                            tvb_sub = raw.get("top_vs_bottom")
                                            tvb_reb = rebuilt_st["top_vs_bottom"]
                                            st_extra_bad = False
                                            for opt_k in ("tier_mean_ols_slope_beta", "spearman_rho_skill", "spearman_rho_raw"):
                                                if opt_k in raw and raw[opt_k] is not None:
                                                    ov = _strict_float(raw[opt_k])
                                                    if ov is None or abs(ov - float(rebuilt_st[opt_k])) > 1e-9:
                                                        st_extra_bad = True
                                                        break
                                            if not st_extra_bad and "monotonic_tier_means" in raw and raw["monotonic_tier_means"] is not None:
                                                if raw["monotonic_tier_means"] != rebuilt_st["monotonic_tier_means"]:
                                                    st_extra_bad = True
                                            if (
                                                st_extra_bad
                                                or b_sub is None
                                                or r_sub is None
                                                or not isinstance(tvb_sub, dict)
                                                or abs(b_sub - float(rebuilt_st["ols_slope_beta"])) > 1e-9
                                                or abs(r_sub - float(rebuilt_st["spearman_rho_tier_means"])) > 1e-9
                                                or _strict_int(tvb_sub.get("matched_pairs")) != int(tvb_reb["matched_pairs"])
                                                or (_strict_float(tvb_sub.get("win_rate")) is None)
                                                or abs(float(_strict_float(tvb_sub.get("win_rate"))) - float(tvb_reb["win_rate"])) > 1e-9  # type: ignore[arg-type]
                                                or (_strict_float(tvb_sub.get("wilcoxon_p_one_sided")) is None)
                                                or abs(float(_strict_float(tvb_sub.get("wilcoxon_p_one_sided"))) - float(tvb_reb["wilcoxon_p_one_sided"])) > 1e-9  # type: ignore[arg-type]
                                            ):
                                                malformed_err = "skill_trace header metrics disagree with per-tier scores_by_seed"
                                            else:
                                                data = raw
                                    except (OSError, ValueError, KeyError, TypeError) as exc:
                                        malformed_err = _sanitize_str(f"skill trace verify error: {exc}")
                        elif "ols_slope_beta" in raw and "top_vs_bottom" in raw:
                            if decl_st_seeds is not None and isinstance(raw.get("top_vs_bottom"), dict) and "matched_pairs" in raw["top_vs_bottom"]:
                                if _strict_int(raw["top_vs_bottom"].get("matched_pairs")) != len(decl_st_seeds):
                                    malformed_err = "skill_trace matched_pairs disagrees with declared seeds list"
                                else:
                                    data = raw
                            else:
                                data = raw
                        else:
                            malformed_err = "unrecognized skill trace JSON schema"
                    else:
                        malformed_err = "unrecognized skill trace JSON schema"
    elif skill_path is not None and skill_path.is_dir():
        cand = _first_existing(skill_path, ["manifest.json", "skill_trace_manifest.json", "skill_trace_summary.json", "skill_trace.json"])
        if cand is not None:
            return eval_dim1_skill_trace(we, cand, gates_cfg, seat, research_root=research_root)

    if malformed_err is not None:
        gates = [
            _gate("D1_ols_slope", dim_name, "ols_slope_beta", None, f"> {gates_cfg['d1_min_ols_slope']}", False, malformed_err),
            _gate("D1_spearman_tiers", dim_name, "spearman_rho_tier_means", None, f">= {gates_cfg['d1_min_spearman_rho_tier_means']}", False, malformed_err),
            _gate("D1_top_vs_bottom_wr", dim_name, "top_vs_bottom.win_rate", None, f">= {gates_cfg['d1_min_top_vs_bottom_win_rate']}", False, malformed_err),
            _gate("D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided", None, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}", False, malformed_err),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    if data is None:
        gates = [
            _gate("D1_ols_slope", dim_name, "ols_slope_beta", None, f"> {gates_cfg['d1_min_ols_slope']}", None, "No skill trace data"),
            _gate("D1_spearman_tiers", dim_name, "spearman_rho_tier_means", None, f">= {gates_cfg['d1_min_spearman_rho_tier_means']}", None),
            _gate("D1_top_vs_bottom_wr", dim_name, "top_vs_bottom.win_rate", None, f">= {gates_cfg['d1_min_top_vs_bottom_win_rate']}", None),
            _gate("D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided", None, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    b_st, beta, b_err = _parse_metric_num(data, ("ols_slope_beta",))
    r_st, rho_tm, r_err = _parse_metric_num(data, ("spearman_rho_tier_means", "spearman_rho_skill"), lo=-1.0, hi=1.0)
    tvb_raw = data.get("top_vs_bottom")
    if not isinstance(tvb_raw, dict):
        wr_st, wr_raw, wr_err = "INVALID", None, "malformed top_vs_bottom block"
        p_st, p_raw, p_err = "INVALID", None, "malformed top_vs_bottom block"
        n_pairs: Optional[int] = 0
        np_err = "malformed top_vs_bottom block"
    else:
        wr_st, wr_raw, wr_err = _parse_metric_num(tvb_raw, ("win_rate",), lo=0.0, hi=1.0)
        p_st, p_raw, p_err = _parse_metric_num(tvb_raw, ("wilcoxon_p_one_sided", "sign_test_p_one_sided"), lo=0.0, hi=1.0)
        np_st, np_val, np_err = _parse_metric_num(tvb_raw, ("matched_pairs",), as_int=True, lo=0)
        n_pairs = int(np_val) if (np_st == "OK" and np_val is not None) else (0 if np_st == "MISSING" else None)
        if wr_st == "OK" and n_pairs is not None and n_pairs > 0 and "wins" in tvb_raw and "ties" in tvb_raw:
            w_cnt = _strict_int(tvb_raw.get("wins"))
            t_cnt = _strict_int(tvb_raw.get("ties"))
            if w_cnt is not None and t_cnt is not None and 0 <= w_cnt <= n_pairs and 0 <= t_cnt <= n_pairs and (w_cnt + t_cnt) <= n_pairs:
                exact_wr = (w_cnt + 0.5 * t_cnt) / n_pairs
                if abs(float(wr_raw) - exact_wr) > 1e-3:
                    wr_st, wr_err = "INVALID", "win_rate disagrees with wins/ties/matched_pairs"
                else:
                    wr_raw = exact_wr

    is_unrounded = computed_from_native or data.get("precision_mode") == "float64_unrounded"
    disp_metrics = _round_display_floats(data, 4) if is_unrounded else data
    if n_pairs is None:
        wr_gate = _gate("D1_top_vs_bottom_wr", dim_name, "top_vs_bottom.win_rate", wr_raw, f">= {gates_cfg['d1_min_top_vs_bottom_win_rate']}", False, np_err)
        p_gate = _gate("D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided", p_raw, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}", False, np_err)
    else:
        wr_disp = round(float(wr_raw), 4) if (wr_st == "OK" and wr_raw is not None) else wr_raw
        wr_gate = _num_gate(
            "D1_top_vs_bottom_wr", dim_name, "top_vs_bottom.win_rate",
            wr_st, wr_raw, wr_err, f">= {gates_cfg['d1_min_top_vs_bottom_win_rate']}",
            lambda x: x >= float(gates_cfg["d1_min_top_vs_bottom_win_rate"]),
            f"n={n_pairs} matched seeds",
            disp_override=wr_disp,
        )
        p_disp = round(float(p_raw), 6) if (is_unrounded and isinstance(p_raw, float)) else p_raw
        if p_st == "INVALID":
            p_gate = _gate("D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided", p_raw, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}", False, p_err)
        elif p_st == "MISSING" or p_raw is None or n_pairs < 5:
            p_gate = _gate(
                "D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided",
                p_disp, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}", None,
                f"underpowered (n={n_pairs} < 5)" if n_pairs < 5 else "",
            )
        else:
            p_gate = _gate(
                "D1_top_vs_bottom_p", dim_name, "top_vs_bottom.wilcoxon_p_one_sided",
                p_disp, f"<= {gates_cfg['d1_max_top_vs_bottom_p']}",
                float(p_raw) <= float(gates_cfg["d1_max_top_vs_bottom_p"]),
                f"exact one-sided Wilcoxon (n={n_pairs})",
            )

    beta_disp = round(float(beta), 4) if (is_unrounded and isinstance(beta, float)) else beta
    rho_disp = round(float(rho_tm), 4) if (is_unrounded and isinstance(rho_tm, float)) else rho_tm
    gates = [
        _num_gate("D1_ols_slope", dim_name, "ols_slope_beta", b_st, beta, b_err, f"> {gates_cfg['d1_min_ols_slope']}", lambda x: x > float(gates_cfg["d1_min_ols_slope"]), disp_override=beta_disp),
        _num_gate("D1_spearman_tiers", dim_name, "spearman_rho_tier_means", r_st, rho_tm, r_err, f">= {gates_cfg['d1_min_spearman_rho_tier_means']}", lambda x: x >= float(gates_cfg["d1_min_spearman_rho_tier_means"]), disp_override=rho_disp),
        wr_gate,
        p_gate,
    ]
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_metrics, "gates": gates}


def eval_dim2_tactical_diversity(
    tactical_json: Optional[Dict[str, Any]],
    run_metrics: Sequence[Dict[str, Any]],
    gates_cfg: Dict[str, Any],
    json_error: Optional[str] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 2: Tactical Diversity"
    if json_error is not None:
        gates = [
            _gate("D2_tactical_entropy", dim_name, "mean_tactical_entropy", None, f">= {gates_cfg['d2_min_tactical_entropy']}", False, json_error),
            _gate("D2_dead_tactic_rate", dim_name, "mean_dead_tactic_rate", None, f"<= {gates_cfg['d2_max_dead_tactic_rate']}", False, json_error),
            _gate("D2_appropriateness", dim_name, "overall_appropriateness", None, f">= {gates_cfg['d2_min_appropriateness']}", False, json_error),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    raw_from_runs: Optional[Tuple[Optional[float], Optional[float], Optional[float]]] = None
    if tactical_json is not None:
        summary = tactical_json
    elif run_metrics:
        all_have_cmd_d2 = all(
            r.get("_has_commands_tsv", r.get("tactical_entropy") is not None) for r in run_metrics
        )
        schemas = sorted({str(r["tactical_schema"]) for r in run_metrics if r.get("tactical_schema")})
        schema = "wave4" if "wave4" in schemas else (schemas[0] if schemas else "legacy")
        agg_counts: Dict[str, int] = {}
        if all_have_cmd_d2:
            for r in run_metrics:
                for k, v in (r.get("tactical_class_counts") or {}).items():
                    agg_counts[k] = agg_counts.get(k, 0) + int(v)
        h_tac_raw_runs = (
            _raw_mean_or_none([r.get("tactical_entropy") for r in run_metrics])
            if (all_have_cmd_d2 and all(r.get("tactical_entropy") is not None for r in run_metrics))
            else None
        )
        dead_raw_runs = (
            _raw_mean_or_none([r.get("dead_tactic_rate") for r in run_metrics])
            if (all_have_cmd_d2 and all(r.get("dead_tactic_rate") is not None for r in run_metrics))
            else None
        )
        app_raw_runs = (
            _raw_mean_or_none([
                (r.get("tactical_appropriateness") or {}).get("overall_appropriateness") for r in run_metrics
            ])
            if (all_have_cmd_d2 and all(r.get("tactical_entropy") is not None for r in run_metrics))
            else None
        )
        raw_from_runs = (h_tac_raw_runs, dead_raw_runs, app_raw_runs)
        summary = {
            "n_runs": len(run_metrics),
            "tactical_schema": schema,
            "mean_tactical_entropy": round(h_tac_raw_runs, 4) if h_tac_raw_runs is not None else None,
            "mean_dead_tactic_rate": round(dead_raw_runs, 4) if dead_raw_runs is not None else None,
            "mean_seat_tactical_entropy": _mean_or_none([r.get("seat_tactical_entropy") for r in run_metrics]) if all_have_cmd_d2 else None,
            "pooled_tactical_class_counts": agg_counts,
            "withdrawal_adverse_rate": _mean_or_none([
                (r.get("tactical_appropriateness") or {}).get("withdrawal_adverse_rate") for r in run_metrics
            ]) if all_have_cmd_d2 else None,
            "siege_fortified_rate": _mean_or_none([
                (r.get("tactical_appropriateness") or {}).get("siege_fortified_rate") for r in run_metrics
            ]) if all_have_cmd_d2 else None,
            "encirclement_exposed_rate": _mean_or_none([
                (r.get("tactical_appropriateness") or {}).get("encirclement_exposed_rate") for r in run_metrics
            ]) if all_have_cmd_d2 else None,
            "overall_appropriateness": round(app_raw_runs, 4) if app_raw_runs is not None else None,
        }
    else:
        gates = [
            _gate("D2_tactical_entropy", dim_name, "mean_tactical_entropy", None, f">= {gates_cfg['d2_min_tactical_entropy']}", None),
            _gate("D2_dead_tactic_rate", dim_name, "mean_dead_tactic_rate", None, f"<= {gates_cfg['d2_max_dead_tactic_rate']}", None),
            _gate("D2_appropriateness", dim_name, "overall_appropriateness", None, f">= {gates_cfg['d2_min_appropriateness']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    schema = summary.get("tactical_schema", "legacy")
    if raw_from_runs is not None:
        h_st = "OK" if raw_from_runs[0] is not None else "MISSING"
        h_raw, h_err = raw_from_runs[0], ""
        d_st = "OK" if raw_from_runs[1] is not None else "MISSING"
        d_raw, d_err = raw_from_runs[1], ""
        a_st = "OK" if raw_from_runs[2] is not None else "MISSING"
        a_raw, a_err = raw_from_runs[2], ""
    else:
        h_st, h_raw, h_err = _parse_metric_num(summary, ("mean_tactical_entropy", "tactical_entropy"), lo=0.0)
        d_st, d_raw, d_err = _parse_metric_num(summary, ("mean_dead_tactic_rate", "dead_tactic_rate"), lo=0.0, hi=1.0)
        a_st, a_raw, a_err = _parse_metric_num(summary, ("overall_appropriateness",), lo=0.0, hi=1.0)
        if a_st == "MISSING" and isinstance(summary.get("tactical_appropriateness"), dict):
            a_st, a_raw, a_err = _parse_metric_num(summary["tactical_appropriateness"], ("overall_appropriateness",), lo=0.0, hi=1.0)
        if a_st == "OK" and a_raw is not None and isinstance(summary.get("tactical_appropriateness"), dict):
            ta_blk = summary["tactical_appropriateness"]
            present_sub = [
                ta_blk[k] for k in ("withdrawal_adverse_rate", "siege_fortified_rate", "encirclement_exposed_rate")
                if k in ta_blk and ta_blk[k] is not None
            ]
            if present_sub:
                sub_f = [_strict_float(v) for v in present_sub]
                if any(v is None or v < -1e-9 or v > 1.0 + 1e-9 for v in sub_f):
                    a_st, a_err = "INVALID", "invalid component rate in tactical_appropriateness"
                else:
                    exp_app = sum(float(v) for v in sub_f if v is not None) / len(sub_f)
                    is_unr_d2 = summary.get("precision_mode") == "float64_unrounded"
                    tol_d2 = 1e-9 if is_unr_d2 else 2e-4
                    cmp_app = exp_app if is_unr_d2 else round(exp_app, 4)
                    if abs(float(a_raw) - cmp_app) > tol_d2:
                        a_st, a_err = "INVALID", "overall_appropriateness disagrees with component rates"

    gates = [
        _num_gate(
            "D2_tactical_entropy", dim_name, "mean_tactical_entropy", h_st, h_raw, h_err,
            f">= {gates_cfg['d2_min_tactical_entropy']}",
            lambda x: x >= float(gates_cfg["d2_min_tactical_entropy"]),
            f"schema={schema}",
        ),
        _num_gate(
            "D2_dead_tactic_rate", dim_name, "mean_dead_tactic_rate", d_st, d_raw, d_err,
            f"<= {gates_cfg['d2_max_dead_tactic_rate']}",
            lambda x: x <= float(gates_cfg["d2_max_dead_tactic_rate"]),
            f"schema={schema}",
        ),
        _num_gate(
            "D2_appropriateness", dim_name, "overall_appropriateness", a_st, a_raw, a_err,
            f">= {gates_cfg['d2_min_appropriateness']}",
            lambda x: x >= float(gates_cfg["d2_min_appropriateness"]),
            "requires Wave 4 context_flags" if a_st == "MISSING" else "situational appropriateness",
        ),
    ]
    disp_summary = _round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_summary, "gates": gates}


def eval_dim3_tension_drama(
    tension_json: Optional[Dict[str, Any]],
    run_metrics: Sequence[Dict[str, Any]],
    gates_cfg: Dict[str, Any],
    json_error: Optional[str] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 3: Battle Tension / Drama"
    if json_error is not None:
        gates = [
            _gate("D3_ludii_drama", dim_name, "mean_ludii_drama", None, f">= {gates_cfg['d3_min_mean_ludii_drama']}", False, json_error),
            _gate("D3_swing_volatility", dim_name, "mean_swing_volatility", None, f"[{gates_cfg['d3_min_swing_volatility']}, {gates_cfg['d3_max_swing_volatility']}]", False, json_error),
            _gate("D3_surge_coupling", dim_name, "mean_surge_territorial_coupling", None, f">= {gates_cfg['d3_min_surge_territorial_coupling']}", False, json_error),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    raw_from_runs: Optional[Tuple[Optional[float], Optional[float], Optional[float]]] = None
    if tension_json is not None:
        summary = dict(tension_json)
        if "delegation_source" in summary and "played_rounds" in summary:
            ld_v = summary.get("ludii_drama")
            has_w_s = (
                ld_v is not None
                and summary.get("max_comeback_deficit") is not None
            )
            summary.setdefault("n_runs", 1)
            summary.setdefault("mean_ludii_drama", ld_v if has_w_s else None)
            summary.setdefault("max_ludii_drama", ld_v if has_w_s else None)
            summary.setdefault(
                "comeback_run_fraction",
                (1.0 if float(ld_v) > 0.0 else 0.0) if (has_w_s and _strict_float(ld_v) is not None) else None,
            )
            summary.setdefault("mean_max_comeback_deficit", summary.get("max_comeback_deficit") if has_w_s else None)
            summary.setdefault("mean_global_lead_changes_per_30r", summary.get("global_lead_changes_per_30r") if has_w_s else None)
    elif run_metrics:
        all_have_rounds_d3 = all(
            r.get("_has_rounds_tsv", r.get("swing_volatility") is not None) for r in run_metrics
        )
        all_have_winner_d3 = all_have_rounds_d3 and all(
            r.get("ludii_drama") is not None
            and r.get("max_comeback_deficit") is not None
            for r in run_metrics
        )
        if all_have_rounds_d3:
            if all_have_winner_d3:
                dramas = [float(r["ludii_drama"]) for r in run_metrics]
                comeback_frac: Optional[float] = round(sum(1 for d in dramas if d > 0.0) / len(dramas), 4)
                drama_raw_runs: Optional[float] = _raw_mean_or_none(dramas)
                max_drama_disp: Optional[float] = round(max(dramas), 4)
                flips = [r.get("global_lead_changes_per_30r") for r in run_metrics]
                mean_glob_flips: Optional[float] = _mean_or_none(flips) if all(v is not None for v in flips) else None
                mean_deficit: Optional[float] = _mean_or_none([r.get("max_comeback_deficit") for r in run_metrics])
            else:
                comeback_frac = None
                drama_raw_runs = None
                max_drama_disp = None
                mean_glob_flips = None
                mean_deficit = None
            vol_raw_runs = (
                _raw_mean_or_none([r.get("swing_volatility") for r in run_metrics])
                if all(r.get("swing_volatility") is not None for r in run_metrics)
                else None
            )
            surge_raw_runs = (
                _raw_mean_or_none([r.get("surge_territorial_coupling") for r in run_metrics])
                if all(r.get("surge_territorial_coupling") is not None for r in run_metrics)
                else None
            )
            mean_focal_flips = (
                _mean_or_none([r.get("lead_changes_per_30r") for r in run_metrics])
                if all(r.get("lead_changes_per_30r") is not None for r in run_metrics)
                else None
            )
        else:
            comeback_frac = None
            drama_raw_runs = None
            vol_raw_runs = None
            surge_raw_runs = None
            max_drama_disp = None
            mean_glob_flips = None
            mean_deficit = None
            mean_focal_flips = None
        raw_from_runs = (drama_raw_runs, vol_raw_runs, surge_raw_runs)
        summary = {
            "n_runs": len(run_metrics),
            "mean_lead_changes_per_30r": mean_focal_flips,
            "mean_global_lead_changes_per_30r": mean_glob_flips,
            "mean_ludii_drama": round(drama_raw_runs, 4) if drama_raw_runs is not None else None,
            "max_ludii_drama": max_drama_disp,
            "comeback_run_fraction": comeback_frac,
            "mean_max_comeback_deficit": mean_deficit,
            "mean_swing_volatility": round(vol_raw_runs, 4) if vol_raw_runs is not None else None,
            "mean_surge_territorial_coupling": round(surge_raw_runs, 4) if surge_raw_runs is not None else None,
        }
    else:
        gates = [
            _gate("D3_ludii_drama", dim_name, "mean_ludii_drama", None, f">= {gates_cfg['d3_min_mean_ludii_drama']}", None),
            _gate("D3_swing_volatility", dim_name, "mean_swing_volatility", None, f"[{gates_cfg['d3_min_swing_volatility']}, {gates_cfg['d3_max_swing_volatility']}]", None),
            _gate("D3_surge_coupling", dim_name, "mean_surge_territorial_coupling", None, f">= {gates_cfg['d3_min_surge_territorial_coupling']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    if raw_from_runs is not None:
        dr_st, dr_raw, dr_err = ("OK" if raw_from_runs[0] is not None else "MISSING"), raw_from_runs[0], ""
        v_st, v_raw, v_err = ("OK" if raw_from_runs[1] is not None else "MISSING"), raw_from_runs[1], ""
        s_st, s_raw, s_err = ("OK" if raw_from_runs[2] is not None else "MISSING"), raw_from_runs[2], ""
    else:
        dr_st, dr_raw, dr_err = _parse_metric_num(summary, ("mean_ludii_drama", "ludii_drama"), lo=0.0)
        v_st, v_raw, v_err = _parse_metric_num(summary, ("mean_swing_volatility", "swing_volatility"), lo=0.0)
        s_st, s_raw, s_err = _parse_metric_num(summary, ("mean_surge_territorial_coupling", "surge_territorial_coupling"), lo=-1.0, hi=1.0)

    cf_disp = summary.get("comeback_run_fraction")
    if isinstance(cf_disp, float) and summary.get("precision_mode") == "float64_unrounded":
        cf_disp = round(cf_disp, 4)
    dr_detail = (
        f"comeback_fraction={cf_disp}"
        if (dr_st != "MISSING" and cf_disp is not None)
        else ("comeback_fraction=PENDING" if dr_st == "MISSING" else "")
    )
    members = [summary] if tension_json is not None else run_metrics
    conflicts = list(dict.fromkeys(r for m in members for r in m.get("outcome_conflict_reasons", m.get("conflict_reasons", ()))))
    if conflicts:
        dr_st, dr_raw, dr_err, dr_detail = "INVALID", None, "; ".join(conflicts), ""
    if dr_st == "MISSING":
        if any(m.get("observation_censored") for m in members):
            reason = "observation_censored"
        elif members and all(m.get("eventual_winner_seat") is not None for m in members):
            reason = "missing_winner_trajectory"
        else:
            reason = "missing_proved_winner"
        dr_detail = f"comeback_fraction=PENDING ({reason})"
    gates = [
        _num_gate(
            "D3_ludii_drama", dim_name, "mean_ludii_drama", dr_st, dr_raw, dr_err,
            f">= {gates_cfg['d3_min_mean_ludii_drama']}",
            lambda x: x >= float(gates_cfg["d3_min_mean_ludii_drama"]),
            dr_detail,
        ),
        _num_gate(
            "D3_swing_volatility", dim_name, "mean_swing_volatility", v_st, v_raw, v_err,
            f"[{gates_cfg['d3_min_swing_volatility']}, {gates_cfg['d3_max_swing_volatility']}]",
            lambda x: float(gates_cfg["d3_min_swing_volatility"]) <= x <= float(gates_cfg["d3_max_swing_volatility"]),
        ),
        _num_gate(
            "D3_surge_coupling", dim_name, "mean_surge_territorial_coupling", s_st, s_raw, s_err,
            f">= {gates_cfg['d3_min_surge_territorial_coupling']}",
            lambda x: x >= float(gates_cfg["d3_min_surge_territorial_coupling"]),
        ),
    ]
    disp_summary = _round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_summary, "gates": gates}


def eval_dim4_war_pacing(
    pacing_json: Optional[Dict[str, Any]],
    run_metrics: Sequence[Dict[str, Any]],
    gates_cfg: Dict[str, Any],
    json_error: Optional[str] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 4: War Pacing & Anti-Stalemate"
    if json_error is not None:
        gates = [
            _gate("D4_max_no_loss_streak", dim_name, "max_longest_rounds_without_city_loss", None, f"<= {gates_cfg['d4_max_longest_no_city_loss']}", False, json_error),
            _gate("D4_all_belligerent_idle", dim_name, "mean_all_belligerent_idle_ratio", None, f"<= {gates_cfg['d4_max_all_belligerent_idle_ratio']}", False, json_error),
            _gate("D4_min_late_choke", dim_name, "min_late_choke_ratio", None, f">= {gates_cfg['d4_min_late_choke_ratio']}", False, json_error),
            _gate("D4_decisive_breakthrough", dim_name, "mean_decisive_breakthrough_rate", None, f">= {gates_cfg['d4_min_decisive_breakthrough_rate']}", False, json_error),
            _gate("D4_cityless_countries", dim_name, "max_cityless_countries_count", None, f"<= {gates_cfg['d4_max_cityless_countries']}", False, json_error),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    raw_from_runs: Optional[Tuple[Optional[int], Optional[float], Optional[float], Optional[float], Optional[int]]] = None
    if pacing_json is not None:
        summary = pacing_json
    elif run_metrics:
        population_known = not any(r.get("_pacing_population_unknown") for r in run_metrics)
        all_have_rounds_d4 = population_known and all(
            r.get("_has_rounds_tsv", r.get("longest_rounds_without_city_loss") is not None) for r in run_metrics
        )
        all_have_cities_d4 = all(
            r.get("_has_cities_tsv", (r.get("decisive_breakthrough_rate") is not None or r.get("early_mid_late_transfer_rates") is not None))
            for r in run_metrics
        )
        all_have_timing_d4 = population_known and all(
            r.get("played_rounds") is not None for r in run_metrics
        )
        all_have_cmd_d4 = all(
            r.get("_has_commands_tsv", r.get("tactical_entropy") is not None) for r in run_metrics
        )
        has_all_streaks = all_have_rounds_d4 and all(
            r.get("longest_rounds_without_city_loss") is not None for r in run_metrics
        )
        worst_streak_run = (
            max(run_metrics, key=lambda r: int(r["longest_rounds_without_city_loss"]))
            if has_all_streaks
            else None
        )
        eligible = [r for r in run_metrics if not _short_for_late_choke(r)]
        has_all_chokes = all((_strict_int(r.get("played_rounds")) or 0) >= 26
                             and r.get("late_choke_ratio") is not None for r in eligible)
        choke_runs = eligible if has_all_chokes else []
        worst_choke_run = min(choke_runs, key=lambda r: float(r["late_choke_ratio"])) if choke_runs else None
        per_run = [
            _round_display_floats({
                "run": r.get("_dir_name", f"seat_{r.get('seat')}"),
                "seat": r.get("seat"),
                "played_rounds": r.get("played_rounds"),
                "longest_rounds_without_city_loss": r.get("longest_rounds_without_city_loss"),
                "city_transfers_window": r.get("city_transfers_window"),
                "idle_non_prep_ratio": r.get("idle_non_prep_ratio"),
                "all_belligerent_idle_ratio": r.get("all_belligerent_idle_ratio"),
                "early_mid_late_transfer_rates": r.get("early_mid_late_transfer_rates"),
                "late_choke_ratio": r.get("late_choke_ratio"),
                "decisive_breakthrough_rate": r.get("decisive_breakthrough_rate"),
                "cityless_countries_count": r.get("cityless_countries_count"),
            }, 4)
            for r in run_metrics
        ]
        ms_raw: Optional[int] = int(worst_streak_run["longest_rounds_without_city_loss"]) if worst_streak_run is not None else None
        has_all_idle = (
            all_have_rounds_d4
            and all_have_cmd_d4
            and all_have_timing_d4
            and all(r.get("all_belligerent_idle_ratio") is not None for r in run_metrics)
        )
        idle_raw = _raw_mean_or_none([r.get("all_belligerent_idle_ratio") for r in run_metrics]) if has_all_idle else None
        choke_raw = float(worst_choke_run["late_choke_ratio"]) if worst_choke_run else None
        bt_raw = (
            _raw_mean_or_none([r.get("decisive_breakthrough_rate") for r in run_metrics])
            if (all_have_cities_d4 and all_have_timing_d4 and all(r.get("decisive_breakthrough_rate") is not None for r in run_metrics))
            else None
        )
        cl_raw: Optional[int] = (
            max(int(r["cityless_countries_count"]) for r in run_metrics)
            if (all_have_rounds_d4 and all(r.get("cityless_countries_count") is not None for r in run_metrics))
            else None
        )
        raw_from_runs = (ms_raw, idle_raw, choke_raw, bt_raw, cl_raw)
        summary = {
            "n_runs": len(run_metrics) if population_known else None,
            "max_longest_rounds_without_city_loss": ms_raw,
            "worst_stalemate_run": worst_streak_run.get("_dir_name", f"seat_{worst_streak_run.get('seat')}") if worst_streak_run is not None else None,
            "mean_longest_rounds_without_city_loss": _mean_or_none([r.get("longest_rounds_without_city_loss") for r in run_metrics]) if has_all_streaks else None,
            "mean_idle_non_prep_ratio": _mean_or_none([r.get("idle_non_prep_ratio") for r in run_metrics]) if has_all_idle else None,
            "mean_all_belligerent_idle_ratio": round(idle_raw, 4) if idle_raw is not None else None,
            "max_all_belligerent_idle_ratio": round(max(float(r["all_belligerent_idle_ratio"]) for r in run_metrics), 4) if has_all_idle else None,
            "min_late_choke_ratio": round(choke_raw, 4) if choke_raw is not None else None,
            "worst_choke_run": worst_choke_run.get("_dir_name") if worst_choke_run else None,
            "mean_late_choke_ratio": _mean_or_none([r.get("late_choke_ratio") for r in choke_runs]),
            "mean_decisive_breakthrough_rate": round(bt_raw, 4) if bt_raw is not None else None,
            "max_cityless_countries_count": cl_raw,
            "per_run": per_run,
        }
    else:
        gates = [
            _gate("D4_max_no_loss_streak", dim_name, "max_longest_rounds_without_city_loss", None, f"<= {gates_cfg['d4_max_longest_no_city_loss']}", None),
            _gate("D4_all_belligerent_idle", dim_name, "mean_all_belligerent_idle_ratio", None, f"<= {gates_cfg['d4_max_all_belligerent_idle_ratio']}", None),
            _gate("D4_min_late_choke", dim_name, "min_late_choke_ratio", None, f">= {gates_cfg['d4_min_late_choke_ratio']}", None),
            _gate("D4_decisive_breakthrough", dim_name, "mean_decisive_breakthrough_rate", None, f">= {gates_cfg['d4_min_decisive_breakthrough_rate']}", None),
            _gate("D4_cityless_countries", dim_name, "max_cityless_countries_count", None, f"<= {gates_cfg['d4_max_cityless_countries']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    if raw_from_runs is not None:
        ms_st, max_streak, ms_err = ("OK" if raw_from_runs[0] is not None else "MISSING"), raw_from_runs[0], ""
        id_st, all_idle, id_err = ("OK" if raw_from_runs[1] is not None else "MISSING"), raw_from_runs[1], ""
        ch_st, min_choke, ch_err = ("OK" if raw_from_runs[2] is not None else "MISSING"), raw_from_runs[2], ""
        bt_st, bt_rate, bt_err = ("OK" if raw_from_runs[3] is not None else "MISSING"), raw_from_runs[3], ""
        cl_st, cityless, cl_err = ("OK" if raw_from_runs[4] is not None else "MISSING"), raw_from_runs[4], ""
    else:
        ms_st, max_streak, ms_err = _parse_metric_num(summary, ("max_longest_rounds_without_city_loss", "longest_rounds_without_city_loss"), as_int=True, lo=0)
        duration_evidence = summary if "played_rounds" not in summary or summary["played_rounds"] is not None else {}
        id_st, all_idle, id_err = _parse_metric_num(duration_evidence, ("mean_all_belligerent_idle_ratio", "all_belligerent_idle_ratio"), lo=0.0, hi=1.0)
        single_short_choke = "min_late_choke_ratio" not in summary and "played_rounds" in summary and (_strict_int(summary.get("played_rounds")) or 0) < 26
        ch_st, min_choke, ch_err = ("MISSING", None, "") if single_short_choke else _parse_metric_num(duration_evidence, ("min_late_choke_ratio", "late_choke_ratio"), lo=0.0)
        bt_st, bt_rate, bt_err = _parse_metric_num(duration_evidence, ("mean_decisive_breakthrough_rate", "decisive_breakthrough_rate"), lo=0.0, hi=1.0)
        cl_st, cityless, cl_err = _parse_metric_num(summary, ("max_cityless_countries_count", "cityless_countries_count"), as_int=True, lo=0)
        is_unr_d4 = summary.get("precision_mode") == "float64_unrounded"
        if isinstance(summary.get("early_mid_late_transfer_rates"), dict) and ch_st == "OK" and min_choke is not None:
            eml_d4 = summary["early_mid_late_transfer_rates"]
            er_d4 = _strict_float(eml_d4.get("early_r1_10"))
            lr_d4 = _strict_float(eml_d4.get("late_r26_plus"))
            if er_d4 is None or lr_d4 is None or er_d4 < -1e-9 or lr_d4 < -1e-9:
                ch_st, ch_err = "INVALID", "invalid early_mid_late_transfer_rates"
            else:
                exp_ch4 = lr_d4 / max(0.05, er_d4)
                tol_ch4 = 1e-9 if is_unr_d4 else 2e-4
                cmp_ch4 = exp_ch4 if is_unr_d4 else round(exp_ch4, 4)
                if abs(float(min_choke) - cmp_ch4) > tol_ch4:
                    ch_st, ch_err = "INVALID", "late_choke_ratio disagrees with early_mid_late_transfer_rates"
        if "per_run" in summary and summary["per_run"] is not None:
            pr_list = summary["per_run"]
            pr_err: Optional[str] = None
            if not isinstance(pr_list, list) or not pr_list or not all(isinstance(rx, dict) for rx in pr_list):
                pr_err = "malformed per_run breakdown in war_pacing"
            elif "n_runs" in summary and _strict_int(summary.get("n_runs")) != len(pr_list):
                pr_err = "war_pacing n_runs disagrees with per_run length"
            else:
                tol_pr = 1e-9 if is_unr_d4 else 2e-4
                pr_streaks: List[int] = []
                pr_idles: List[float] = []
                pr_chokes: List[float] = []
                pr_bts: List[float] = []
                pr_cl: List[int] = []
                for rx in pr_list:
                    r_st_v = _strict_int(rx.get("longest_rounds_without_city_loss"))
                    r_id_v = _strict_float(rx.get("all_belligerent_idle_ratio"))
                    r_bt_v = _strict_float(rx.get("decisive_breakthrough_rate"))
                    r_pr_v = _strict_int(rx.get("played_rounds"))
                    r_tw_v = _strict_int(rx.get("city_transfers_window"))
                    if r_st_v is None or r_st_v < 0 or r_id_v is None or r_bt_v is None or r_pr_v is None or r_pr_v <= 0 or r_tw_v is None or r_tw_v < 0:
                        pr_err = "invalid numeric field in war_pacing per_run row"
                        break
                    pr_streaks.append(r_st_v)
                    pr_idles.append(r_id_v)
                    pr_bts.append(r_bt_v)
                    if "cityless_countries_count" in rx and rx["cityless_countries_count"] is not None:
                        rc_v = _strict_int(rx.get("cityless_countries_count"))
                        if rc_v is None or rc_v < 0:
                            pr_err = "invalid cityless_countries_count in war_pacing per_run row"
                            break
                        pr_cl.append(rc_v)
                    rc_ch = rx.get("late_choke_ratio")
                    if rc_ch is not None:
                        rc_ch_f = _strict_float(rc_ch)
                        if rc_ch_f is None or rc_ch_f < 0.0:
                            pr_err = "invalid late_choke_ratio in war_pacing per_run row"
                            break
                        if isinstance(rx.get("early_mid_late_transfer_rates"), dict):
                            re_f = _strict_float(rx["early_mid_late_transfer_rates"].get("early_r1_10"))
                            rl_f = _strict_float(rx["early_mid_late_transfer_rates"].get("late_r26_plus"))
                            if re_f is None or rl_f is None:
                                pr_err = "invalid early_mid_late_transfer_rates in war_pacing per_run row"
                                break
                            exp_rch = rl_f / max(0.05, re_f)
                            if abs(rc_ch_f - (exp_rch if is_unr_d4 else round(exp_rch, 4))) > 5e-4:
                                pr_err = "per_run late_choke_ratio disagrees with early_mid_late_transfer_rates"
                                break
                        if r_pr_v >= 26:
                            pr_chokes.append(rc_ch_f)
                if pr_err is None:
                    if ms_st == "OK" and max_streak != max(pr_streaks):
                        pr_err = "max_longest_rounds_without_city_loss disagrees with per_run"
                    elif id_st == "OK" and all_idle is not None and abs(float(all_idle) - (float(statistics.mean(pr_idles)) if is_unr_d4 else round(float(statistics.mean(pr_idles)), 4))) > tol_pr:
                        pr_err = "mean_all_belligerent_idle_ratio disagrees with per_run"
                    elif ch_st == "OK" and min_choke is not None and (not pr_chokes or abs(float(min_choke) - min(pr_chokes)) > tol_pr):
                        pr_err = "min_late_choke_ratio disagrees with per_run"
                    elif bt_st == "OK" and bt_rate is not None and abs(float(bt_rate) - (float(statistics.mean(pr_bts)) if is_unr_d4 else round(float(statistics.mean(pr_bts)), 4))) > tol_pr:
                        pr_err = "mean_decisive_breakthrough_rate disagrees with per_run"
                    elif cl_st == "OK" and pr_cl and len(pr_cl) == len(pr_list) and cityless != max(pr_cl):
                        pr_err = "max_cityless_countries_count disagrees with per_run"
            if pr_err is not None:
                gates = [
                    _gate("D4_max_no_loss_streak", dim_name, "max_longest_rounds_without_city_loss", None, f"<= {gates_cfg['d4_max_longest_no_city_loss']}", False, pr_err),
                    _gate("D4_all_belligerent_idle", dim_name, "mean_all_belligerent_idle_ratio", None, f"<= {gates_cfg['d4_max_all_belligerent_idle_ratio']}", False, pr_err),
                    _gate("D4_min_late_choke", dim_name, "min_late_choke_ratio", None, f">= {gates_cfg['d4_min_late_choke_ratio']}", False, pr_err),
                    _gate("D4_decisive_breakthrough", dim_name, "mean_decisive_breakthrough_rate", None, f">= {gates_cfg['d4_min_decisive_breakthrough_rate']}", False, pr_err),
                    _gate("D4_cityless_countries", dim_name, "max_cityless_countries_count", None, f"<= {gates_cfg['d4_max_cityless_countries']}", False, pr_err),
                ]
                return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    gates = [
        _num_gate(
            "D4_max_no_loss_streak", dim_name, "max_longest_rounds_without_city_loss", ms_st, max_streak, ms_err,
            f"<= {gates_cfg['d4_max_longest_no_city_loss']}",
            lambda x: x <= int(gates_cfg["d4_max_longest_no_city_loss"]),
            f"worst={summary.get('worst_stalemate_run', '')}",
        ),
        _num_gate(
            "D4_all_belligerent_idle", dim_name, "mean_all_belligerent_idle_ratio", id_st, all_idle, id_err,
            f"<= {gates_cfg['d4_max_all_belligerent_idle_ratio']}",
            lambda x: x <= float(gates_cfg["d4_max_all_belligerent_idle_ratio"]),
        ),
        _num_gate(
            "D4_min_late_choke", dim_name, "min_late_choke_ratio", ch_st, min_choke, ch_err,
            f">= {gates_cfg['d4_min_late_choke_ratio']}",
            lambda x: x >= float(gates_cfg["d4_min_late_choke_ratio"]),
            f"worst={summary.get('worst_choke_run', '')}" if ch_st == "OK" else "no runs >= R26",
        ),
        _num_gate(
            "D4_decisive_breakthrough", dim_name, "mean_decisive_breakthrough_rate", bt_st, bt_rate, bt_err,
            f">= {gates_cfg['d4_min_decisive_breakthrough_rate']}",
            lambda x: x >= float(gates_cfg["d4_min_decisive_breakthrough_rate"]),
        ),
        _num_gate(
            "D4_cityless_countries", dim_name, "max_cityless_countries_count", cl_st, cityless, cl_err,
            f"<= {gates_cfg['d4_max_cityless_countries']}",
            lambda x: x <= int(gates_cfg["d4_max_cityless_countries"]),
        ),
    ]
    disp_summary = _round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_summary, "gates": gates}
