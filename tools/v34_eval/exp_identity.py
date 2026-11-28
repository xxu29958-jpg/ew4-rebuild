"""Experience payload reconciliation and cross-snapshot campaign identity comparison."""
from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .common import (
    _attach_ledger_flags,
    _read_json_checked,
    _resolve_json_member_path,
    _sanitize_str,
    _strict_float,
    _strict_int,
    _unrounded_we,
)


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


def _is_nondecreasing_int_prefix(eff_a: Dict[str, Any], eff_b: Dict[str, Any], keys: Sequence[str]) -> bool:
    pairs: List[Tuple[int, int]] = []
    for k in keys:
        va, vb = eff_a.get(k), eff_b.get(k)
        if va is not None and vb is not None:
            ia, ib = _strict_int(va), _strict_int(vb)
            if ia is None or ib is None or ia < 0 or ib < 0:
                return False
            pairs.append((ia, ib))
    if not pairs:
        return False
    a_le_b = all(ia <= ib for ia, ib in pairs) and any(ia < ib for ia, ib in pairs)
    b_le_a = all(ib <= ia for ia, ib in pairs) and any(ib < ia for ia, ib in pairs)
    return a_le_b or b_le_a


def _is_cities_prefix(eff_a: Dict[str, Any], eff_b: Dict[str, Any], tol_id: float) -> bool:
    va_v, vb_v = eff_a.get("vienna_first_loss_round"), eff_b.get("vienna_first_loss_round")
    if va_v is not None and vb_v is not None and _strict_int(va_v) != _strict_int(vb_v):
        return False
    wa = _strict_int(eff_a.get("city_transfers_window")) if eff_a.get("city_transfers_window") is not None else None
    wb = _strict_int(eff_b.get("city_transfers_window")) if eff_b.get("city_transfers_window") is not None else None
    er_a, er_b = eff_a.get("early_mid_late_transfer_rates"), eff_b.get("early_mid_late_transfer_rates")
    if isinstance(er_a, dict) and isinstance(er_b, dict):
        ep_keys = ("early_r1_10", "mid_r11_25", "late_r26_plus")
        if all(k in er_a and k in er_b for k in ep_keys):
            sa = tuple(_strict_float(er_a[k]) for k in ep_keys)
            sb = tuple(_strict_float(er_b[k]) for k in ep_keys)
            if any(x is None or x < -tol_id for x in sa + sb):
                return False

            def _dir_ok(sh: Tuple[Any, ...], fl: Tuple[Any, ...], w_sh: Optional[int], w_fl: Optional[int]) -> bool:
                if w_sh is not None and w_fl is not None and w_sh > w_fl:
                    return False
                if not (sh[0] <= fl[0] + tol_id and sh[1] <= fl[1] + tol_id and sh[2] <= fl[2] + tol_id):
                    return False
                if not (
                    sh[0] < fl[0] - tol_id
                    or sh[1] < fl[1] - tol_id
                    or sh[2] < fl[2] - tol_id
                    or (w_sh is not None and w_fl is not None and w_sh < w_fl)
                ):
                    return False
                if sh[2] > tol_id:
                    return abs(sh[0] - fl[0]) <= tol_id and abs(sh[1] - fl[1]) <= tol_id
                if sh[1] > tol_id:
                    return abs(sh[0] - fl[0]) <= tol_id
                return True

            return _dir_ok(sa, sb, wa, wb) or _dir_ok(sb, sa, wb, wa)
    if wa is not None and wb is not None and wa != wb and min(wa, wb) >= 0:
        return True
    return False


def _shared_keys_equal(eff_a: Dict[str, Any], eff_b: Dict[str, Any], keys: Sequence[str], tol_id: float) -> bool:
    for k in keys:
        va, vb = eff_a.get(k), eff_b.get(k)
        if va is not None and vb is not None and not _exp_values_equal(va, vb, tol_id):
            return False
    return True


def _compare_exp_payload_identity(
    raw_a: Dict[str, Any],
    rec_a: Dict[str, Any],
    raw_b: Dict[str, Any],
    rec_b: Dict[str, Any],
) -> str:
    eff_a = _build_eff_exp_payload(raw_a, rec_a)
    eff_b = _build_eff_exp_payload(raw_b, rec_b)

    if eff_a.get("scenario") is not None and eff_b.get("scenario") is not None and eff_a["scenario"] != eff_b["scenario"]:
        return "DISTINCT"
    if eff_a.get("seat") is not None and eff_b.get("seat") is not None and _strict_int(eff_a["seat"]) != _strict_int(eff_b["seat"]):
        return "DISTINCT"

    tol_id = (
        1e-9
        if (raw_a.get("precision_mode") == "float64_unrounded" and raw_b.get("precision_mode") == "float64_unrounded")
        else 2e-4
    )

    pure_cmd_keys = (
        "tactical_schema",
        "tactical_entropy",
        "dead_tactic_rate",
        "tactical_class_counts",
        "tactical_appropriateness",
        "seat_tactical_entropy",
        "seat_dead_tactic_rate",
    )
    has_cmd = (
        (eff_a.get("tactical_class_counts") is not None and eff_b.get("tactical_class_counts") is not None)
        or (eff_a.get("tactical_entropy") is not None and eff_b.get("tactical_entropy") is not None)
    )
    if not has_cmd:
        cmd_rel = "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, pure_cmd_keys, tol_id):
        cmd_rel = "EQUAL"
    elif eff_a.get("tactical_schema") == eff_b.get("tactical_schema") and _is_strict_tactical_counts_subset(
        eff_a.get("tactical_class_counts"), eff_b.get("tactical_class_counts")
    ):
        cmd_rel = "PREFIX"
    else:
        return "DISTINCT"

    pure_rnd_keys = (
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
    )
    rnd_cnt_keys = (
        "seat_city_gains",
        "seat_city_losses",
        "seat_units_created",
        "seat_units_removed",
        "longest_rounds_without_city_loss",
    )
    has_rnd = (
        all(eff_a.get(rk) is not None and eff_b.get(rk) is not None for rk in ("final_cities", "final_gold", "final_industry", "final_food"))
        or (eff_a.get("swing_volatility") is not None and eff_b.get("swing_volatility") is not None)
    )
    if not has_rnd:
        rnd_rel = "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, pure_rnd_keys, tol_id):
        rnd_rel = "EQUAL"
    elif (
        (eff_a.get("initial_cities") is None or eff_b.get("initial_cities") is None or _strict_int(eff_a["initial_cities"]) == _strict_int(eff_b["initial_cities"]))
        and _is_nondecreasing_int_prefix(eff_a, eff_b, rnd_cnt_keys)
    ):
        rnd_rel = "PREFIX"
    else:
        return "DISTINCT"

    pr_a = _strict_int(eff_a["played_rounds"]) if eff_a.get("played_rounds") is not None else None
    pr_b = _strict_int(eff_b["played_rounds"]) if eff_b.get("played_rounds") is not None else None
    timing_both = pr_a is not None and pr_b is not None
    timing_equal = timing_both and pr_a == pr_b
    if timing_both and not timing_equal and cmd_rel != "EQUAL" and rnd_rel != "EQUAL":
        return "DISTINCT"

    pure_cit_keys = (
        "vienna_first_loss_round",
        "city_transfers_window",
        "early_mid_late_transfer_rates",
        "late_choke_ratio",
        "decisive_breakthrough_rate",
    )
    has_cit = (
        (eff_a.get("city_transfers_window") is not None and eff_b.get("city_transfers_window") is not None)
        or (eff_a.get("early_mid_late_transfer_rates") is not None and eff_b.get("early_mid_late_transfer_rates") is not None)
    )
    if not has_cit:
        cit_rel = "ABSENT"
    elif (not timing_both or timing_equal) and _shared_keys_equal(eff_a, eff_b, pure_cit_keys, tol_id):
        cit_rel = "EQUAL"
    elif (timing_both and not timing_equal and (cmd_rel == "EQUAL" or rnd_rel == "EQUAL")) or _is_cities_prefix(eff_a, eff_b, tol_id):
        cit_rel = "PREFIX"
    else:
        return "DISTINCT"

    if eff_a.get("opening_doctrine") is not None and eff_b.get("opening_doctrine") is not None:
        if eff_a["opening_doctrine"] != eff_b["opening_doctrine"]:
            return "DISTINCT"
    same_pr_avail = (eff_a.get("played_rounds") is None) == (eff_b.get("played_rounds") is None) and (not timing_both or timing_equal)
    tm_int_keys: List[str] = ["honors_count", "diplomatic_event_count"]
    if same_pr_avail:
        tm_int_keys.extend(["directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"])
    has_tm = same_pr_avail and all(
        eff_a.get(tk) is not None and eff_b.get(tk) is not None
        for tk in ("opening_doctrine", "directive_rounds", "reserve_assignment_rounds")
    )
    if _shared_keys_equal(eff_a, eff_b, tm_int_keys, tol_id):
        tm_rel = "EQUAL" if has_tm else "ABSENT"
    elif _is_nondecreasing_int_prefix(eff_a, eff_b, tm_int_keys):
        tm_rel = "PREFIX"
    else:
        return "DISTINCT"

    nar_cnt_keys = ("commander_career_arcs", "force_preserved_events", "veteran_regiment_lineages")
    nar_all_keys: List[str] = list(nar_cnt_keys) + ["causal_arc_continuity"]
    if cit_rel in ("EQUAL", "ABSENT") and rnd_rel in ("EQUAL", "ABSENT"):
        nar_all_keys.append("diplomatic_consequence_rate")
    has_nar = (
        (isinstance(eff_a.get("veteran_regiment_lineages"), (int, float)) and isinstance(eff_b.get("veteran_regiment_lineages"), (int, float)) and eff_a["veteran_regiment_lineages"] > 0 and eff_b["veteran_regiment_lineages"] > 0)
        or (isinstance(eff_a.get("commander_career_arcs"), (int, float)) and isinstance(eff_b.get("commander_career_arcs"), (int, float)) and eff_a["commander_career_arcs"] > 0 and eff_b["commander_career_arcs"] > 0)
        or (isinstance(eff_a.get("force_preserved_events"), (int, float)) and isinstance(eff_b.get("force_preserved_events"), (int, float)) and eff_a["force_preserved_events"] > 0 and eff_b["force_preserved_events"] > 0)
        or (eff_a.get("diplomatic_consequence_rate") is not None and eff_b.get("diplomatic_consequence_rate") is not None and cit_rel != "PREFIX" and rnd_rel != "PREFIX")
    )
    if _shared_keys_equal(eff_a, eff_b, nar_all_keys, tol_id):
        nar_rel = "EQUAL" if has_nar else "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, nar_cnt_keys, tol_id) and (cmd_rel == "EQUAL" or rnd_rel == "EQUAL"):
        nar_rel = "PREFIX"
    elif _is_nondecreasing_int_prefix(eff_a, eff_b, nar_cnt_keys) and (cmd_rel == "EQUAL" or rnd_rel == "EQUAL"):
        nar_rel = "PREFIX"
    else:
        return "DISTINCT"

    joint_keys: List[str] = []
    if rnd_rel == "EQUAL" and same_pr_avail:
        joint_keys.extend(["lead_changes_per_30r", "global_lead_changes_per_30r"])
    ew_a, ew_b = eff_a.get("eventual_winner_seat"), eff_b.get("eventual_winner_seat")
    both_complete_eg = timing_equal and cit_rel == "EQUAL" and cmd_rel == "EQUAL" and rnd_rel == "EQUAL"
    if both_complete_eg:
        joint_keys.extend(["eventual_winner_seat", "ludii_drama", "max_comeback_deficit"])
    elif rnd_rel == "EQUAL" and ew_a is not None and ew_b is not None and ew_a == ew_b:
        joint_keys.extend(["ludii_drama", "max_comeback_deficit"])
    if cmd_rel == "EQUAL" and rnd_rel == "EQUAL":
        joint_keys.append("first_seat_contact_round")
        if cit_rel == "EQUAL":
            joint_keys.append("first_effective_contact_round")
        if timing_equal:
            joint_keys.extend(["idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio", "human_apt_median", "human_apt_p95"])
    eff_schema = eff_a.get("tactical_schema") or eff_b.get("tactical_schema")
    if cmd_rel == "EQUAL" and (eff_schema == "wave4" or cit_rel == "EQUAL"):
        joint_keys.append("high_leverage_decision_ratio")
    del_src_a = rec_a.get("delegation_source") or raw_a.get("delegation_source")
    del_src_b = rec_b.get("delegation_source") or raw_b.get("delegation_source")
    if del_src_a is not None and del_src_a == del_src_b:
        if del_src_a == "commands_fallback" and cmd_rel == "EQUAL":
            joint_keys.append("delegation_offload_ratio")
        elif del_src_a == "theater_metrics" and tm_rel == "EQUAL" and same_pr_avail:
            joint_keys.append("delegation_offload_ratio")
    if not _shared_keys_equal(eff_a, eff_b, joint_keys, tol_id):
        return "DISTINCT"

    rels = (cmd_rel, rnd_rel, cit_rel, tm_rel, nar_rel)
    if "EQUAL" in rels:
        return "DUPLICATE"
    if "PREFIX" in rels:
        return "DISTINCT"
    return "AMBIGUOUS"
