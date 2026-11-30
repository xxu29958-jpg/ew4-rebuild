"""Technical Audits A/B/C and Markdown + JSON report writers."""
from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .common import (
    _case_bool_flag,
    _case_int,
    _fmt_int_safe,
    _gate,
    _read_json_checked,
    _rollup_status,
    _safe_str_val,
    _sanitize_json_value,
    _sanitize_str,
    _strict_float,
    _strict_int,
)


def eval_audit_fog(fog_path: Optional[Path], gates_cfg: Dict[str, Any]) -> Dict[str, Any]:
    name = "Audit A: 4-Layer Fog-of-War Zero-Leakage"
    found, raw_obj, read_err = _read_json_checked(fog_path)
    if not found:
        gates = [
            _gate("AuditA_fog_zero_leak", name, "leakage_incidents", None, f"<= {gates_cfg['audit_a_max_leakage']}", None),
            _gate("AuditA_fog_all_cases", name, "passed_cases/total_cases", None, "100% pass (total > 0)", None),
        ]
        return {"dimension": name, "status": "PENDING", "metrics": {}, "gates": gates}
    if read_err is not None or not isinstance(raw_obj, dict):
        reason = read_err or f"malformed JSON root (expected object, got {type(raw_obj).__name__})"
        gates = [
            _gate("AuditA_fog_zero_leak", name, "leakage_incidents", None, f"<= {gates_cfg['audit_a_max_leakage']}", False, reason),
            _gate("AuditA_fog_all_cases", name, "passed_cases/total_cases", None, "100% pass (total > 0)", False, reason),
        ]
        return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}

    data: Dict[str, Any] = raw_obj
    metrics = _sanitize_json_value(dict(data))
    reasons: List[str] = []

    def _parse_present_nonneg_int(key: str) -> Tuple[bool, Optional[int]]:
        if key not in data or data[key] is None:
            return False, None
        parsed = _strict_int(data[key])
        if parsed is None or parsed < 0:
            reasons.append(f"invalid or negative {key}")
            return True, None
        return True, parsed

    has_exp_total, exp_total = _parse_present_nonneg_int("total_cases")
    has_exp_passed, exp_passed = _parse_present_nonneg_int("passed_cases")
    has_exp_failed, exp_failed = _parse_present_nonneg_int("failed_cases")
    has_exp_leaks, exp_leaks = _parse_present_nonneg_int("leakage_incidents")
    has_exp_pos_div, exp_pos_div = _parse_present_nonneg_int("positive_controls_diverged")
    has_exp_pos_total, exp_pos_total = _parse_present_nonneg_int("positive_controls_total")
    has_exp_hidden_tiles, exp_hidden_tiles = _parse_present_nonneg_int("total_hidden_tiles_perturbed")
    has_exp_hidden_units, exp_hidden_units = _parse_present_nonneg_int("total_hidden_enemy_units_perturbed")
    agg_invalid = bool(reasons)
    if exp_total is not None and exp_passed is not None and exp_passed > exp_total:
        agg_invalid = True
        reasons.append("passed_cases exceeds total_cases")
    if exp_total is not None and exp_failed is not None and exp_failed > exp_total:
        agg_invalid = True
        reasons.append("failed_cases exceeds total_cases")
    if exp_total is not None and exp_passed is not None and exp_failed is not None and (exp_passed + exp_failed != exp_total):
        agg_invalid = True
        reasons.append("passed_cases + failed_cases disagrees with total_cases")
    if exp_total is not None and exp_pos_total is not None and exp_pos_total > exp_total:
        agg_invalid = True
        reasons.append("positive_controls_total exceeds total_cases")
    if exp_total is not None and exp_pos_div is not None and exp_pos_div > exp_total:
        agg_invalid = True
        reasons.append("positive_controls_diverged exceeds total_cases")
    if exp_pos_total is not None and exp_pos_div is not None and exp_pos_div > exp_pos_total:
        agg_invalid = True
        reasons.append("positive_controls_diverged exceeds positive_controls_total")
    if exp_leaks is not None and exp_leaks > 0 and exp_total is not None and exp_passed is not None and exp_passed == exp_total:
        agg_invalid = True
        reasons.append("leakage_incidents > 0 contradicts passed_cases == total_cases")

    top_status_raw = data.get("status")
    top_status_bad = (top_status_raw is not None) and (
        not isinstance(top_status_raw, str) or top_status_raw.strip().upper() != "PASS"
    )
    if top_status_bad:
        reasons.append("contradictory top-level status")

    raw_cases = data.get("cases")
    raw_total: Optional[int] = None
    raw_passed: Optional[int] = None
    raw_leaks: Optional[int] = None
    raw_hidden_tiles: Optional[int] = None
    raw_pos_total = 0
    raw_pos_diverged = 0
    raw_malformed = False
    if "cases" in data:
        if not isinstance(raw_cases, list) or len(raw_cases) == 0 or not all(isinstance(c, dict) for c in raw_cases):
            raw_malformed = True
            reasons.append("malformed cases array")
        else:
            raw_total = len(raw_cases)
            raw_passed = 0
            raw_leaks = 0
            raw_hidden_tiles = 0
            for c in raw_cases:
                st_raw = c.get("status", "")
                st = st_raw.strip().upper() if isinstance(st_raw, str) else ""
                pert_raw = c.get("perturbation", "")
                pert = pert_raw.strip() if isinstance(pert_raw, str) else ""
                divs = _case_int(c.get("divergences"), None)
                if "static_pass" in c:
                    static_ok = _case_bool_flag(c.get("static_pass"))
                else:
                    static_ok = True
                if "perturbed_tiles" in c and c["perturbed_tiles"] is not None:
                    ptiles = _case_int(c.get("perturbed_tiles"), None)
                    ptiles_bad = ptiles is None or ptiles < 0
                else:
                    ptiles = 0
                    ptiles_bad = False
                is_pos_ctrl = pert.upper().startswith("POSITIVE")
                if divs is None or divs < 0 or static_ok is None or ptiles_bad:
                    raw_malformed = True
                    reasons.append("missing or invalid raw case divergences/static_pass/perturbed_tiles")
                    if not is_pos_ctrl:
                        raw_leaks += 1
                    continue
                if is_pos_ctrl:
                    raw_pos_total += 1
                    if divs > 0:
                        raw_pos_diverged += 1
                    case_ok = (st == "PASS") and (static_ok is True) and (divs > 0)
                else:
                    case_ok = (st == "PASS") and (static_ok is True) and (divs == 0)
                if case_ok:
                    raw_passed += 1
                if not is_pos_ctrl:
                    raw_hidden_tiles += max(0, ptiles or 0)
                    if not case_ok:
                        raw_leaks += 1

    # Reconcile all explicit aggregates against raw cases (including zero counts and perturbed tile totals!).
    agg_contradicts_raw = False
    if raw_total is not None and not raw_malformed:
        if exp_total is not None and exp_total != raw_total:
            agg_contradicts_raw = True
            reasons.append("total_cases disagrees with raw cases")
        if exp_passed is not None and exp_passed != raw_passed:
            agg_contradicts_raw = True
            reasons.append("passed_cases disagrees with raw cases")
        if exp_failed is not None and raw_passed is not None and exp_failed != (raw_total - raw_passed):
            agg_contradicts_raw = True
            reasons.append("failed_cases disagrees with raw cases")
        if exp_leaks is not None and exp_leaks != raw_leaks:
            agg_contradicts_raw = True
            reasons.append("leakage_incidents disagrees with raw cases")
        if exp_pos_div is not None and exp_pos_div != raw_pos_diverged:
            agg_contradicts_raw = True
            reasons.append("positive_controls_diverged disagrees with raw cases")
        if exp_pos_total is not None and exp_pos_total != raw_pos_total:
            agg_contradicts_raw = True
            reasons.append("positive_controls_total disagrees with raw cases")
        if exp_hidden_tiles is not None and raw_hidden_tiles is not None and exp_hidden_tiles != raw_hidden_tiles:
            agg_contradicts_raw = True
            reasons.append(f"total_hidden_tiles_perturbed ({_fmt_int_safe(exp_hidden_tiles)}) disagrees with raw cases ({_fmt_int_safe(raw_hidden_tiles)})")
        # Compare unit counts ONLY against unit-level raw evidence (never against changed-tile counts,
        # because native fog-turn-audit --compare counts non-unit tile diffs like hidden craters as perturbed tiles).
        if exp_hidden_units is not None and raw_cases is not None:
            has_unit_col = any(("perturbed_units" in c or "perturbed_enemy_units" in c) for c in raw_cases)
            if has_unit_col:
                raw_units_sum = 0
                units_bad = False
                for c in raw_cases:
                    pert_s = c.get("perturbation", "").strip() if isinstance(c.get("perturbation"), str) else ""
                    if pert_s.upper().startswith("POSITIVE"):
                        continue
                    ukey = "perturbed_enemy_units" if "perturbed_enemy_units" in c else "perturbed_units"
                    if ukey in c and c[ukey] is not None:
                        uv = _case_int(c.get(ukey), None)
                        if uv is None or uv < 0:
                            units_bad = True
                            break
                        raw_units_sum += uv
                if units_bad:
                    raw_malformed = True
                    reasons.append("invalid raw case perturbed_units")
                elif exp_hidden_units != raw_units_sum:
                    agg_contradicts_raw = True
                    reasons.append(f"total_hidden_enemy_units_perturbed ({_fmt_int_safe(exp_hidden_units)}) disagrees with raw cases ({_fmt_int_safe(raw_units_sum)})")

    pos_ctrl_bad = (
        (raw_pos_total > 0 and raw_pos_diverged < raw_pos_total)
        or (has_exp_pos_div and exp_pos_div is None)
        or (has_exp_pos_total and exp_pos_total is None)
        or (exp_pos_div is not None and raw_pos_total > 0 and exp_pos_div <= 0)
        or (exp_pos_total is not None and exp_pos_div is not None and exp_pos_div != exp_pos_total)
        or (exp_pos_total is not None and exp_pos_total > 0 and exp_pos_div is None and raw_total is None)
    )
    if pos_ctrl_bad:
        reasons.append("unfired or inconsistent positive control")

    # Combine explicit aggregates with raw case evidence; NEVER default absent leakage to 0!
    if raw_leaks is not None:
        leaks: Optional[int] = max(exp_leaks, raw_leaks) if exp_leaks is not None else raw_leaks
    else:
        leaks = exp_leaks

    hard_fail = raw_malformed or agg_invalid or agg_contradicts_raw or top_status_bad
    if hard_fail:
        total = raw_total if raw_total is not None else exp_total
        passed_val = raw_passed if raw_passed is not None else exp_passed
        all_cases_ok: Optional[bool] = False
        leak_passed: Optional[bool] = False
    elif raw_total is not None:
        total = raw_total
        passed_val = min(exp_passed, raw_passed) if exp_passed is not None else raw_passed
        all_cases_ok = (total > 0 and passed_val == total and not pos_ctrl_bad)
        leak_passed = None if leaks is None else (leaks >= 0 and leaks <= gates_cfg["audit_a_max_leakage"] and not pos_ctrl_bad)
    elif exp_total is not None and exp_passed is not None:
        total = exp_total
        passed_val = exp_passed
        all_cases_ok = (total > 0 and passed_val == total and not pos_ctrl_bad)
        leak_passed = None if leaks is None else (leaks >= 0 and leaks <= gates_cfg["audit_a_max_leakage"] and not pos_ctrl_bad)
    else:
        total = exp_total
        passed_val = exp_passed
        all_cases_ok = False if (pos_ctrl_bad or has_exp_total or has_exp_passed or has_exp_failed) else None
        leak_passed = False if (pos_ctrl_bad or (has_exp_leaks and exp_leaks is None)) else (
            None if leaks is None else (leaks >= 0 and leaks <= gates_cfg["audit_a_max_leakage"])
        )

    if leaks is not None:
        metrics["leakage_incidents"] = leaks
    if passed_val is not None:
        metrics["passed_cases"] = passed_val
    if total is not None:
        metrics["total_cases"] = total
    if raw_hidden_tiles is not None:
        metrics["total_hidden_tiles_perturbed"] = raw_hidden_tiles

    cases_display = f"{_fmt_int_safe(passed_val)}/{_fmt_int_safe(total)}" if (passed_val is not None and total is not None) else None
    uniq_reasons: List[str] = []
    for r in reasons:
        if r not in uniq_reasons:
            uniq_reasons.append(r)
    detail_note = "; ".join(uniq_reasons)
    gates = [
        _gate("AuditA_fog_zero_leak", name, "leakage_incidents", leaks, f"<= {gates_cfg['audit_a_max_leakage']}", leak_passed, detail_note),
        _gate("AuditA_fog_all_cases", name, "passed_cases/total_cases", cases_display, "100% pass (total > 0)", all_cases_ok, detail_note),
    ]
    return {"dimension": name, "status": _rollup_status(gates), "metrics": metrics, "gates": gates}


def eval_audit_symmetry(sym_path: Optional[Path], gates_cfg: Dict[str, Any]) -> Dict[str, Any]:
    name = "Audit B: Mirror / Information Symmetry"
    found, raw_obj, read_err = _read_json_checked(sym_path)
    if not found:
        gates = [
            _gate("AuditB_tiles_checked", name, "tiles_checked", None, "> 0", None),
            _gate("AuditB_symmetry_passed", name, "passed", None, "== True", None),
            _gate("AuditB_symmetry_violations", name, "violations", None, "== 0", None),
            _gate("AuditB_seat_bias", name, "abs_seat_bias", None, f"<= {gates_cfg['audit_b_max_abs_seat_bias']}", None),
        ]
        return {"dimension": name, "status": "PENDING", "metrics": {}, "gates": gates}
    if read_err is not None or not isinstance(raw_obj, dict):
        reason = read_err or f"malformed JSON root (expected object, got {type(raw_obj).__name__})"
        gates = [
            _gate("AuditB_tiles_checked", name, "tiles_checked", None, "> 0", False, reason),
            _gate("AuditB_symmetry_passed", name, "passed", None, "== True", False, reason),
            _gate("AuditB_symmetry_violations", name, "violations", None, "== 0", False, reason),
            _gate("AuditB_seat_bias", name, "abs_seat_bias", None, f"<= {gates_cfg['audit_b_max_abs_seat_bias']}", False, reason),
        ]
        return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}

    data: Dict[str, Any] = raw_obj
    clean_metrics = _sanitize_json_value(dict(data))
    gates: List[Dict[str, Any]] = []
    top_status_raw = data.get("status")
    top_status_bad = (top_status_raw is not None) and (
        not isinstance(top_status_raw, str) or top_status_raw.strip().upper() != "PASS"
    )

    tc_val: Optional[int] = None
    if "tiles_checked" not in data or data["tiles_checked"] is None:
        gates.append(_gate("AuditB_tiles_checked", name, "tiles_checked", None, "> 0", None))
    else:
        tc = _strict_int(data["tiles_checked"])
        if tc is None:
            gates.append(_gate("AuditB_tiles_checked", name, "tiles_checked", _safe_str_val(data["tiles_checked"]), "> 0", False, "non-integer tiles_checked"))
        else:
            tc_val = tc
            gates.append(_gate("AuditB_tiles_checked", name, "tiles_checked", tc, "> 0", tc > 0))

    v_val: Optional[int] = None
    if "violations" not in data or data["violations"] is None:
        viol_gate = _gate("AuditB_symmetry_violations", name, "violations", None, "== 0", None)
    else:
        v = _strict_int(data["violations"])
        if v is None:
            viol_gate = _gate("AuditB_symmetry_violations", name, "violations", _safe_str_val(data["violations"]), "== 0", False, "non-integer violations")
        elif v < 0:
            viol_gate = _gate("AuditB_symmetry_violations", name, "violations", v, "== 0", False, "negative violations")
        else:
            v_val = v
            viol_gate = _gate("AuditB_symmetry_violations", name, "violations", v, "== 0", v == 0)

    passed_contra = (
        top_status_bad
        or (tc_val is not None and tc_val <= 0)
        or (v_val is not None and v_val != 0)
    )
    if "passed" not in data or data["passed"] is None:
        gates.append(_gate("AuditB_symmetry_passed", name, "passed", None, "== True", False if top_status_bad else None, "contradictory top-level status" if top_status_bad else ""))
    elif isinstance(data["passed"], bool):
        passed_ok = data["passed"] and not passed_contra
        contra_note = "contradictory status/counts" if (data["passed"] and passed_contra) else ""
        gates.append(_gate("AuditB_symmetry_passed", name, "passed", data["passed"], "== True", passed_ok, contra_note))
    else:
        gates.append(_gate("AuditB_symmetry_passed", name, "passed", _safe_str_val(data["passed"]), "== True", False, "non-boolean passed field"))

    gates.append(viol_gate)

    limit = float(gates_cfg["audit_b_max_abs_seat_bias"])
    has_abs_key = "abs_seat_bias" in data and data["abs_seat_bias"] is not None
    has_signed_key = "seat_bias" in data and data["seat_bias"] is not None
    if has_abs_key or has_signed_key:
        parsed_abs = _strict_float(data["abs_seat_bias"]) if has_abs_key else None
        parsed_signed = _strict_float(data["seat_bias"]) if has_signed_key else None
        if has_abs_key and parsed_abs is None:
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", _safe_str_val(data["abs_seat_bias"]), f"<= {limit}", False, "non-numeric or out-of-range abs_seat_bias"))
        elif has_signed_key and parsed_signed is None:
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", _safe_str_val(data["seat_bias"]), f"<= {limit}", False, "non-numeric or out-of-range seat_bias"))
        elif parsed_abs is not None and (parsed_abs < 0.0 or parsed_abs > 1.0):
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", round(parsed_abs, 6), f"<= {limit}", False, "abs_seat_bias outside [0, 1]"))
        elif parsed_signed is not None and abs(parsed_signed) > 1.0:
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", round(abs(parsed_signed), 6), f"<= {limit}", False, "seat_bias outside [-1, 1]"))
        elif parsed_abs is not None and parsed_signed is not None and abs(parsed_abs - abs(parsed_signed)) > 1e-6:
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", round(max(parsed_abs, abs(parsed_signed)), 6), f"<= {limit}", False, f"contradictory abs_seat_bias ({parsed_abs}) vs |seat_bias| ({abs(parsed_signed)})"))
        else:
            vals = [x for x in (parsed_abs, abs(parsed_signed) if parsed_signed is not None else None) if x is not None]
            effective_bias = max(vals)
            within = all(x <= limit for x in vals)
            gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", round(effective_bias, 6), f"<= {limit}", within))
    else:
        gates.append(_gate("AuditB_seat_bias", name, "abs_seat_bias", None, f"<= {limit}", None, "unmeasured (no matched mirror-seat winrate run)"))
    return {"dimension": name, "status": _rollup_status(gates), "metrics": clean_metrics, "gates": gates}


def eval_audit_calibration(cal_path: Optional[Path], gates_cfg: Dict[str, Any]) -> Dict[str, Any]:
    name = "Audit C: Bayesian Combat Calibration"
    found, raw_obj, read_err = _read_json_checked(cal_path)
    if not found:
        gates = [
            _gate("AuditC_siege_brier", name, "siege_capture.brier", None, "< lanchester", None),
            _gate("AuditC_hold_brier", name, "front_hold.brier", None, "< lanchester", None),
            _gate("AuditC_ece", name, "max_binary_ece_10bin", None, f"<= {gates_cfg['audit_c_max_ece']}", None),
            _gate("AuditC_attrition_rmse", name, "friendly_attrition.rmse", None, "< lanchester", None),
        ]
        return {"dimension": name, "status": "PENDING", "metrics": {}, "gates": gates}
    if read_err is not None or not isinstance(raw_obj, dict):
        reason = read_err or f"malformed JSON root (expected object, got {type(raw_obj).__name__})"
        gates = [
            _gate("AuditC_siege_brier", name, "siege_capture.brier", None, "< lanchester", False, reason),
            _gate("AuditC_hold_brier", name, "front_hold.brier", None, "< lanchester", False, reason),
            _gate("AuditC_ece", name, "max_binary_ece_10bin", None, f"<= {gates_cfg['audit_c_max_ece']}", False, reason),
            _gate("AuditC_attrition_rmse", name, "friendly_attrition.rmse", None, "< lanchester", False, reason),
        ]
        return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}

    data: Dict[str, Any] = raw_obj
    if "holdout_metrics" in data and data["holdout_metrics"] is not None:
        if not isinstance(data["holdout_metrics"], dict):
            reason = "malformed holdout_metrics block"
            gates = [
                _gate("AuditC_siege_brier", name, "siege_capture.brier", None, "< lanchester", False, reason),
                _gate("AuditC_hold_brier", name, "front_hold.brier", None, "< lanchester", False, reason),
                _gate("AuditC_ece", name, "max_binary_ece_10bin", None, f"<= {gates_cfg['audit_c_max_ece']}", False, reason),
                _gate("AuditC_attrition_rmse", name, "friendly_attrition.rmse", None, "< lanchester", False, reason),
            ]
            return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}
        hm = data["holdout_metrics"]
    elif isinstance(data.get("metrics"), dict) and "bayesian_scsa_full" in data["metrics"]:
        hm = data["metrics"]
    else:
        hm = data

    bayes_raw = hm.get("bayesian_scsa_full")
    lanch_raw = hm.get("lanchester_uncalibrated") if "lanchester_uncalibrated" in hm else hm.get("lanchester_current")
    if ("bayesian_scsa_full" in hm and bayes_raw is not None and not isinstance(bayes_raw, dict)) or (
        lanch_raw is not None and not isinstance(lanch_raw, dict)
    ):
        reason = "malformed calibration model block"
        gates = [
            _gate("AuditC_siege_brier", name, "siege_capture.brier", None, "< lanchester", False, reason),
            _gate("AuditC_hold_brier", name, "front_hold.brier", None, "< lanchester", False, reason),
            _gate("AuditC_ece", name, "max_binary_ece_10bin", None, f"<= {gates_cfg['audit_c_max_ece']}", False, reason),
            _gate("AuditC_attrition_rmse", name, "friendly_attrition.rmse", None, "< lanchester", False, reason),
        ]
        return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}
    bayes = bayes_raw if isinstance(bayes_raw, dict) else {}
    lanch = lanch_raw if isinstance(lanch_raw, dict) else {}

    def _parse_cal(block: Dict[str, Any], head: str, key: str, lo: float, hi: Optional[float]) -> Tuple[str, Optional[float], str]:
        if head not in block or block[head] is None:
            return "MISSING", None, ""
        hb = block[head]
        if not isinstance(hb, dict):
            return "INVALID", None, f"malformed {head} block"
        if "n" in hb and hb["n"] is not None:
            n_val = _strict_int(hb["n"])
            if n_val is None or n_val <= 0:
                return "INVALID", None, f"invalid non-positive {head}.n"
        if key not in hb or hb[key] is None:
            return "MISSING", None, ""
        raw_v = hb[key]
        v = _strict_float(raw_v)
        if v is None:
            return "INVALID", None, f"non-finite or non-numeric {head}.{key}"
        if v < lo or (hi is not None and v > hi):
            dom = f"[{lo}, {hi}]" if hi is not None else f">= {lo}"
            return "INVALID", v, f"{head}.{key}={v} outside domain {dom}"
        return "OK", v, ""

    def _cmp_less_gate(
        gate_id: str,
        metric_name: str,
        st_b: str, val_b: Optional[float], err_b: str,
        st_l: str, val_l: Optional[float], err_l: str,
        extra_note: str = "",
        extra_invalid: str = "",
    ) -> Dict[str, Any]:
        errs = [e for e in (err_b, err_l, extra_invalid) if e]
        disp_b = round(val_b, 4) if val_b is not None else None
        disp_l = round(val_l, 4) if val_l is not None else None
        thresh = f"< {disp_l} (Lanchester)" if disp_l is not None else "< lanchester"
        if errs:
            note = "; ".join(errs + ([extra_note] if extra_note else []))
            return _gate(gate_id, name, metric_name, disp_b, thresh, False, note)
        if st_b == "OK" and st_l == "OK" and val_b is not None and val_l is not None:
            return _gate(gate_id, name, metric_name, disp_b, thresh, val_b < val_l, extra_note)
        return _gate(gate_id, name, metric_name, disp_b, thresh, None, extra_note)

    sb_b_st, sb_b, sb_b_err = _parse_cal(bayes, "siege_capture", "brier", 0.0, 1.0)
    sb_l_st, sb_l, sb_l_err = _parse_cal(lanch, "siege_capture", "brier", 0.0, 1.0)
    hb_b_st, hb_b, hb_b_err = _parse_cal(bayes, "front_hold", "brier", 0.0, 1.0)
    hb_l_st, hb_l, hb_l_err = _parse_cal(lanch, "front_hold", "brier", 0.0, 1.0)
    se_st, se_v, se_err = _parse_cal(bayes, "siege_capture", "ece_10bin", 0.0, 1.0)
    he_st, he_v, he_err = _parse_cal(bayes, "front_hold", "ece_10bin", 0.0, 1.0)
    own_b_st, own_b, own_b_err = _parse_cal(bayes, "friendly_attrition", "rmse", 0.0, None)
    own_l_st, own_l, own_l_err = _parse_cal(lanch, "friendly_attrition", "rmse", 0.0, None)
    foe_b_st, foe_b, foe_b_err = _parse_cal(bayes, "enemy_attrition", "rmse", 0.0, None)
    foe_l_st, foe_l, foe_l_err = _parse_cal(lanch, "enemy_attrition", "rmse", 0.0, None)

    ece_errs = [e for e in (se_err, he_err) if e]
    max_ece_limit = float(gates_cfg["audit_c_max_ece"])
    ece_ok_vals = [v for st, v in ((se_st, se_v), (he_st, he_v)) if st == "OK" and v is not None]
    max_ece_raw = max(ece_ok_vals) if ece_ok_vals else None
    max_ece_disp = round(max_ece_raw, 4) if max_ece_raw is not None else None
    missing_ece_heads = [
        hname
        for hname, st in (("siege_capture.ece_10bin", se_st), ("front_hold.ece_10bin", he_st))
        if st == "MISSING"
    ]
    if ece_errs:
        ece_gate = _gate("AuditC_ece", name, "max_binary_ece_10bin", max_ece_disp, f"<= {gates_cfg['audit_c_max_ece']}", False, "; ".join(ece_errs))
    elif max_ece_raw is not None and max_ece_raw > max_ece_limit:
        # A known above-limit head establishes failure on its own even if the other head is absent.
        ece_gate = _gate(
            "AuditC_ece", name, "max_binary_ece_10bin", max_ece_disp, f"<= {gates_cfg['audit_c_max_ece']}", False,
            ("; ".join(f"missing {h}" for h in missing_ece_heads)) if missing_ece_heads else "",
        )
    elif se_st == "OK" and he_st == "OK" and max_ece_raw is not None:
        ece_gate = _gate("AuditC_ece", name, "max_binary_ece_10bin", max_ece_disp, f"<= {gates_cfg['audit_c_max_ece']}", True)
    else:
        miss_note = "; ".join(f"missing {h}" for h in missing_ece_heads) if (missing_ece_heads and len(missing_ece_heads) == 1) else ""
        ece_gate = _gate("AuditC_ece", name, "max_binary_ece_10bin", max_ece_disp if len(missing_ece_heads) == 1 else None, f"<= {gates_cfg['audit_c_max_ece']}", None, miss_note)

    foe_disp_b = round(foe_b, 4) if foe_b is not None else None
    foe_disp_l = round(foe_l, 4) if foe_l is not None else None
    foe_invalid = "; ".join(e for e in (foe_b_err, foe_l_err) if e)

    gates = [
        _cmp_less_gate("AuditC_siege_brier", "siege_capture.brier", sb_b_st, sb_b, sb_b_err, sb_l_st, sb_l, sb_l_err),
        _cmp_less_gate("AuditC_hold_brier", "front_hold.brier", hb_b_st, hb_b, hb_b_err, hb_l_st, hb_l, hb_l_err),
        ece_gate,
        _cmp_less_gate(
            "AuditC_attrition_rmse", "friendly_attrition.rmse",
            own_b_st, own_b, own_b_err, own_l_st, own_l, own_l_err,
            extra_note=f"enemy_rmse={foe_disp_b} vs {foe_disp_l}",
            extra_invalid=foe_invalid,
        ),
    ]
    summary = {
        "provenance": _sanitize_json_value(data.get("provenance", {})),
        "siege_capture_brier_bayesian": round(sb_b, 4) if sb_b is not None else None,
        "siege_capture_brier_lanchester": round(sb_l, 4) if sb_l is not None else None,
        "front_hold_brier_bayesian": round(hb_b, 4) if hb_b is not None else None,
        "front_hold_brier_lanchester": round(hb_l, 4) if hb_l is not None else None,
        "max_binary_ece_10bin": max_ece_disp,
        "friendly_attrition_rmse_bayesian": round(own_b, 4) if own_b is not None else None,
        "friendly_attrition_rmse_lanchester": round(own_l, 4) if own_l is not None else None,
        "enemy_attrition_rmse_bayesian": foe_disp_b,
        "enemy_attrition_rmse_lanchester": foe_disp_l,
    }
    return {"dimension": name, "status": _rollup_status(gates), "metrics": summary, "gates": gates}


def _fmt(v: Any) -> str:
    if v is None:
        return "PENDING"
    if isinstance(v, float):
        return f"{v:.4f}"
    return str(v)


def _pick_metric(m: Dict[str, Any], *keys: str) -> Any:
    for k in keys:
        if k in m and m[k] is not None:
            return m[k]
    return None


def _headline_metric(block: Dict[str, Any]) -> str:
    m = block.get("metrics") or {}
    if not m:
        return "_No input data_"
    dim = block["dimension"]
    if dim.startswith("Dim 1"):
        tvb = m.get("top_vs_bottom") or {}
        return f"beta={_fmt(m.get('ols_slope_beta'))}, rho_tiers={_fmt(m.get('spearman_rho_tier_means'))}, WR={_fmt(tvb.get('win_rate'))}, p={_fmt(tvb.get('wilcoxon_p_one_sided'))}"
    if dim.startswith("Dim 2"):
        app_v = _pick_metric(m, "overall_appropriateness")
        if app_v is None and isinstance(m.get("tactical_appropriateness"), dict):
            app_v = m["tactical_appropriateness"].get("overall_appropriateness")
        return f"H_tac={_fmt(_pick_metric(m, 'mean_tactical_entropy', 'tactical_entropy'))}, dead={_fmt(_pick_metric(m, 'mean_dead_tactic_rate', 'dead_tactic_rate'))}, app={_fmt(app_v)} ({m.get('tactical_schema', 'n/a')})"
    if dim.startswith("Dim 3"):
        return f"drama={_fmt(_pick_metric(m, 'mean_ludii_drama', 'ludii_drama'))}, vol={_fmt(_pick_metric(m, 'mean_swing_volatility', 'swing_volatility'))}, surge_r={_fmt(_pick_metric(m, 'mean_surge_territorial_coupling', 'surge_territorial_coupling'))}, flips/30r={_fmt(_pick_metric(m, 'mean_lead_changes_per_30r', 'lead_changes_per_30r'))}"
    if dim.startswith("Dim 4"):
        return f"max_no_loss={_fmt(_pick_metric(m, 'max_longest_rounds_without_city_loss', 'longest_rounds_without_city_loss'))}, min_choke={_fmt(_pick_metric(m, 'min_late_choke_ratio', 'late_choke_ratio'))}, bt={_fmt(_pick_metric(m, 'mean_decisive_breakthrough_rate', 'decisive_breakthrough_rate'))}, idle={_fmt(_pick_metric(m, 'mean_all_belligerent_idle_ratio', 'all_belligerent_idle_ratio'))}"
    if dim.startswith("Dim 5"):
        return f"CDD={_fmt(m.get('cdd_composite'))}, Pareto={_fmt(m.get('pareto_non_dominance_ratio'))}, no_brainer={_fmt(m.get('no_brainer_rate'))}, opp_cost={_fmt(m.get('mean_opportunity_cost'))}"
    if dim.startswith("Dim 6"):
        return f"max_pi={_fmt(m.get('max_alpha_rank_pi'))}, min_pi={_fmt(m.get('min_alpha_rank_pi'))}, NTI={_fmt(m.get('hodge_nti'))}, R_rec={_fmt(_pick_metric(m, 'mean_recovery_elasticity', 'recovery_elasticity'))}"
    if dim.startswith("Dim 7"):
        if m.get("cohort_valid") is False:
            return f"invalid_cohort (n_seeds={m.get('n_seeds')}, n_runs={m.get('n_runs')}, n_seats={m.get('n_seats')})"
        return f"J_foc={_fmt(m.get('focal_captured_city_jaccard_distance'))}, J_glob={_fmt(m.get('global_captured_city_jaccard_distance'))}, Lev={_fmt(m.get('global_city_milestone_levenshtein'))}, doc_ret={_fmt(m.get('doctrine_entropy_retention_ratio'))}"
    if dim.startswith("Dim 8"):
        if m.get("narrative_telemetry_present") is False or (
            "n_runs_with_narrative_telemetry" in m and _strict_int(m.get("n_runs_with_narrative_telemetry")) == 0
        ):
            return "arc_cont=PENDING, arcs=PENDING, preserved=PENDING, dip=PENDING, vet=PENDING"
        return f"arc_cont={_fmt(_pick_metric(m, 'mean_causal_arc_continuity', 'causal_arc_continuity'))}, arcs={_fmt(_pick_metric(m, 'total_commander_career_arcs', 'commander_career_arcs'))}, preserved={_fmt(_pick_metric(m, 'total_force_preserved_events', 'force_preserved_events'))}, dip={_fmt(_pick_metric(m, 'mean_diplomatic_consequence_rate', 'diplomatic_consequence_rate'))}, vet={_fmt(_pick_metric(m, 'total_veteran_regiment_lineages', 'veteran_regiment_lineages'))}"
    if dim.startswith("Dim 9"):
        return f"offload={_fmt(_pick_metric(m, 'mean_delegation_offload_ratio', 'delegation_offload_ratio'))}, APT_med/p95={_fmt(_pick_metric(m, 'median_human_apt', 'human_apt_median'))}/{_fmt(_pick_metric(m, 'mean_human_apt_p95', 'human_apt_p95'))}, HLDR={_fmt(_pick_metric(m, 'mean_high_leverage_decision_ratio', 'high_leverage_decision_ratio'))}"
    if dim.startswith("Audit A"):
        if m.get("total_hidden_enemy_units_perturbed") is not None:
            pert_str = f"hidden_units_perturbed={m.get('total_hidden_enemy_units_perturbed')}"
        elif m.get("total_hidden_tiles_perturbed") is not None:
            pert_str = f"hidden_tiles_perturbed={m.get('total_hidden_tiles_perturbed')}"
        else:
            pert_str = "hidden_perturbed=None"
        return f"passed={m.get('passed_cases')}/{m.get('total_cases')}, leaks={m.get('leakage_incidents')}, {pert_str}"
    if dim.startswith("Audit B"):
        return f"passed={m.get('passed')}, violations={m.get('violations')}, bias={m.get('abs_seat_bias', m.get('seat_bias'))}"
    if dim.startswith("Audit C"):
        return f"siege_brier={_fmt(m.get('siege_capture_brier_bayesian'))} vs {_fmt(m.get('siege_capture_brier_lanchester'))}, ECE={_fmt(m.get('max_binary_ece_10bin'))}"
    if dim.startswith("Audit D"):
        return f"cov={_fmt(m.get('coverage'))}, QD={_fmt(m.get('qd_score'))}, min_BD_sep={_fmt(m.get('min_pairwise_bd_distance'))}, arch={m.get('distinct_archetypes')}"
    return json.dumps(_sanitize_json_value(m), allow_nan=False)[:120]


def render_markdown_report(summary: Dict[str, Any]) -> str:
    gc = summary["gate_counts"]
    lines: List[str] = [
        "# EW4 1805 V3.4 — 9-Gameplay-Dimensions & Scientific Audit Report",
        "",
        f"- **Generated (UTC)**: `{summary['generated_at_utc']}`",
        f"- **Overall Verdict**: **{summary['overall_verdict']}**",
        f"- **Gate Tally**: `{gc['pass']} PASS` / `{gc['fail']} FAIL` / `{gc['pending']} PENDING` (total `{gc['total']}`)",
        "",
        "## 1. Executive Scorecard (9 Gameplay Dimensions + 4 Audits)",
        "",
        "| Dimension / Audit | Status | Key Metrics |",
        "|---|---|---|",
    ]
    for blk in summary["gameplay_dimensions"] + summary["technical_audits"]:
        lines.append(f"| {blk['dimension']} | **{blk['status']}** | {_headline_metric(blk)} |")

    lines.extend([
        "",
        "## 2. Gate-by-Gate Verification Table",
        "",
        "| Gate ID | Dimension | Metric | Observed | Gate | Status | Detail |",
        "|---|---|---|---:|---|---|---|",
    ])
    for g in summary["all_gates"]:
        lines.append(
            f"| `{g['gate_id']}` | {g['dimension']} | `{g['metric']}` | `{_fmt(g['observed'])}` | `{g['threshold']}` | **{g['status']}** | {g.get('detail', '')} |"
        )

    # Highlight Dim 4 per-run War Pacing table when present (catches Prussia R62 stalemate immediately!)
    dim4 = summary["gameplay_dimensions"][3]
    per_run = (dim4.get("metrics") or {}).get("per_run") or []
    if per_run:
        lines.extend([
            "",
            "## 3. Dim 4 War Pacing Per-Run Breakdown (Stalemate Diagnostics)",
            "",
            "| Run | Seat | Rounds | Max No-Loss Streak | Window Transfers | Early/Mid/Late (tr/r) | Late Choke | Breakthrough | All-Idle |",
            "|---|---:|---:|---:|---:|---|---:|---:|---:|",
        ])
        for r in per_run:
            eml = r.get("early_mid_late_transfer_rates")
            eml_str = (
                f"{eml.get('early_r1_10', 0):.2f} / {eml.get('mid_r11_25', 0):.2f} / {eml.get('late_r26_plus', 0):.2f}"
                if isinstance(eml, dict)
                else "PENDING"
            )
            lines.append(
                f"| `{r['run']}` | {_fmt(r.get('seat'))} | {_fmt(r.get('played_rounds'))} | {_fmt(r.get('longest_rounds_without_city_loss'))} | "
                f"{_fmt(r.get('city_transfers_window'))} | {eml_str} | {_fmt(r['late_choke_ratio'])} | "
                f"{_fmt(r['decisive_breakthrough_rate'])} | {_fmt(r['all_belligerent_idle_ratio'])} |"
            )

    # Highlight Dim 7 entropy retention curve when present
    dim7 = summary["gameplay_dimensions"][6]
    ecurve = (dim7.get("metrics") or {}).get("entropy_retention_curve") or {}
    if ecurve:
        lines.extend([
            "",
            "## 4. Dim 7 Multi-Seed Entropy Retention Curve (R1..R36)",
            "",
            "| Checkpoint | Seeds | Doctrine H (bits) | Diverse Doctrine Nations | Focus-Sector H | Target H |",
            "|---|---:|---:|---:|---:|---:|",
        ])
        for ep, row in ecurve.items():
            lines.append(
                f"| {ep} | {_fmt(row.get('seeds_reaching_round'))} | {_fmt(row.get('mean_doctrine_entropy_bits'))} | "
                f"{_fmt(row.get('diverse_doctrine_nations'))} | {_fmt(row.get('mean_focus_sector_entropy_bits'))} | "
                f"{_fmt(row.get('mean_target_entropy_bits'))} |"
            )

    lines.append("")
    return "\n".join(lines)


def write_outputs(summary: Dict[str, Any], output_dir: Path) -> Tuple[Path, Path]:
    """Pre-encode strict JSON & UTF-8 Markdown in memory, then publish via temp files with rollback on partial failure."""
    output_dir.mkdir(parents=True, exist_ok=True)
    clean_summary = _sanitize_json_value(summary)
    json_bytes = (json.dumps(clean_summary, indent=2, ensure_ascii=False, allow_nan=False) + "\n").encode("utf-8")
    md_bytes = _sanitize_str(render_markdown_report(clean_summary)).encode("utf-8")
    json_path = output_dir / "v34_9dim_gameplay_summary.json"
    md_path = output_dir / "v34_9dim_gameplay_report.md"
    pid = os.getpid()
    json_tmp = output_dir / f".v34_9dim_gameplay_summary.{pid}.tmp"
    md_tmp = output_dir / f".v34_9dim_gameplay_report.{pid}.tmp"
    prev_json = json_path.read_bytes() if json_path.is_file() else None
    json_replaced = False
    try:
        json_tmp.write_bytes(json_bytes)
        md_tmp.write_bytes(md_bytes)
        os.replace(json_tmp, json_path)
        json_replaced = True
        os.replace(md_tmp, md_path)
    except OSError:
        if json_replaced:
            try:
                if prev_json is not None:
                    rollback_tmp = output_dir / f".v34_9dim_gameplay_summary.{pid}.rollback"
                    rollback_tmp.write_bytes(prev_json)
                    os.replace(rollback_tmp, json_path)
                else:
                    json_path.unlink(missing_ok=True)
            except OSError:
                pass
        raise
    finally:
        for p in (json_tmp, md_tmp):
            try:
                p.unlink(missing_ok=True)
            except OSError:
                pass
    return json_path, md_path
