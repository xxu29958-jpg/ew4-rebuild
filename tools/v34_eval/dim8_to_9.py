"""Dimension evaluators for Dim 8 (Emergent Narrative) and Dim 9 (Cognitive Load)."""
from __future__ import annotations

import statistics
from typing import Any, Dict, List, Optional, Sequence

from .common import (
    _fmt_int_safe,
    _gate,
    _mean_or_none,
    _num_gate,
    _parse_metric_num,
    _raw_mean_or_none,
    _raw_median_or_none,
    _rollup_status,
    _round_display_floats,
    _safe_str_val,
    _strict_int,
)


def eval_dim8_emergent_narrative(
    narrative_json: Optional[Dict[str, Any]],
    run_metrics: Sequence[Dict[str, Any]],
    gates_cfg: Dict[str, Any],
    json_error: Optional[str] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 8: Historical Immersion / Emergent Narrative"
    if json_error is not None:
        gates = [
            _gate("D8_causal_arc_continuity", dim_name, "mean_causal_arc_continuity", None, f">= {gates_cfg['d8_min_causal_arc_continuity']}", False, json_error),
            _gate("D8_commander_career_arcs", dim_name, "total_commander_career_arcs", None, f">= {gates_cfg['d8_min_commander_career_arcs']}", False, json_error),
            _gate("D8_force_preserved", dim_name, "total_force_preserved_events", None, f">= {gates_cfg['d8_min_force_preserved_events']}", False, json_error),
            _gate("D8_diplomatic_consequence", dim_name, "mean_diplomatic_consequence_rate", None, f">= {gates_cfg['d8_min_diplomatic_consequence_rate']}", False, json_error),
            _gate("D8_veteran_lineages", dim_name, "total_veteran_regiment_lineages", None, f">= {gates_cfg['d8_min_veteran_regiment_lineages']}", False, json_error),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    raw_from_runs: Optional[Tuple[Optional[float], Optional[int], Optional[int], Optional[float], Optional[int]]] = None
    if narrative_json is not None:
        summary = narrative_json
        if summary.get("narrative_telemetry_present") is False or (
            "n_runs_with_narrative_telemetry" in summary
            and _strict_int(summary.get("n_runs_with_narrative_telemetry")) == 0
        ):
            has_telemetry = False
        else:
            has_telemetry = True
    elif run_metrics:
        present_runs = [r for r in run_metrics if r.get("narrative_telemetry_present")]
        has_telemetry = len(present_runs) > 0
        src = present_runs if present_runs else run_metrics
        all_merit = all(
            r.get("_has_merit_tsv", r.get("commander_career_arcs") is not None) for r in run_metrics
        )
        all_honors = all(
            r.get("_has_honors_tsv", r.get("causal_arc_continuity") is not None) for r in run_metrics
        )
        all_dip = all(
            r.get("_has_dip_tsv", True)
            and r.get("_has_cities_tsv", (r.get("decisive_breakthrough_rate") is not None or r.get("early_mid_late_transfer_rates") is not None))
            and r.get("_has_rounds_tsv", r.get("longest_rounds_without_city_loss") is not None)
            for r in run_metrics
        )
        all_lineage = all(
            r.get("_has_lineage_tsv", r.get("veteran_regiment_lineages") is not None) for r in run_metrics
        )
        cac_raw = (
            _raw_mean_or_none([r.get("causal_arc_continuity") for r in src])
            if (has_telemetry and all_merit and all_honors)
            else None
        )
        arcs_raw = (
            sum(int(r["commander_career_arcs"]) for r in src)
            if (has_telemetry and all_merit and all(r.get("commander_career_arcs") is not None for r in src))
            else None
        )
        fp_raw = (
            sum(int(r["force_preserved_events"]) for r in src)
            if (has_telemetry and all_merit and all(r.get("force_preserved_events") is not None for r in src))
            else None
        )
        dip_raw = _raw_mean_or_none([r.get("diplomatic_consequence_rate") for r in src]) if (has_telemetry and all_dip) else None
        vet_raw = (
            sum(int(r["veteran_regiment_lineages"]) for r in src)
            if (has_telemetry and all_lineage and all(r.get("veteran_regiment_lineages") is not None for r in src))
            else None
        )
        raw_from_runs = (cac_raw, arcs_raw, fp_raw, dip_raw, vet_raw)
        summary = {
            "n_runs": len(run_metrics),
            "n_runs_with_narrative_telemetry": len(present_runs),
            "narrative_telemetry_present": has_telemetry,
            "mean_causal_arc_continuity": round(cac_raw, 4) if cac_raw is not None else None,
            "total_commander_career_arcs": arcs_raw,
            "mean_commander_career_arcs": _mean_or_none([r.get("commander_career_arcs") for r in src]) if (has_telemetry and all_merit) else None,
            "total_force_preserved_events": fp_raw,
            "mean_diplomatic_consequence_rate": round(dip_raw, 4) if dip_raw is not None else None,
            "total_veteran_regiment_lineages": vet_raw,
        }
    else:
        has_telemetry = False
        summary = {}

    if not has_telemetry:
        gates = [
            _gate("D8_causal_arc_continuity", dim_name, "mean_causal_arc_continuity", None, f">= {gates_cfg['d8_min_causal_arc_continuity']}", None, "requires Wave 4 merit-ledger/honors TSVs"),
            _gate("D8_commander_career_arcs", dim_name, "total_commander_career_arcs", None, f">= {gates_cfg['d8_min_commander_career_arcs']}", None, "requires Wave 4 merit-ledger.tsv"),
            _gate("D8_force_preserved", dim_name, "total_force_preserved_events", None, f">= {gates_cfg['d8_min_force_preserved_events']}", None, "requires Wave 4 merit-ledger.tsv"),
            _gate("D8_diplomatic_consequence", dim_name, "mean_diplomatic_consequence_rate", None, f">= {gates_cfg['d8_min_diplomatic_consequence_rate']}", None, "requires Wave 4 diplomacy-events.tsv"),
            _gate("D8_veteran_lineages", dim_name, "total_veteran_regiment_lineages", None, f">= {gates_cfg['d8_min_veteran_regiment_lineages']}", None, "requires Wave 4 unit-lineage.tsv"),
        ]
        disp_summary = dict(_round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary)
        for unavail_k in (
            "mean_causal_arc_continuity", "causal_arc_continuity",
            "total_commander_career_arcs", "commander_career_arcs", "mean_commander_career_arcs",
            "total_force_preserved_events", "force_preserved_events",
            "mean_diplomatic_consequence_rate", "diplomatic_consequence_rate",
            "total_veteran_regiment_lineages", "veteran_regiment_lineages",
        ):
            if unavail_k in disp_summary:
                disp_summary[unavail_k] = None
        return {"dimension": dim_name, "status": "PENDING", "metrics": disp_summary, "gates": gates}

    if raw_from_runs is not None:
        cac_st, cac, cac_err = ("OK" if raw_from_runs[0] is not None else "MISSING"), raw_from_runs[0], ""
        ar_st, arcs, ar_err = ("OK" if raw_from_runs[1] is not None else "MISSING"), raw_from_runs[1], ""
        fp_st, fp, fp_err = ("OK" if raw_from_runs[2] is not None else "MISSING"), raw_from_runs[2], ""
        dp_st, dip, dp_err = ("OK" if raw_from_runs[3] is not None else "MISSING"), raw_from_runs[3], ""
        vt_st, vet, vt_err = ("OK" if raw_from_runs[4] is not None else "MISSING"), raw_from_runs[4], ""
    else:
        cac_st, cac, cac_err = _parse_metric_num(summary, ("mean_causal_arc_continuity", "causal_arc_continuity"), lo=0.0, hi=1.0)
        ar_st, arcs, ar_err = _parse_metric_num(summary, ("total_commander_career_arcs", "commander_career_arcs"), as_int=True, lo=0)
        fp_st, fp, fp_err = _parse_metric_num(summary, ("total_force_preserved_events", "force_preserved_events"), as_int=True, lo=0)
        dp_st, dip, dp_err = _parse_metric_num(summary, ("mean_diplomatic_consequence_rate", "diplomatic_consequence_rate"), lo=0.0, hi=1.0)
        vt_st, vet, vt_err = _parse_metric_num(summary, ("total_veteran_regiment_lineages", "veteran_regiment_lineages"), as_int=True, lo=0)

    gates = [
        _num_gate("D8_causal_arc_continuity", dim_name, "mean_causal_arc_continuity", cac_st, cac, cac_err, f">= {gates_cfg['d8_min_causal_arc_continuity']}", lambda x: x >= float(gates_cfg["d8_min_causal_arc_continuity"])),
        _num_gate("D8_commander_career_arcs", dim_name, "total_commander_career_arcs", ar_st, arcs, ar_err, f">= {gates_cfg['d8_min_commander_career_arcs']}", lambda x: x >= int(gates_cfg["d8_min_commander_career_arcs"])),
        _num_gate("D8_force_preserved", dim_name, "total_force_preserved_events", fp_st, fp, fp_err, f">= {gates_cfg['d8_min_force_preserved_events']}", lambda x: x >= int(gates_cfg["d8_min_force_preserved_events"])),
        _num_gate("D8_diplomatic_consequence", dim_name, "mean_diplomatic_consequence_rate", dp_st, dip, dp_err, f">= {gates_cfg['d8_min_diplomatic_consequence_rate']}", lambda x: x >= float(gates_cfg["d8_min_diplomatic_consequence_rate"])),
        _num_gate("D8_veteran_lineages", dim_name, "total_veteran_regiment_lineages", vt_st, vet, vt_err, f">= {gates_cfg['d8_min_veteran_regiment_lineages']}", lambda x: x >= int(gates_cfg["d8_min_veteran_regiment_lineages"])),
    ]
    disp_summary = _round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_summary, "gates": gates}


def eval_dim9_cognitive_load(
    cognitive_json: Optional[Dict[str, Any]],
    run_metrics: Sequence[Dict[str, Any]],
    gates_cfg: Dict[str, Any],
    json_error: Optional[str] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 9: Cognitive Load & Micro Burden"
    if json_error is not None:
        gates = [
            _gate("D9_delegation_offload", dim_name, "mean_delegation_offload_ratio", None, f">= {gates_cfg['d9_min_delegation_offload_ratio']}", False, json_error),
            _gate("D9_human_apt_median", dim_name, "median_human_apt", None, f"<= {gates_cfg['d9_max_human_apt_median']}", False, json_error),
            _gate("D9_human_apt_p95", dim_name, "mean_human_apt_p95", None, f"<= {gates_cfg['d9_max_human_apt_p95']}", False, json_error),
            _gate("D9_hldr", dim_name, "mean_high_leverage_decision_ratio", None, f">= {gates_cfg['d9_min_hldr']}", False, json_error),
        ]
        return {"dimension": dim_name, "status": "FAIL", "metrics": {}, "gates": gates}

    raw_from_runs: Optional[Tuple[Optional[float], Optional[float], Optional[float], Optional[float]]] = None
    if cognitive_json is not None:
        summary = cognitive_json
    elif run_metrics:
        sources = sorted({str(r["delegation_source"]) for r in run_metrics if r.get("delegation_source")})
        all_off_d9 = all(r.get("delegation_offload_ratio") is not None for r in run_metrics)
        all_apt_d9 = all(
            r.get("_has_focal_rounds", r.get("_has_rounds_tsv", True))
            and r.get("_has_focal_commands", r.get("_has_commands_tsv", True))
            and r.get("_has_timing_tsv", True)
            and r.get("human_apt_median") is not None
            and r.get("human_apt_p95") is not None
            for r in run_metrics
        )
        all_hldr_d9 = all(
            r.get("_has_focal_commands", r.get("_has_commands_tsv", True)) and r.get("high_leverage_decision_ratio") is not None
            for r in run_metrics
        )
        off_raw = _raw_mean_or_none([r.get("delegation_offload_ratio") for r in run_metrics]) if all_off_d9 else None
        med_raw = _raw_median_or_none([r.get("human_apt_median") for r in run_metrics]) if all_apt_d9 else None
        p95_raw = _raw_mean_or_none([r.get("human_apt_p95") for r in run_metrics]) if all_apt_d9 else None
        hldr_raw = _raw_mean_or_none([r.get("high_leverage_decision_ratio") for r in run_metrics]) if all_hldr_d9 else None
        raw_from_runs = (off_raw, med_raw, p95_raw, hldr_raw)
        summary = {
            "n_runs": len(run_metrics),
            "delegation_sources": sources,
            "mean_delegation_offload_ratio": round(off_raw, 4) if off_raw is not None else None,
            "median_human_apt": round(med_raw, 4) if med_raw is not None else None,
            "max_human_apt_p95": round(max(float(r["human_apt_p95"]) for r in run_metrics), 4) if all_apt_d9 else None,
            "mean_human_apt_p95": round(p95_raw, 4) if p95_raw is not None else None,
            "mean_high_leverage_decision_ratio": round(hldr_raw, 4) if hldr_raw is not None else None,
        }
    else:
        gates = [
            _gate("D9_delegation_offload", dim_name, "mean_delegation_offload_ratio", None, f">= {gates_cfg['d9_min_delegation_offload_ratio']}", None),
            _gate("D9_human_apt_median", dim_name, "median_human_apt", None, f"<= {gates_cfg['d9_max_human_apt_median']}", None),
            _gate("D9_human_apt_p95", dim_name, "mean_human_apt_p95", None, f"<= {gates_cfg['d9_max_human_apt_p95']}", None),
            _gate("D9_hldr", dim_name, "mean_high_leverage_decision_ratio", None, f">= {gates_cfg['d9_min_hldr']}", None),
        ]
        return {"dimension": dim_name, "status": "PENDING", "metrics": {}, "gates": gates}

    if raw_from_runs is not None:
        of_st, offload, of_err = ("OK" if raw_from_runs[0] is not None else "MISSING"), raw_from_runs[0], ""
        md_st, apt_med, md_err = ("OK" if raw_from_runs[1] is not None else "MISSING"), raw_from_runs[1], ""
        p9_st, apt_p95, p9_err = ("OK" if raw_from_runs[2] is not None else "MISSING"), raw_from_runs[2], ""
        hl_st, hldr, hl_err = ("OK" if raw_from_runs[3] is not None else "MISSING"), raw_from_runs[3], ""
    else:
        of_st, offload, of_err = _parse_metric_num(summary, ("mean_delegation_offload_ratio", "delegation_offload_ratio"), lo=0.0, hi=1.0)
        md_st, apt_med, md_err = _parse_metric_num(summary, ("median_human_apt", "human_apt_median"), lo=0.0)
        p9_st, apt_p95, p9_err = _parse_metric_num(summary, ("mean_human_apt_p95", "human_apt_p95"), lo=0.0)
        hl_st, hldr, hl_err = _parse_metric_num(summary, ("mean_high_leverage_decision_ratio", "high_leverage_decision_ratio"), lo=0.0, hi=1.0)

    gates = [
        _num_gate("D9_delegation_offload", dim_name, "mean_delegation_offload_ratio", of_st, offload, of_err, f">= {gates_cfg['d9_min_delegation_offload_ratio']}", lambda x: x >= float(gates_cfg["d9_min_delegation_offload_ratio"])),
        _num_gate("D9_human_apt_median", dim_name, "median_human_apt", md_st, apt_med, md_err, f"<= {gates_cfg['d9_max_human_apt_median']}", lambda x: x <= float(gates_cfg["d9_max_human_apt_median"])),
        _num_gate("D9_human_apt_p95", dim_name, "mean_human_apt_p95", p9_st, apt_p95, p9_err, f"<= {gates_cfg['d9_max_human_apt_p95']}", lambda x: x <= float(gates_cfg["d9_max_human_apt_p95"])),
        _num_gate("D9_hldr", dim_name, "mean_high_leverage_decision_ratio", hl_st, hldr, hl_err, f">= {gates_cfg['d9_min_hldr']}", lambda x: x >= float(gates_cfg["d9_min_hldr"])),
    ]
    disp_summary = _round_display_floats(summary, 4) if summary.get("precision_mode") == "float64_unrounded" else summary
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": disp_summary, "gates": gates}
