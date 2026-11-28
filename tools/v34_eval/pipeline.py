"""Experience payload reconciliation, campaign identity comparison, and 9-Dim evaluation pipeline."""
from __future__ import annotations

from collections import defaultdict
from datetime import datetime, timezone
import os
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .audit_map_elites import eval_audit_map_elites
from .audits_and_report import eval_audit_calibration, eval_audit_fog, eval_audit_symmetry
from .common import (
    DEFAULT_V34_GATES,
    _attach_ledger_flags,
    _discover_observation_dirs,
    _first_existing,
    _folder_campaign_identity_eval,
    _is_excluded_output_tree,
    _load_or_compute_runs,
    _read_json,
    _read_json_checked,
    _resolve_json_member_path,
    _same_campaign_observation_eval,
    _sanitize_str,
    _strict_float,
    _strict_int,
    _unrounded_we,
)
from .dim1_to_4 import (
    eval_dim1_skill_trace,
    eval_dim2_tactical_diversity,
    eval_dim3_tension_drama,
    eval_dim4_war_pacing,
)
from .dim5_and_recovery_helpers import eval_dim5_agency
from .dim6_recovery import eval_dim6_counterplay_and_recovery
from .dim7_replayability import eval_dim7_replayability
from .dim8_to_9 import eval_dim8_emergent_narrative, eval_dim9_cognitive_load


_EXP_META_OR_TIMING_KEYS = frozenset({
    "observation_dir",
    "precision_mode",
    "delegation_source",
    "narrative_telemetry_present",
    "planning_p95_us_median",
    "planning_p95_us_max",
    "settle_p95_us_median",
    "round_elapsed_ms_median",
    "round_elapsed_ms_p95",
})

_EXP_SHARED_LEDGER_FILES = (
    "commands.tsv",
    "final.ew4save",
    "rounds.tsv",
    "theater-metrics.tsv",
    "cities.tsv",
    "merit-ledger.tsv",
    "unit-lineage.tsv",
)

_EXP_NARRATIVE_METRIC_KEYS = (
    "commander_career_arcs",
    "force_preserved_events",
    "causal_arc_continuity",
    "diplomatic_consequence_rate",
    "veteran_regiment_lineages",
)

_EXP_CMD_DEPENDENT_KEYS = frozenset({
    "tactical_schema",
    "tactical_entropy",
    "dead_tactic_rate",
    "tactical_class_counts",
    "tactical_appropriateness",
    "seat_tactical_entropy",
    "seat_dead_tactic_rate",
    "first_seat_contact_round",
    "first_effective_contact_round",
    "idle_non_prep_rounds",
    "idle_non_prep_ratio",
    "all_belligerent_idle_ratio",
    "human_apt_median",
    "human_apt_p95",
    "high_leverage_decision_ratio",
})


def _reconcile_experience_metrics_obj(
    obj: Dict[str, Any],
    label: str,
    we,
    default_seat: Optional[int] = None,
    json_path: Optional[Path] = None,
    research_root: Optional[Path] = None,
) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    if not ("delegation_source" in obj and "played_rounds" in obj):
        return obj, None
    if default_seat is not None and default_seat < 0:
        return None, f"{label}: invalid seat override {default_seat}"
    if "seat" in obj and obj["seat"] is not None:
        em_seat = _strict_int(obj["seat"])
        if em_seat is None or em_seat < 0:
            return None, f"{label}: invalid seat in experience_metrics"
        if default_seat is not None and em_seat != default_seat:
            return None, f"{label}: requested seat {default_seat} conflicts with experience_metrics seat {em_seat}"
    else:
        em_seat = default_seat
    is_unr_em = obj.get("precision_mode") == "float64_unrounded"
    obs_dir = obj.get("observation_dir")
    resolved_obs_p: Optional[Path] = (
        _resolve_json_member_path(obs_dir, json_path, research_root)
        if isinstance(obs_dir, str) and obs_dir.strip()
        else None
    )
    if we is not None and resolved_obs_p is not None and resolved_obs_p.is_dir():
        obs_p = resolved_obs_p
        has_exp_em = (obs_p / "experiment.tsv").is_file()
        has_r_em = (obs_p / "rounds.tsv").is_file()
        has_t_em = (obs_p / "timing.tsv").is_file()
        has_ci_em = (obs_p / "cities.tsv").is_file()
        has_cm_em = (obs_p / "commands.tsv").is_file()
        has_tm_em = (obs_p / "theater-metrics.tsv").is_file()
        has_mr_em = (obs_p / "merit-ledger.tsv").is_file()
        has_hn_em = (obs_p / "honors.tsv").is_file()
        has_dp_em = (obs_p / "diplomacy-events.tsv").is_file()
        has_ln_em = (obs_p / "unit-lineage.tsv").is_file()
        has_eg_em = (obs_p / "endgame.json").is_file() or (
            (obs_p / "final.ew4save").is_file()
            and (obs_p / "steps.txt").is_file()
            and has_t_em
            and has_r_em
            and has_ci_em
            and has_cm_em
        )
        has_all_sources = (
            has_exp_em
            and has_r_em
            and has_t_em
            and has_ci_em
            and has_cm_em
            and has_tm_em
        )
        if not has_all_sources and not is_unr_em:
            return None, f"{label}: legacy rounded experience_metrics export lacks float64_unrounded precision"
        try:
            with _unrounded_we(we):
                recomp = _attach_ledger_flags(dict(we.experience_metrics(obs_p, seat=em_seat)), obs_p)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            return None, f"{label}: {_sanitize_str(str(exc))}"

        def _field_source_available(key_name: str) -> bool:
            if key_name == "scenario":
                return recomp.get("scenario") is not None
            if key_name == "seat":
                return has_exp_em or has_tm_em or has_cm_em
            if key_name in (
                "played_rounds",
                "planning_p95_us_median",
                "planning_p95_us_max",
                "settle_p95_us_median",
                "round_elapsed_ms_median",
                "round_elapsed_ms_p95",
            ):
                return has_t_em
            if key_name == "vienna_first_loss_round":
                return has_ci_em and (recomp.get("scenario") is not None)
            if key_name in (
                "city_transfers_window",
                "early_mid_late_transfer_rates",
                "late_choke_ratio",
                "decisive_breakthrough_rate",
            ):
                return has_ci_em and has_t_em
            if key_name in (
                "tactical_schema",
                "tactical_entropy",
                "dead_tactic_rate",
                "tactical_class_counts",
                "tactical_appropriateness",
                "seat_tactical_entropy",
                "seat_dead_tactic_rate",
            ):
                return has_cm_em
            if key_name == "high_leverage_decision_ratio":
                is_w4_hl = (obj.get("tactical_schema") == "wave4") or (recomp.get("tactical_schema") == "wave4")
                return has_cm_em if is_w4_hl else (has_cm_em and has_ci_em)
            if key_name in (
                "initial_cities",
                "final_cities",
                "seat_city_gains",
                "seat_city_losses",
                "seat_units_created",
                "seat_units_removed",
                "final_gold",
                "final_industry",
                "final_food",
                "longest_rounds_without_city_loss",
                "cityless_countries_count",
                "swing_volatility",
                "surge_territorial_coupling",
            ):
                return has_r_em
            if key_name in ("lead_changes_per_30r", "global_lead_changes_per_30r"):
                return has_r_em and has_t_em
            if key_name in ("eventual_winner_seat", "ludii_drama", "max_comeback_deficit"):
                return has_r_em and (has_eg_em or obj.get("eventual_winner_seat") != em_seat)
            if key_name == "first_seat_contact_round":
                return has_r_em and has_cm_em
            if key_name == "first_effective_contact_round":
                return has_r_em and has_cm_em and has_ci_em
            if key_name in (
                "idle_non_prep_rounds",
                "idle_non_prep_ratio",
                "all_belligerent_idle_ratio",
                "human_apt_median",
                "human_apt_p95",
            ):
                return has_r_em and has_cm_em and has_t_em
            if key_name in ("opening_doctrine", "honors_count", "diplomatic_event_count"):
                return has_tm_em
            if key_name in ("directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"):
                return has_tm_em and (has_t_em or has_r_em)
            if key_name in ("delegation_source", "delegation_offload_ratio"):
                if obj.get("delegation_source") == "theater_metrics":
                    return has_tm_em and (has_t_em or has_r_em)
                return (recomp.get("delegation_source") == "theater_metrics") or has_cm_em
            if key_name == "narrative_telemetry_present":
                return (has_mr_em and has_hn_em and has_dp_em and has_ln_em) or (
                    bool(recomp.get("narrative_telemetry_present")) == bool(obj.get("narrative_telemetry_present"))
                )
            if key_name in ("commander_career_arcs", "force_preserved_events"):
                return has_mr_em
            if key_name == "causal_arc_continuity":
                return has_mr_em and has_hn_em
            if key_name == "diplomatic_consequence_rate":
                return has_dp_em and has_ci_em and has_r_em
            if key_name == "veteran_regiment_lineages":
                return has_ln_em
            return has_all_sources

        tol_em = 1e-9 if is_unr_em else 2e-4
        for k_em, v_reb in recomp.items():
            if k_em.startswith("_") or k_em in ("observation_dir", "precision_mode") or k_em not in obj:
                continue
            if not _field_source_available(k_em):
                continue
            v_sub = obj[k_em]
            if v_reb is None:
                if v_sub is not None:
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
            elif isinstance(v_reb, (bool, str)):
                if v_sub != v_reb:
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
            elif isinstance(v_reb, int):
                if _strict_int(v_sub) != v_reb:
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
            elif isinstance(v_reb, float):
                sv_f = _strict_float(v_sub)
                cmp_em = v_reb if is_unr_em else round(v_reb, 4)
                if sv_f is None or abs(sv_f - cmp_em) > tol_em:
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
            elif isinstance(v_reb, dict):
                if not isinstance(v_sub, dict) or set(v_sub.keys()) != set(v_reb.keys()):
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
                for sk_em, sv_reb in v_reb.items():
                    sv_sub = v_sub[sk_em]
                    if sv_reb is None:
                        if sv_sub is not None:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, (bool, str)):
                        if sv_sub != sv_reb:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, int):
                        if _strict_int(sv_sub) != sv_reb:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, float):
                        ssf = _strict_float(sv_sub)
                        scmp = sv_reb if is_unr_em else round(sv_reb, 4)
                        if ssf is None or abs(ssf - scmp) > tol_em:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
        return recomp, None
    if not is_unr_em:
        return None, f"{label}: legacy rounded experience_metrics export lacks float64_unrounded precision"
    if resolved_obs_p is not None and str(resolved_obs_p) != obs_dir:
        return dict(obj, observation_dir=str(resolved_obs_p)), None
    return obj, None


def _read_optional_dim_dict(
    path: Optional[Path],
    label: str,
    we=None,
    default_seat: Optional[int] = None,
    research_root: Optional[Path] = None,
) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    found, obj, err = _read_json_checked(path)
    if not found:
        return None, None
    if err is not None or not isinstance(obj, dict):
        return None, f"{label}: {err or 'malformed JSON root'}"
    return _reconcile_experience_metrics_obj(
        obj, label, we, default_seat=default_seat, json_path=path, research_root=research_root
    )


def _exp_values_equal(va: Any, vb: Any, tol_f: float) -> bool:
    if isinstance(va, bool) or isinstance(vb, bool):
        return type(va) is type(vb) and va == vb
    if isinstance(va, (int, float)) and isinstance(vb, (int, float)):
        fa, fb = _strict_float(va), _strict_float(vb)
        if fa is None or fb is None:
            return False
        return abs(fa - fb) <= tol_f
    if isinstance(va, dict) and isinstance(vb, dict):
        if set(va.keys()) != set(vb.keys()):
            return False
        return all(_exp_values_equal(va[sk], vb[sk], tol_f) for sk in va)
    if isinstance(va, list) and isinstance(vb, list):
        if len(va) != len(vb):
            return False
        return all(_exp_values_equal(xa, xb, tol_f) for xa, xb in zip(va, vb))
    return va == vb


def _build_eff_exp_payload(raw: Dict[str, Any], rec: Dict[str, Any]) -> Dict[str, Any]:
    eff = {
        k: (rec.get(k) if rec.get(k) is not None else raw.get(k))
        for k in (set(raw.keys()) | set(rec.keys()))
        if not str(k).startswith("_") and k not in _EXP_META_OR_TIMING_KEYS
    }
    nar_pres = (
        rec.get("narrative_telemetry_present")
        if rec.get("narrative_telemetry_present") is not None
        else raw.get("narrative_telemetry_present")
    )
    if nar_pres is False:
        for nk in _EXP_NARRATIVE_METRIC_KEYS:
            eff[nk] = None
    if eff.get("tactical_schema") is None:
        eff["tactical_appropriateness"] = None
    return eff


def _is_strict_tactical_counts_subset(tcc_a: Any, tcc_b: Any) -> bool:
    if not (isinstance(tcc_a, dict) and isinstance(tcc_b, dict)):
        return False
    if not tcc_a or set(tcc_a.keys()) != set(tcc_b.keys()):
        return False
    vals_a: Dict[str, int] = {}
    vals_b: Dict[str, int] = {}
    for k in tcc_a:
        ia, ib = _strict_int(tcc_a[k]), _strict_int(tcc_b[k])
        if ia is None or ib is None or ia < 0 or ib < 0:
            return False
        vals_a[k] = ia
        vals_b[k] = ib
    sum_a = sum(vals_a.values())
    sum_b = sum(vals_b.values())
    if sum_a == sum_b or min(sum_a, sum_b) <= 0:
        return False
    if sum_a < sum_b:
        return all(vals_a[k] <= vals_b[k] for k in vals_a)
    return all(vals_b[k] <= vals_a[k] for k in vals_a)


def _compare_exp_payload_identity(
    raw_a: Dict[str, Any],
    rec_a: Dict[str, Any],
    raw_b: Dict[str, Any],
    rec_b: Dict[str, Any],
) -> str:
    eff_a = _build_eff_exp_payload(raw_a, rec_a)
    eff_b = _build_eff_exp_payload(raw_b, rec_b)

    del_src_a = rec_a.get("delegation_source") or raw_a.get("delegation_source")
    del_src_b = rec_b.get("delegation_source") or raw_b.get("delegation_source")
    if not (del_src_a is not None and del_src_a == del_src_b):
        eff_a["delegation_offload_ratio"] = None
        eff_b["delegation_offload_ratio"] = None

    if (eff_a.get("played_rounds") is None) != (eff_b.get("played_rounds") is None):
        for rk_p in (
            "directive_rounds",
            "reserve_assignment_rounds",
            "support_grant_rounds",
            "lead_changes_per_30r",
            "global_lead_changes_per_30r",
        ):
            eff_a[rk_p] = None
            eff_b[rk_p] = None

    ew_a = eff_a.get("eventual_winner_seat")
    ew_b = eff_b.get("eventual_winner_seat")
    both_complete_eg = (
        eff_a.get("played_rounds") is not None
        and eff_b.get("played_rounds") is not None
        and eff_a.get("city_transfers_window") is not None
        and eff_b.get("city_transfers_window") is not None
        and eff_a.get("tactical_schema") is not None
        and eff_b.get("tactical_schema") is not None
    )
    if not both_complete_eg and ew_a != ew_b:
        eff_a["eventual_winner_seat"] = None
        eff_b["eventual_winner_seat"] = None
        ew_a = ew_b = None
    if not (ew_a is not None and ew_b is not None and ew_a == ew_b):
        eff_a["ludii_drama"] = None
        eff_b["ludii_drama"] = None
        eff_a["max_comeback_deficit"] = None
        eff_b["max_comeback_deficit"] = None

    eff_schema = eff_a.get("tactical_schema") or eff_b.get("tactical_schema")
    if eff_schema != "wave4" and not (
        eff_a.get("city_transfers_window") is not None and eff_b.get("city_transfers_window") is not None
    ):
        eff_a["high_leverage_decision_ratio"] = None
        eff_b["high_leverage_decision_ratio"] = None

    tol_id = (
        1e-9
        if (raw_a.get("precision_mode") == "float64_unrounded" and raw_b.get("precision_mode") == "float64_unrounded")
        else 2e-4
    )
    cmd_keys = set(_EXP_CMD_DEPENDENT_KEYS)
    if del_src_a == "commands_fallback" or del_src_b == "commands_fallback":
        cmd_keys.add("delegation_offload_ratio")

    shared_keys = set(eff_a.keys()) & set(eff_b.keys())
    for k_sh in shared_keys - cmd_keys:
        va, vb = eff_a.get(k_sh), eff_b.get(k_sh)
        if va is not None and vb is not None and not _exp_values_equal(va, vb, tol_id):
            return "DISTINCT"

    has_cmd_wit = (
        (eff_a.get("tactical_class_counts") is not None and eff_b.get("tactical_class_counts") is not None)
        or (eff_a.get("tactical_entropy") is not None and eff_b.get("tactical_entropy") is not None)
    )
    has_rnd_wit = (
        all(
            eff_a.get(rk) is not None and eff_b.get(rk) is not None
            for rk in ("final_cities", "final_gold", "final_industry", "final_food")
        )
        or (eff_a.get("swing_volatility") is not None and eff_b.get("swing_volatility") is not None)
    )
    has_cit_wit = (
        (eff_a.get("city_transfers_window") is not None and eff_b.get("city_transfers_window") is not None)
        or (eff_a.get("early_mid_late_transfer_rates") is not None and eff_b.get("early_mid_late_transfer_rates") is not None)
    )
    has_tm_wit = all(
        eff_a.get(tk) is not None and eff_b.get(tk) is not None
        for tk in ("opening_doctrine", "directive_rounds", "reserve_assignment_rounds")
    )
    has_nar_wit = (
        (
            isinstance(eff_a.get("veteran_regiment_lineages"), (int, float))
            and isinstance(eff_b.get("veteran_regiment_lineages"), (int, float))
            and eff_a["veteran_regiment_lineages"] > 0
            and eff_b["veteran_regiment_lineages"] > 0
        )
        or (
            isinstance(eff_a.get("commander_career_arcs"), (int, float))
            and isinstance(eff_b.get("commander_career_arcs"), (int, float))
            and eff_a["commander_career_arcs"] > 0
            and eff_b["commander_career_arcs"] > 0
        )
        or (
            isinstance(eff_a.get("force_preserved_events"), (int, float))
            and isinstance(eff_b.get("force_preserved_events"), (int, float))
            and eff_a["force_preserved_events"] > 0
            and eff_b["force_preserved_events"] > 0
        )
        or (
            eff_a.get("diplomatic_consequence_rate") is not None
            and eff_b.get("diplomatic_consequence_rate") is not None
        )
    )

    cmd_disagrees = any(
        eff_a.get(k_c) is not None
        and eff_b.get(k_c) is not None
        and not _exp_values_equal(eff_a.get(k_c), eff_b.get(k_c), tol_id)
        for k_c in (shared_keys & cmd_keys)
    )
    if cmd_disagrees:
        if (
            (has_rnd_wit or has_cit_wit or has_tm_wit or has_nar_wit)
            and eff_a.get("tactical_schema") == eff_b.get("tactical_schema")
            and _is_strict_tactical_counts_subset(
                eff_a.get("tactical_class_counts"), eff_b.get("tactical_class_counts")
            )
        ):
            return "DUPLICATE"
        return "DISTINCT"

    if has_cmd_wit or has_rnd_wit or has_cit_wit or has_tm_wit or has_nar_wit:
        return "DUPLICATE"
    return "AMBIGUOUS"


def evaluate_all(
    we,
    *,
    research_root: Optional[Path] = None,
    skill_trace_path: Optional[Path] = None,
    tactical_path: Optional[Path] = None,
    tension_path: Optional[Path] = None,
    longgame_dir: Optional[Path] = None,
    war_pacing_path: Optional[Path] = None,
    agency_path: Optional[Path] = None,
    alpha_rank_path: Optional[Path] = None,
    metagame_9power_path: Optional[Path] = None,
    blunder_recovery_path: Optional[Path] = None,
    replayability_source: Optional[Path] = None,
    narrative_path: Optional[Path] = None,
    cognitive_path: Optional[Path] = None,
    fog_audit_path: Optional[Path] = None,
    symmetry_audit_path: Optional[Path] = None,
    calibration_path: Optional[Path] = None,
    map_elites_source: Optional[Path] = None,
    seat: Optional[int] = None,
    gates_override: Optional[Dict[str, Any]] = None,
    output_dir: Optional[Path] = None,
) -> Dict[str, Any]:
    gates_cfg = dict(DEFAULT_V34_GATES)
    if gates_override:
        gates_cfg.update(gates_override)

    explicit_tactical = tactical_path is not None
    explicit_tension = tension_path is not None
    explicit_war_pacing = war_pacing_path is not None
    explicit_narrative = narrative_path is not None
    explicit_cognitive = cognitive_path is not None
    explicit_longgame = longgame_dir is not None

    skill_trace_path = skill_trace_path or _first_existing(research_root, [
        "skill-trace/manifest.json", "skill_trace_5tier_6seed/skill_trace_manifest.json", "skill_trace_manifest.json",
        "skill_trace.json", "skill-trace/skill_trace_summary.json", "skill-trace/skill_trace.json",
    ], exclude_dir=output_dir)
    if longgame_dir is None and research_root is not None:
        for lg_cand_rel in ("longgame-global-120r", "prussia_r121_resume_10r", "war-pacing", "longgame"):
            lg_cand = research_root / lg_cand_rel
            if lg_cand.is_dir() and not _is_excluded_output_tree(lg_cand, output_dir) and (
                bool(_discover_observation_dirs(lg_cand, exclude_dir=output_dir))
                or (lg_cand_rel != "war-pacing" and not any(lg_cand.iterdir()))
            ):
                longgame_dir = lg_cand
                break
    agency_path = agency_path or _first_existing(research_root, [
        "counterfactual_agency.tsv", "agency_combined.tsv",
        "counterfactual-agency/counterfactual_agency.tsv", "counterfactual-agency/results.tsv",
        "agency_summary.json", "counterfactual-agency/agency_summary.json",
    ], exclude_dir=output_dir)
    alpha_rank_path = alpha_rank_path or _first_existing(research_root, [
        "doctrine_alpha_rank_report.json", "alpha_rank_v34_normalized.json", "alpha-rank/doctrine_alpha_rank_report.json", "alpha_rank_report.json",
    ], exclude_dir=output_dir)
    metagame_9power_path = metagame_9power_path or _first_existing(research_root, [
        "metagame_9power_report.json", "alpha-rank/metagame_9power_report.json", "metagame-9power/metagame_9power_report.json",
    ], exclude_dir=output_dir)
    blunder_recovery_path = blunder_recovery_path or _first_existing(research_root, [
        "blunder-recovery/manifest.json", "blunder_recovery/blunder_manifest.json", "blunder_manifest.json",
        "blunder_recovery.json", "blunder-recovery/blunder_recovery.json",
    ], exclude_dir=output_dir)
    if replayability_source is None and research_root is not None:
        for rep_cand_rel in ("replayability", "replayability_10seed_36r", "historical-dice-survival"):
            rep_cand = research_root / rep_cand_rel
            if rep_cand.is_dir() and not _is_excluded_output_tree(rep_cand, output_dir) and len(_discover_observation_dirs(rep_cand, exclude_dir=output_dir)) >= 2:
                replayability_source = rep_cand
                break
        if replayability_source is None:
            replayability_source = _first_existing(research_root, [
                "replayability_summary.json", "replayability.json",
                "replayability", "replayability_10seed_36r", "historical-dice-survival",
            ], exclude_dir=output_dir)
    fog_audit_path = fog_audit_path or _first_existing(research_root, [
        "fog-audit/summary.json", "fog_audit_summary.json", "fog_audit.json",
    ], exclude_dir=output_dir)
    symmetry_audit_path = symmetry_audit_path or _first_existing(research_root, [
        "symmetry-audit/summary.json", "symmetry_audit_summary.json", "symmetry_audit.json",
    ], exclude_dir=output_dir)
    calibration_path = calibration_path or _first_existing(research_root, [
        "calibration/calibration_report.json", "calibration_report.json",
    ], exclude_dir=output_dir)
    map_elites_source = map_elites_source or _first_existing(research_root, [
        "map-elites", "map_elites", "map_elites_summary.json",
    ], exclude_dir=output_dir)

    dim7_res = eval_dim7_replayability(
        we, replayability_source, gates_cfg, seat, output_dir=output_dir, research_root=research_root
    )
    d7_m = dim7_res.get("metrics") or {}
    verified_rep_ok = (
        d7_m.get("cohort_valid") is not False
        and d7_m.get("seat") is not None
        and not all(g["status"] == "FAIL" and g["observed"] is None for g in dim7_res["gates"])
    )
    verified_rep_seat = _strict_int(d7_m.get("seat")) if verified_rep_ok else None

    obs_cache: Dict[Tuple[Path, Optional[int]], Dict[str, Any]] = {}
    rep_dir_obs = _discover_observation_dirs(replayability_source, exclude_dir=output_dir) if (replayability_source and replayability_source.is_dir()) else []
    lg_obs_dirs = _discover_observation_dirs(longgame_dir, exclude_dir=output_dir) if (longgame_dir and longgame_dir.is_dir()) else []

    rep_ser_file: Optional[Path] = None
    if replayability_source is not None:
        if replayability_source.is_file() or replayability_source.suffix.lower() == ".json":
            rep_ser_file = replayability_source
        elif replayability_source.is_dir() and not rep_dir_obs:
            rep_ser_file = _first_existing(replayability_source, ["replayability_summary.json", "replayability.json"], exclude_dir=output_dir)
    rep_is_serialized = rep_ser_file is not None

    rep_case_dirs_declared = isinstance(d7_m.get("case_dirs"), list) and len(d7_m["case_dirs"]) > 0
    if rep_is_serialized and not rep_case_dirs_declared and rep_ser_file is not None:
        rep_raw_chk = _read_json(rep_ser_file)
        if isinstance(rep_raw_chk, dict):
            inner_rep = rep_raw_chk.get("replayability") if isinstance(rep_raw_chk.get("replayability"), dict) else rep_raw_chk
            if isinstance(inner_rep, dict) and "case_dirs" in inner_rep:
                rep_case_dirs_declared = True

    rep_obs_dirs: List[Path] = list(rep_dir_obs)
    if rep_is_serialized and verified_rep_ok and isinstance(d7_m.get("case_dirs"), list) and d7_m["case_dirs"]:
        ser_c_paths = [
            _resolve_json_member_path(p, rep_ser_file, research_root)
            for p in d7_m["case_dirs"]
            if isinstance(p, str) and p.strip()
        ]
        if len(ser_c_paths) == len(d7_m["case_dirs"]) and all(p.is_dir() for p in ser_c_paths):
            rep_obs_dirs = ser_c_paths

    rep_native_declared = bool(replayability_source is not None and not rep_is_serialized)
    rep_obs_declared = bool(rep_native_declared or rep_case_dirs_declared)
    lg_stream_declared = bool(explicit_longgame or longgame_dir is not None)

    rep_fids = [_folder_campaign_identity_eval(we, d) for d in rep_obs_dirs]
    rep_known_seats = {int(fid["hint_seat"]) for fid in rep_fids if fid.get("hint_seat") is not None}
    effective_rep_seats = set(rep_known_seats)
    if verified_rep_seat is not None:
        effective_rep_seats.add(int(verified_rep_seat))
    lg_fids = [_folder_campaign_identity_eval(we, d) for d in lg_obs_dirs]
    lg_known_seats = {int(fid["hint_seat"]) for fid in lg_fids if fid.get("hint_seat") is not None}

    if seat is None:
        lg_seat_override: Optional[int] = None
    elif int(seat) < 0 or not effective_rep_seats or len(effective_rep_seats) != 1 or int(seat) not in effective_rep_seats:
        lg_seat_override = seat
    elif not lg_known_seats or lg_known_seats == effective_rep_seats:
        lg_seat_override = seat
    else:
        lg_seat_override = None

    rep_seat_override = seat if seat is not None else (verified_rep_seat if rep_is_serialized else None)
    rep_runs, _ = _load_or_compute_runs(we, rep_obs_dirs, obs_cache, seat_override=rep_seat_override, require_replayability_cohort=True)
    lg_runs, lg_err = _load_or_compute_runs(we, lg_obs_dirs, obs_cache, seat_override=lg_seat_override, require_replayability_cohort=False)

    rep_obs_failed = bool(rep_obs_declared and not rep_runs)
    lg_obs_failed = bool(lg_stream_declared and not lg_runs)

    all_runs: List[Dict[str, Any]] = []
    if not rep_obs_failed and not lg_obs_failed:
        seen_all_paths: set[str] = set()
        seen_all_by_seat: Dict[int, List[Path]] = defaultdict(list)
        for r_item in list(rep_runs) + list(lg_runs):
            dp_raw = str(r_item.get("_dir_path") or r_item.get("observation_dir") or "")
            dp_s = os.path.normcase(os.path.abspath(dp_raw)) if dp_raw else ""
            if dp_s and dp_s in seen_all_paths:
                continue
            r_seat = _strict_int(r_item.get("seat"))
            s_key = r_seat if r_seat is not None else 0
            cur_p_all = Path(dp_raw) if dp_raw else None
            if cur_p_all is not None and cur_p_all.is_dir():
                if any(_same_campaign_observation_eval(we, prev_p, cur_p_all) for prev_p in seen_all_by_seat[s_key]):
                    continue
                seen_all_by_seat[s_key].append(cur_p_all)
            if dp_s:
                seen_all_paths.add(dp_s)
            all_runs.append(r_item)

    pacing_runs = lg_runs if lg_stream_declared else rep_runs
    ensemble_runs = rep_runs if rep_obs_declared else all_runs

    has_declared_obs_dirs = bool(rep_obs_declared or lg_stream_declared)
    if not explicit_tactical and not all_runs and not has_declared_obs_dirs:
        tactical_path = _first_existing(research_root, ["tactical_diversity.json", "tactical-diversity/summary.json"], exclude_dir=output_dir)
    if not explicit_tension and not ensemble_runs and not has_declared_obs_dirs:
        tension_path = _first_existing(research_root, ["tension_drama.json", "tension-drama/summary.json"], exclude_dir=output_dir)
    if not explicit_war_pacing and not pacing_runs and not has_declared_obs_dirs:
        war_pacing_path = _first_existing(research_root, ["war_pacing.json", "war-pacing/summary.json"], exclude_dir=output_dir)
    if not explicit_narrative and not all_runs and not has_declared_obs_dirs:
        narrative_path = _first_existing(research_root, ["emergent_narrative.json", "emergent-narrative/summary.json"], exclude_dir=output_dir)
    if not explicit_cognitive and not ensemble_runs and not has_declared_obs_dirs:
        cognitive_path = _first_existing(research_root, ["cognitive_load.json", "cognitive-load/summary.json"], exclude_dir=output_dir)

    tac_json, tac_err = _read_optional_dim_dict(tactical_path, "tactical", we=we, default_seat=seat, research_root=research_root)
    ten_json, ten_err = _read_optional_dim_dict(tension_path, "tension", we=we, default_seat=seat, research_root=research_root)
    pac_json, pac_err = _read_optional_dim_dict(war_pacing_path, "war_pacing", we=we, default_seat=seat, research_root=research_root)
    nar_json, nar_err = _read_optional_dim_dict(narrative_path, "narrative", we=we, default_seat=seat, research_root=research_root)
    cog_json, cog_err = _read_optional_dim_dict(cognitive_path, "cognitive", we=we, default_seat=seat, research_root=research_root)

    if lg_err is not None:
        if not explicit_tactical and tac_err is None:
            tac_err = f"tactical: {lg_err}"
        if not explicit_war_pacing and pac_err is None:
            pac_err = f"war_pacing: {lg_err}"
        if not explicit_narrative and nar_err is None:
            nar_err = f"narrative: {lg_err}"
        if (not rep_obs_declared or rep_obs_failed) and not explicit_tension and ten_err is None:
            ten_err = f"tension: {lg_err}"
        if (not rep_obs_declared or rep_obs_failed) and not explicit_cognitive and cog_err is None:
            cog_err = f"cognitive: {lg_err}"

    def _unpack_exp_runs(
        d_json: Optional[Dict[str, Any]],
        fallback_runs: Sequence[Dict[str, Any]],
        d_err: Optional[str],
        label: str,
        json_path: Optional[Path] = None,
    ) -> Tuple[Optional[Dict[str, Any]], Sequence[Dict[str, Any]], Optional[str]]:
        if d_err is not None or d_json is None or "experience_runs" not in d_json:
            return d_json, fallback_runs, d_err
        er = d_json["experience_runs"]
        if not isinstance(er, list) or not er or not all(isinstance(x, dict) for x in er):
            return None, fallback_runs, f"{label}: malformed experience_runs list"
        if seat is not None and seat < 0:
            return None, fallback_runs, f"{label}: invalid CLI --seat override {seat}"
        outer_decl_em_seat: Optional[int] = None
        if "seat" in d_json and d_json["seat"] is not None:
            oes = _strict_int(d_json["seat"])
            if oes is None or oes < 0:
                return None, fallback_runs, f"{label}: invalid outer seat in experience_runs"
            outer_decl_em_seat = oes
        unpacked: List[Dict[str, Any]] = []
        seen_em_keys: set[Tuple[str, int]] = set()
        seen_items_by_seat: Dict[int, List[Tuple[Optional[Path], bool, Dict[str, Any], Dict[str, Any]]]] = defaultdict(list)
        ambiguous_dup = False
        for item in er:
            if "seat" in item and item["seat"] is not None:
                item_decl_s = _strict_int(item["seat"])
                if item_decl_s is None or item_decl_s < 0:
                    return None, fallback_runs, f"{label}: invalid seat in experience_metrics"
            else:
                item_decl_s = outer_decl_em_seat
            if seat is not None and item_decl_s is not None and item_decl_s != seat:
                return None, fallback_runs, f"{label}: CLI --seat {seat} conflicts with experience_runs seat {item_decl_s}"
            eff_item_seat = seat if seat is not None else item_decl_s
            rec_item, rec_err = _reconcile_experience_metrics_obj(
                item, label, we, default_seat=eff_item_seat, json_path=json_path, research_root=research_root
            )
            if rec_err is not None or rec_item is None:
                return None, fallback_runs, rec_err or f"{label}: invalid experience_runs item"
            obs_d = rec_item.get("observation_dir")
            s_em = _strict_int(rec_item.get("seat"))
            seat_val = s_em if s_em is not None else 0
            cur_obs_p: Optional[Path] = None
            cur_on_disk = False
            if isinstance(obs_d, str) and obs_d.strip():
                em_key = (os.path.normcase(os.path.abspath(obs_d)), seat_val)
                if em_key in seen_em_keys:
                    return None, fallback_runs, f"{label}: duplicate (observation_dir, seat) in experience_runs"
                seen_em_keys.add(em_key)
                cur_obs_p = Path(obs_d)
                cur_on_disk = cur_obs_p.is_dir()
            for prev_p, prev_on_disk, prev_raw, prev_rec in seen_items_by_seat[seat_val]:
                if (
                    prev_on_disk
                    and cur_on_disk
                    and prev_p is not None
                    and cur_obs_p is not None
                    and any((prev_p / fn).is_file() and (cur_obs_p / fn).is_file() for fn in _EXP_SHARED_LEDGER_FILES)
                ):
                    if _same_campaign_observation_eval(we, prev_p, cur_obs_p):
                        return None, fallback_runs, f"{label}: duplicate campaign observation in experience_runs"
                else:
                    id_cmp = _compare_exp_payload_identity(prev_raw, prev_rec, item, rec_item)
                    if id_cmp == "DUPLICATE":
                        return None, fallback_runs, f"{label}: duplicate campaign observation in experience_runs"
                    if id_cmp == "AMBIGUOUS":
                        ambiguous_dup = True
            seen_items_by_seat[seat_val].append((cur_obs_p, cur_on_disk, item, rec_item))
            unpacked.append(rec_item)
        if ambiguous_dup:
            return None, [], None
        return None, unpacked, None

    tac_json, tac_runs, tac_err = _unpack_exp_runs(tac_json, all_runs, tac_err, "tactical", json_path=tactical_path)
    ten_json, ten_runs, ten_err = _unpack_exp_runs(ten_json, ensemble_runs, ten_err, "tension", json_path=tension_path)
    pac_json, pac_runs, pac_err = _unpack_exp_runs(pac_json, pacing_runs, pac_err, "war_pacing", json_path=war_pacing_path)
    nar_json, nar_runs, nar_err = _unpack_exp_runs(nar_json, all_runs, nar_err, "narrative", json_path=narrative_path)
    cog_json, cog_runs, cog_err = _unpack_exp_runs(cog_json, ensemble_runs, cog_err, "cognitive", json_path=cognitive_path)

    dimensions = [
        eval_dim1_skill_trace(we, skill_trace_path, gates_cfg, seat, research_root=research_root),
        eval_dim2_tactical_diversity(tac_json, tac_runs, gates_cfg, json_error=tac_err),
        eval_dim3_tension_drama(ten_json, ten_runs, gates_cfg, json_error=ten_err),
        eval_dim4_war_pacing(pac_json, pac_runs, gates_cfg, json_error=pac_err),
        eval_dim5_agency(we, agency_path, gates_cfg, research_root=research_root),
        eval_dim6_counterplay_and_recovery(
            we, alpha_rank_path, metagame_9power_path, blunder_recovery_path, gates_cfg, seat, research_root=research_root
        ),
        dim7_res,
        eval_dim8_emergent_narrative(nar_json, nar_runs, gates_cfg, json_error=nar_err),
        eval_dim9_cognitive_load(cog_json, cog_runs, gates_cfg, json_error=cog_err),
    ]
    audits = [
        eval_audit_fog(fog_audit_path, gates_cfg),
        eval_audit_symmetry(symmetry_audit_path, gates_cfg),
        eval_audit_calibration(calibration_path, gates_cfg),
        eval_audit_map_elites(map_elites_source, gates_cfg),
    ]

    all_blocks = dimensions + audits
    all_gates = [g for blk in all_blocks for g in blk["gates"]]
    n_pass = sum(1 for g in all_gates if g["status"] == "PASS")
    n_fail = sum(1 for g in all_gates if g["status"] == "FAIL")
    n_pend = sum(1 for g in all_gates if g["status"] == "PENDING")

    if n_fail > 0:
        verdict = "GATES_FAILED"
    elif n_pend > 0:
        verdict = "INCOMPLETE_PENDING_WAVE5"
    else:
        verdict = "ALL_GATES_PASS"

    return {
        "schema": "ew4_v34_9dim_gameplay_eval_v1",
        "generated_at_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "research_root": str(research_root) if research_root else None,
        "overall_verdict": verdict,
        "gate_counts": {
            "total": len(all_gates),
            "pass": n_pass,
            "fail": n_fail,
            "pending": n_pend,
        },
        "gates_config": gates_cfg,
        "gameplay_dimensions": dimensions,
        "technical_audits": audits,
        "all_gates": all_gates,
    }
