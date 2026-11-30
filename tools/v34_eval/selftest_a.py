"""v34_gameplay_eval synthetic self-test suite — Part A (Passing Wave 5 + Waves 17-22)."""
from __future__ import annotations

import json
from pathlib import Path

from .audit_map_elites import eval_audit_map_elites
from .audits_and_report import (
    eval_audit_calibration,
    eval_audit_fog,
    eval_audit_symmetry,
    write_outputs,
)
from .common import DEFAULT_V34_GATES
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
from .pipeline import evaluate_all


def run_selftest_part_a(we, root: Path) -> Path:
    case = we._make_synthetic_case(root / "censored", n_rounds=3)
    (case / "final.ew4save").unlink()
    observed = evaluate_all(we, longgame_dir=case)
    gate = observed["gameplay_dimensions"][2]["gates"][0]
    assert (gate["status"], gate["observed"]) == ("PENDING", None) and "observation_censored" in gate["detail"]

    # 1. Full Passing Synthetic Wave 5 Suite (all 9 dims + 4 audits PASS!)
    pass_root = root / "wave5_pass"
    pass_root.mkdir()
    (pass_root / "skill_trace.json").write_text(json.dumps({
        "ols_slope_beta": 185.0,
        "spearman_rho_skill": 0.96,
        "spearman_rho_tier_means": 1.0,
        "monotonic_tier_means": True,
        "top_vs_bottom": {"matched_pairs": 8, "win_rate": 1.0, "wilcoxon_p_one_sided": 0.0039},
    }), encoding="utf-8")
    (pass_root / "tactical_diversity.json").write_text(json.dumps({
        "tactical_schema": "wave4",
        "mean_tactical_entropy": 0.84,
        "mean_dead_tactic_rate": 0.0,
        "overall_appropriateness": 0.88,
    }), encoding="utf-8")
    (pass_root / "tension_drama.json").write_text(json.dumps({
        "mean_lead_changes_per_30r": 2.4,
        "mean_ludii_drama": 0.21,
        "comeback_run_fraction": 0.60,
        "mean_swing_volatility": 0.032,
        "mean_surge_territorial_coupling": 0.54,
    }), encoding="utf-8")
    (pass_root / "war_pacing.json").write_text(json.dumps({
        "max_longest_rounds_without_city_loss": 6,
        "worst_stalemate_run": "06-1805",
        "mean_all_belligerent_idle_ratio": 0.02,
        "min_late_choke_ratio": 0.48,
        "worst_choke_run": "06-1805",
        "mean_decisive_breakthrough_rate": 0.64,
        "max_cityless_countries_count": 0,
    }), encoding="utf-8")
    (pass_root / "agency_summary.json").write_text(json.dumps({
        "decisions_evaluated": 6,
        "cdd_composite": 0.42,
        "pareto_non_dominance_ratio": 0.83,
        "no_brainer_rate": 0.0,
        "mean_opportunity_cost": 0.72,
    }), encoding="utf-8")
    (pass_root / "doctrine_alpha_rank_report.json").write_text(json.dumps({
        "alpha_rank": {"pi": [0.28, 0.24, 0.20, 0.16, 0.12]},
        "hodge": {"nti": 0.34},
        "sink_sccs": {"sink_sccs": [{"size": 4}]},
    }), encoding="utf-8")
    (pass_root / "blunder_recovery.json").write_text(json.dumps({
        "n_cases": 4,
        "mean_recovery_elasticity": 0.62,
        "enhanced_survival_rate": 1.0,
    }), encoding="utf-8")
    (pass_root / "replayability_summary.json").write_text(json.dumps({
        "n_seeds": 10,
        "focal_captured_city_jaccard_distance": 0.68,
        "global_captured_city_jaccard_distance": 0.55,
        "global_city_milestone_levenshtein": 0.85,
        "doctrine_entropy_retention_ratio": round(1.60 / 1.73, 4),
        "entropy_retention_curve": {
            "R1": {"seeds_reaching_round": 10, "mean_doctrine_entropy_bits": 1.73, "diverse_doctrine_nations": 32, "mean_focus_sector_entropy_bits": 0.0, "mean_target_entropy_bits": 0.0},
            "R36": {"seeds_reaching_round": 10, "mean_doctrine_entropy_bits": 1.60, "diverse_doctrine_nations": 32, "mean_focus_sector_entropy_bits": 0.84, "mean_target_entropy_bits": 2.34},
        },
    }), encoding="utf-8")
    (pass_root / "emergent_narrative.json").write_text(json.dumps({
        "mean_causal_arc_continuity": 0.94,
        "total_commander_career_arcs": 12,
        "total_force_preserved_events": 19,
        "mean_diplomatic_consequence_rate": 0.71,
        "total_veteran_regiment_lineages": 24,
    }), encoding="utf-8")
    (pass_root / "cognitive_load.json").write_text(json.dumps({
        "mean_delegation_offload_ratio": 0.61,
        "median_human_apt": 18.0,
        "mean_human_apt_p95": 29.0,
        "mean_high_leverage_decision_ratio": 0.58,
    }), encoding="utf-8")
    (pass_root / "fog-audit").mkdir()
    (pass_root / "fog-audit" / "summary.json").write_text(json.dumps({
        "total_cases": 36, "passed_cases": 36, "total_hidden_enemy_units_perturbed": 2172, "leakage_incidents": 0,
    }), encoding="utf-8")
    (pass_root / "symmetry_audit.json").write_text(json.dumps({
        "passed": True, "violations": 0, "tiles_checked": 842, "abs_seat_bias": 0.012,
    }), encoding="utf-8")
    (pass_root / "calibration_report.json").write_text(json.dumps({
        "holdout_metrics": {
            "bayesian_scsa_full": {
                "siege_capture": {"brier": 0.145, "ece_10bin": 0.032},
                "front_hold": {"brier": 0.152, "ece_10bin": 0.028},
                "friendly_attrition": {"rmse": 0.088},
                "enemy_attrition": {"rmse": 0.091},
            },
            "lanchester_uncalibrated": {
                "siege_capture": {"brier": 0.241, "ece_10bin": 0.140},
                "front_hold": {"brier": 0.238, "ece_10bin": 0.125},
                "friendly_attrition": {"rmse": 0.162},
                "enemy_attrition": {"rmse": 0.171},
            },
        }
    }), encoding="utf-8")
    me_dir = pass_root / "map-elites"
    me_dir.mkdir()
    (me_dir / "archive.json").write_text(json.dumps({"metrics": {"coverage": 0.72, "qd_score": 34.5}}), encoding="utf-8")
    (me_dir / "archetypes.json").write_text(json.dumps({
        "min_pairwise_bd_distance": 0.52,
        "meets_separation_gate": True,
        "archetypes": {"continental_push": {}, "defensive_depth": {}, "maritime_flank": {}, "coalition_support": {}},
    }), encoding="utf-8")

    res_pass = evaluate_all(we, research_root=pass_root)
    assert res_pass["overall_verdict"] == "ALL_GATES_PASS", res_pass["all_gates"]
    assert res_pass["gate_counts"]["fail"] == 0 and res_pass["gate_counts"]["pending"] == 0
    j_out, m_out = write_outputs(res_pass, root / "out_pass")
    assert j_out.is_file() and m_out.is_file()
    assert "ALL_GATES_PASS" in m_out.read_text(encoding="utf-8")
    print(
        f"[PASS] Full Synthetic Wave 5 Suite: {res_pass['overall_verdict']} "
        f"({res_pass['gate_counts']['pass']}/{res_pass['gate_counts']['total']} PASS)"
    )

    # 2. Failure Detection Test (stalemate + no-brainer + fog leak + dominant alpha-rank)
    fail_root = root / "wave5_fail"
    fail_root.mkdir()
    (fail_root / "war_pacing.json").write_text(json.dumps({
        "max_longest_rounds_without_city_loss": 58,
        "mean_all_belligerent_idle_ratio": 0.25,
        "min_late_choke_ratio": 0.08,
        "mean_decisive_breakthrough_rate": 0.12,
        "max_cityless_countries_count": 2,
    }), encoding="utf-8")
    (fail_root / "agency_summary.json").write_text(json.dumps({
        "cdd_composite": 0.05, "pareto_non_dominance_ratio": 0.25, "no_brainer_rate": 1.0,
    }), encoding="utf-8")
    (fail_root / "doctrine_alpha_rank_report.json").write_text(json.dumps({
        "alpha_rank": {"pi": [0.92, 0.04, 0.02, 0.02]}, "hodge": {"nti": 0.01},
    }), encoding="utf-8")
    (fail_root / "fog_audit.json").write_text(json.dumps({
        "total_cases": 36, "passed_cases": 35, "leakage_incidents": 1,
    }), encoding="utf-8")

    res_fail = evaluate_all(we, research_root=fail_root)
    assert res_fail["overall_verdict"] == "GATES_FAILED"
    failed_ids = {g["gate_id"] for g in res_fail["all_gates"] if g["status"] == "FAIL"}
    for expected in ("D4_max_no_loss_streak", "D4_min_late_choke", "D5_pareto_ratio", "D5_no_brainer_rate", "D6_alpha_rank_max_pi", "D6_hodge_nti", "AuditA_fog_zero_leak"):
        assert expected in failed_ids, f"Missing expected failure {expected} in {failed_ids}"
    print(f"[PASS] Failure Detection Suite caught {len(failed_ids)} broken gates cleanly.")

    # 2b. Missing/malformed Audit A & Audit B evidence negative tests (Wave 17 P2-4 closure)
    neg_dir = root / "audit_neg"
    neg_dir.mkdir()
    fog_missing_leak = neg_dir / "fog_missing_leak.json"
    fog_missing_leak.write_text(json.dumps({"total_cases": 33, "passed_cases": 33}), encoding="utf-8")
    r_fml = eval_audit_fog(fog_missing_leak, DEFAULT_V34_GATES)
    assert r_fml["status"] != "PASS", f"Missing leakage_incidents must not PASS: {r_fml}"
    assert any(g["gate_id"] == "AuditA_fog_zero_leak" and g["status"] == "PENDING" for g in r_fml["gates"]), r_fml

    fog_dropped_leak = neg_dir / "fog_dropped_leak.json"
    fog_dropped_leak.write_text(json.dumps({
        "total_cases": 1, "passed_cases": 1,
        "cases": [{"perturbation": "P1_hidden_noncontact_mutate", "perturbed_tiles": "80", "divergences": "1", "static_pass": "1", "status": "FAIL"}],
    }), encoding="utf-8")
    r_fdl = eval_audit_fog(fog_dropped_leak, DEFAULT_V34_GATES)
    assert r_fdl["status"] == "FAIL", f"Failed hidden raw case must FAIL even with aggregate dropped: {r_fdl}"

    sym_missing = neg_dir / "sym_missing.json"
    sym_missing.write_text(json.dumps({"tiles_checked": 842, "abs_seat_bias": 0}), encoding="utf-8")
    r_sm = eval_audit_symmetry(sym_missing, DEFAULT_V34_GATES)
    assert r_sm["status"] != "PASS", f"Missing symmetry passed/violations must not PASS: {r_sm}"

    sym_str_false = neg_dir / "sym_str_false.json"
    sym_str_false.write_text(json.dumps({"tiles_checked": 842, "passed": "false", "violations": 0, "abs_seat_bias": 0}), encoding="utf-8")
    r_sf = eval_audit_symmetry(sym_str_false, DEFAULT_V34_GATES)
    assert r_sf["status"] == "FAIL", f"String 'false' for passed must FAIL: {r_sf}"

    # Wave 18 fail-closed checks (absent/invalid raw fields, mixed array, unfired positive control,
    # status-only, contradictory status, negative abs_seat_bias magnitude, malformed non-numeric bias).
    fog_absent_div = neg_dir / "fog_absent_div.json"
    fog_absent_div.write_text(json.dumps({"cases": [{"perturbation": "P1", "status": "PASS", "static_pass": "1"}]}), encoding="utf-8")
    assert eval_audit_fog(fog_absent_div, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_bad_raw = neg_dir / "fog_bad_raw.json"
    fog_bad_raw.write_text(json.dumps({"cases": [{"perturbation": "P1", "divergences": "not-measured", "static_pass": False, "status": "PASS"}]}), encoding="utf-8")
    assert eval_audit_fog(fog_bad_raw, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_mixed = neg_dir / "fog_mixed.json"
    fog_mixed.write_text(json.dumps({"leakage_incidents": 0, "total_cases": 1, "passed_cases": 1, "cases": [None, {"perturbation": "P1", "divergences": "1", "status": "FAIL"}]}), encoding="utf-8")
    assert eval_audit_fog(fog_mixed, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_unfired = neg_dir / "fog_unfired.json"
    fog_unfired.write_text(json.dumps({"leakage_incidents": 0, "total_cases": 1, "passed_cases": 1, "positive_controls_diverged": 0, "cases": [{"perturbation": "POSITIVE_CONTROL_visible_mutate", "divergences": "0", "static_pass": "1", "status": "PASS"}]}), encoding="utf-8")
    assert eval_audit_fog(fog_unfired, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_contra = neg_dir / "sym_contra.json"
    sym_contra.write_text(json.dumps({"tiles_checked": 842, "passed": True, "violations": 0, "abs_seat_bias": 0, "status": "FAIL"}), encoding="utf-8")
    assert eval_audit_symmetry(sym_contra, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_neg_mag = neg_dir / "sym_neg_mag.json"
    sym_neg_mag.write_text(json.dumps({"tiles_checked": 842, "passed": True, "violations": 0, "abs_seat_bias": -0.03}), encoding="utf-8")
    assert eval_audit_symmetry(sym_neg_mag, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_bad_bias = neg_dir / "sym_bad_bias.json"
    sym_bad_bias.write_text(json.dumps({"tiles_checked": 842, "passed": True, "violations": 0, "abs_seat_bias": "unmeasured"}), encoding="utf-8")
    assert eval_audit_symmetry(sym_bad_bias, DEFAULT_V34_GATES)["status"] == "FAIL"

    # Wave 19 crash & contradiction closures (P0 E3, P1 E1, P1 E2)
    fog_sup = neg_dir / "fog_superscript.json"
    fog_sup.write_text(json.dumps({"cases": [{"perturbation": "P1", "divergences": "\u00b2", "static_pass": True, "status": "PASS"}]}), encoding="utf-8")
    assert eval_audit_fog(fog_sup, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_list_root = neg_dir / "fog_list_root.json"
    fog_list_root.write_text(json.dumps(["bad", "root"]), encoding="utf-8")
    assert eval_audit_fog(fog_list_root, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_false_ctrl = neg_dir / "fog_false_ctrl.json"
    fog_false_ctrl.write_text(json.dumps({
        "leakage_incidents": 0, "total_cases": 1, "passed_cases": 1, "positive_controls_diverged": 7,
        "cases": [{"perturbation": "P1", "divergences": 0, "static_pass": True, "status": "PASS"}],
    }), encoding="utf-8")
    assert eval_audit_fog(fog_false_ctrl, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_neg_agg = neg_dir / "fog_neg_agg.json"
    fog_neg_agg.write_text(json.dumps({
        "leakage_incidents": -7, "total_cases": 1, "passed_cases": 1,
        "cases": [{"perturbation": "P1", "divergences": 0, "static_pass": True, "status": "PASS"}],
    }), encoding="utf-8")
    assert eval_audit_fog(fog_neg_agg, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_bad_tot = neg_dir / "fog_bad_tot.json"
    fog_bad_tot.write_text(json.dumps({
        "leakage_incidents": 0, "total_cases": "oops", "passed_cases": 1,
        "cases": [{"perturbation": "P1", "divergences": 0, "static_pass": True, "status": "PASS"}],
    }), encoding="utf-8")
    assert eval_audit_fog(fog_bad_tot, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_null_cases = neg_dir / "fog_null_cases.json"
    fog_null_cases.write_text(json.dumps({
        "leakage_incidents": 0, "total_cases": 2, "passed_cases": 2, "positive_controls_diverged": 1, "cases": None,
    }), encoding="utf-8")
    assert eval_audit_fog(fog_null_cases, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_list_root = neg_dir / "sym_list_root.json"
    sym_list_root.write_text(json.dumps(["bad"]), encoding="utf-8")
    assert eval_audit_symmetry(sym_list_root, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_huge_int = neg_dir / "sym_huge_int.json"
    sym_huge_int.write_text('{"tiles_checked": 842, "passed": true, "violations": 0, "abs_seat_bias": ' + ('9' * 401) + '}', encoding="utf-8")
    assert eval_audit_symmetry(sym_huge_int, DEFAULT_V34_GATES)["status"] == "FAIL"

    sym_disagree_bias = neg_dir / "sym_disagree_bias.json"
    sym_disagree_bias.write_text(json.dumps({"tiles_checked": 842, "passed": True, "violations": 0, "abs_seat_bias": 0.01, "seat_bias": -0.40}), encoding="utf-8")
    assert eval_audit_symmetry(sym_disagree_bias, DEFAULT_V34_GATES)["status"] == "FAIL"

    # Wave 20 serialization, domain & reconciliation closures (P0 E3, P1 E1, P1 Audit C/D, P2 E2)
    sym_surrogate = neg_dir / "sym_surrogate.json"
    sym_surrogate.write_text('{"tiles_checked":842,"violations":0,"passed":true,"abs_seat_bias":"\\ud83d"}', encoding="ascii")
    res_sur = evaluate_all(we, symmetry_audit_path=sym_surrogate, seat=0)
    j_sur, m_sur = write_outputs(res_sur, root / "out_surrogate")
    assert j_sur.stat().st_size > 0 and m_sur.stat().st_size > 0
    parsed_sur = json.loads(j_sur.read_text(encoding="utf-8"), parse_constant=lambda c: (_ for _ in ()).throw(ValueError(c)))
    assert next(a for a in parsed_sur["technical_audits"] if a["dimension"].startswith("Audit B"))["status"] == "FAIL"

    sym_inf = neg_dir / "sym_inf.json"
    sym_inf.write_text('{"tiles_checked":842,"violations":0,"passed":true,"abs_seat_bias":1e309}', encoding="ascii")
    res_inf = evaluate_all(we, symmetry_audit_path=sym_inf, seat=0)
    j_inf, m_inf = write_outputs(res_inf, root / "out_inf")
    assert j_inf.stat().st_size > 0 and m_inf.stat().st_size > 0
    parsed_inf = json.loads(j_inf.read_text(encoding="utf-8"), parse_constant=lambda c: (_ for _ in ()).throw(ValueError(c)))
    assert next(a for a in parsed_inf["technical_audits"] if a["dimension"].startswith("Audit B"))["status"] == "FAIL"

    sym_straddle = neg_dir / "sym_straddle.json"
    sym_straddle.write_text(json.dumps({"tiles_checked": 842, "passed": True, "violations": 0, "abs_seat_bias": 0.05, "seat_bias": -0.0500008}), encoding="utf-8")
    assert eval_audit_symmetry(sym_straddle, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_imp_ctrl = neg_dir / "fog_impossible_ctrl.json"
    fog_imp_ctrl.write_text(json.dumps({"total_cases": 1, "passed_cases": 1, "leakage_incidents": 0, "positive_controls_total": 7, "positive_controls_diverged": 7}), encoding="utf-8")
    assert eval_audit_fog(fog_imp_ctrl, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_hidden_disagree = neg_dir / "fog_hidden_disagree.json"
    fog_hidden_disagree.write_text(json.dumps({
        "leakage_incidents": 0, "total_cases": 2, "passed_cases": 2, "positive_controls_diverged": 1,
        "total_hidden_tiles_perturbed": 0,
        "cases": [
            {"perturbation": "P1_hidden_noncontact_mutate", "divergences": "0", "static_pass": "1", "status": "PASS", "perturbed_tiles": 8},
            {"perturbation": "POSITIVE_CONTROL_visible_mutate", "divergences": "2", "static_pass": "1", "status": "PASS", "perturbed_tiles": 2},
        ],
    }), encoding="utf-8")
    assert eval_audit_fog(fog_hidden_disagree, DEFAULT_V34_GATES)["status"] == "FAIL"

    cal_base = {
        "bayesian_scsa_full": {"siege_capture": {"brier": 0.1, "ece_10bin": 0.05}, "front_hold": {"brier": 0.1, "ece_10bin": 0.05}, "friendly_attrition": {"rmse": 0.1}},
        "lanchester_current": {"siege_capture": {"brier": 0.2, "ece_10bin": 0.1}, "front_hold": {"brier": 0.2, "ece_10bin": 0.1}, "friendly_attrition": {"rmse": 0.2}},
    }
    for tag, mutate in [
        ("neg_brier", lambda d: d["bayesian_scsa_full"]["siege_capture"].update({"brier": -0.5})),
        ("neg_rmse", lambda d: d["bayesian_scsa_full"]["friendly_attrition"].update({"rmse": -2.0})),
        ("neg_ece", lambda d: (d["bayesian_scsa_full"]["siege_capture"].update({"ece_10bin": -1.0}), d["bayesian_scsa_full"]["front_hold"].update({"ece_10bin": -1.0}))),
        ("wide_brier", lambda d: d["bayesian_scsa_full"]["siege_capture"].update({"brier": int("1" + "0" * 400)})),
    ]:
        cp = neg_dir / f"cal_{tag}.json"
        cd = json.loads(json.dumps(cal_base))
        mutate(cd)
        cp.write_text(json.dumps(cd), encoding="utf-8")
        assert eval_audit_calibration(cp, DEFAULT_V34_GATES)["status"] == "FAIL", f"Audit C {tag} must FAIL"

    for bad_cov in (0.75, 1.75):
        dp = neg_dir / f"qd_cov_{bad_cov}.json"
        dp.write_text(json.dumps({
            "archive": {
                "mode": "grid2d", "grid_bins": 8,
                "cells": {f"{i % 8},{i // 8}": {} for i in range(23)},
                "summary": {"filled": 23, "capacity": 64, "coverage": bad_cov},
            },
            "archetypes_summary": {"min_pairwise_bd_distance": 1.0, "archetypes": {"a": {}, "b": {}, "c": {}, "d": {}}},
        }), encoding="utf-8")
        assert eval_audit_map_elites(dp, DEFAULT_V34_GATES)["status"] == "FAIL", f"Audit D cov={bad_cov} must FAIL"

    # Wave 21 closures (P0 huge grid_bins, P1 Audit C missing head ECE, P1 Audit D dup elites & 2D-vs-3D sep, P2 Audit A unit-vs-tile)
    qd_huge_gb = neg_dir / "qd_huge_grid_bins.json"
    qd_huge_gb.write_text(
        '{"archive": {"mode": "grid2d", "grid_bins": ' + ('1' + '0' * 2200) + ', "cells": {"0,0": {}, "1,1": {}}, '
        '"summary": {"coverage": 0.5, "filled": 2, "capacity": 4}}, '
        '"archetypes_summary": {"min_pairwise_bd_distance": 1.0, "archetypes": {"a": {}, "b": {}, "c": {}, "d": {}}}}',
        encoding="ascii",
    )
    res_hgb = evaluate_all(we, map_elites_source=qd_huge_gb, seat=0)
    j_hgb, m_hgb = write_outputs(res_hgb, root / "out_huge_gb")
    assert j_hgb.stat().st_size > 0 and m_hgb.stat().st_size > 0
    parsed_hgb = json.loads(j_hgb.read_text(encoding="utf-8"), parse_constant=lambda c: (_ for _ in ()).throw(ValueError(c)))
    assert next(a for a in parsed_hgb["technical_audits"] if a["dimension"].startswith("Audit D"))["status"] == "FAIL"

    cal_miss_ece = neg_dir / "cal_missing_siege_ece.json"
    cd_me = json.loads(json.dumps(cal_base))
    del cd_me["bayesian_scsa_full"]["siege_capture"]["ece_10bin"]
    cal_miss_ece.write_text(json.dumps(cd_me), encoding="utf-8")
    res_me = eval_audit_calibration(cal_miss_ece, DEFAULT_V34_GATES)
    assert res_me["status"] == "PARTIAL_PASS" and next(g for g in res_me["gates"] if g["gate_id"] == "AuditC_ece")["status"] == "PENDING"

    qd_dup = neg_dir / "qd_dup_elites.json"
    qd_dup.write_text(json.dumps({
        "archive": {
            "mode": "grid2d", "grid_bins": 2,
            "cells": {
                "0,0": {"cell": "0,0", "bd": [0.1, 0.1, 0.5]},
                "1,1": {"cell": "0,0", "bd": [0.1, 0.1, 0.5]},
            },
            "summary": {"filled": 2, "capacity": 4, "coverage": 0.5},
        },
        "archetypes_summary": {"min_pairwise_bd_distance": 1.0, "archetypes": {"a": {}, "b": {}, "c": {}, "d": {}}},
    }), encoding="utf-8")
    assert eval_audit_map_elites(qd_dup, DEFAULT_V34_GATES)["status"] == "FAIL"

    qd_3d_spoof = neg_dir / "qd_3d_spoof.json"
    qd_3d_spoof.write_text(json.dumps({
        "archive": {
            "mode": "grid2d", "grid_bins": 2,
            "cells": {
                "0,0": {"cell": "0,0", "bd": [0.45, 0.25, 0.0]},
                "1,0": {"cell": "1,0", "bd": [0.55, 0.25, 0.65]},
                "0,1": {"cell": "0,1", "bd": [0.05, 0.85, 0.25]},
                "1,1": {"cell": "1,1", "bd": [0.90, 0.85, 0.90]},
            },
            "summary": {"filled": 4, "capacity": 4, "coverage": 1.0},
        },
        "archetypes_summary": {
            "archetypes": {
                "a": {"bd": [0.45, 0.25, 0.0]},
                "b": {"bd": [0.55, 0.25, 0.65]},
                "c": {"bd": [0.05, 0.85, 0.25]},
                "d": {"bd": [0.90, 0.85, 0.90]},
            },
            "min_pairwise_bd_distance": 0.6576473218982953,
        },
    }), encoding="utf-8")
    assert eval_audit_map_elites(qd_3d_spoof, DEFAULT_V34_GATES)["status"] == "FAIL"

    fog_crater = neg_dir / "fog_crater_unit_vs_tile.json"
    fog_crater.write_text(json.dumps({
        "total_cases": 1, "passed_cases": 1, "leakage_incidents": 0,
        "total_hidden_enemy_units_perturbed": 0,
        "cases": [{"perturbation": "compare_saves", "divergences": "0", "static_pass": "1", "status": "PASS", "perturbed_tiles": "1"}],
    }), encoding="utf-8")
    assert eval_audit_fog(fog_crater, DEFAULT_V34_GATES)["status"] == "PASS"

    # Wave 22 closures (partial descriptor, stale checkpoint archetypes, sparse duplicate roles, unrounded Dim 6 boundaries)
    qd_partial_bd = neg_dir / "qd_partial_bd.json"
    qd_partial_bd.write_text(json.dumps({
        "archive": {
            "mode": "grid2d", "grid_bins": 2,
            "cells": {
                "0,0": {"cell": "0,0", "genome": [0] * 8, "bd": [0.45, 0.25, 0.0], "fitness": 0.7},
                "1,0": {"cell": "1,0", "genome": [1] * 8, "bd": [0.55, 0.25, 0.65], "fitness": 0.7},
                "0,1": {"cell": "0,1", "genome": [2] * 8, "bd": [0.05, 0.85, 0.25], "fitness": 0.7},
                "1,1": {"cell": "1,1", "genome": [3] * 8, "bd": [0.90, 0.85, 0.90], "fitness": 0.7},
            },
            "summary": {"filled": 4, "capacity": 4, "coverage": 1.0},
        },
        "archetypes_summary": {
            "archetypes": {
                "continental_push": {"cell": "0,0", "genome": [0] * 8, "bd": [0.45, 0.25, 0.0], "fitness": 0.7},
                "defensive_depth": {"cell": "1,0", "genome": [1] * 8, "bd": [0.55, 0.25, 0.65], "fitness": 0.7},
                "maritime_flank": {"cell": "0,1", "genome": [2] * 8, "bd": [0.05, 0.85, 0.25], "fitness": 0.7},
                "coalition_support": {"cell": "1,1", "genome": [3] * 8, "fitness": 0.7},
            },
            "min_pairwise_bd_distance": 0.6576473218982953,
        },
    }), encoding="utf-8")
    r_pbd = eval_audit_map_elites(qd_partial_bd, DEFAULT_V34_GATES)
    assert r_pbd["status"] == "FAIL" and next(g for g in r_pbd["gates"] if g["gate_id"] == "AuditD_bd_separation")["status"] == "FAIL"

    qd_stale_ckpt = neg_dir / "qd_stale_ckpt"
    qd_stale_ckpt.mkdir()
    (qd_stale_ckpt / "archive.json").write_text(json.dumps({
        "mode": "grid2d", "grid_bins": 2,
        "cells": {
            "0,0": {"cell": "0,0", "genome": [9] * 8, "bd": [0.48, 0.25, 0.15], "fitness": 0.9},
            "1,0": {"cell": "1,0", "genome": [1] * 8, "bd": [0.52, 0.25, 0.70], "fitness": 0.7},
            "0,1": {"cell": "0,1", "genome": [2] * 8, "bd": [0.25, 0.75, 0.25], "fitness": 0.7},
            "1,1": {"cell": "1,1", "genome": [3] * 8, "bd": [0.75, 0.75, 0.90], "fitness": 0.7},
        },
        "summary": {"filled": 4, "capacity": 4, "coverage": 1.0},
    }), encoding="utf-8")
    (qd_stale_ckpt / "archetypes.json").write_text(json.dumps({
        "archetypes": {
            "continental_push": {"cell": "1,0", "genome": [1] * 8, "bd": [0.75, 0.25, 0.70], "fitness": 0.7},
            "defensive_depth": {"cell": "0,0", "genome": [0] * 8, "bd": [0.25, 0.25, 0.15], "fitness": 0.7},
            "maritime_flank": {"cell": "1,1", "genome": [3] * 8, "bd": [0.75, 0.75, 0.90], "fitness": 0.7},
            "coalition_support": {"cell": "0,1", "genome": [2] * 8, "bd": [0.25, 0.75, 0.25], "fitness": 0.7},
        },
        "min_pairwise_bd_distance": 0.5,
    }), encoding="utf-8")
    r_stale = eval_audit_map_elites(qd_stale_ckpt, DEFAULT_V34_GATES)
    assert r_stale["status"] == "FAIL" and next(g for g in r_stale["gates"] if g["gate_id"] == "AuditD_bd_separation")["status"] == "FAIL"

    qd_sparse = neg_dir / "qd_sparse_two"
    qd_sparse.mkdir()
    c00 = {"cell": "0,0", "genome": [0] * 8, "bd": [0.20, 0.20, 0.5], "fitness": 0.5}
    c11 = {"cell": "1,1", "genome": [1] * 8, "bd": [0.80, 0.80, 0.5], "fitness": 0.6}
    (qd_sparse / "archive.json").write_text(json.dumps({
        "mode": "grid2d", "grid_bins": 2,
        "cells": {"0,0": c00, "1,1": c11},
        "summary": {"filled": 2, "capacity": 4, "coverage": 0.5},
    }), encoding="utf-8")
    (qd_sparse / "archetypes.json").write_text(json.dumps({
        "archetypes": {"continental_push": c00, "defensive_depth": c00, "maritime_flank": c11, "coalition_support": c00},
        "min_pairwise_bd_distance": 0.0,
    }), encoding="utf-8")
    r_sparse = eval_audit_map_elites(qd_sparse, DEFAULT_V34_GATES)
    g_sparse_arch = next(g for g in r_sparse["gates"] if g["gate_id"] == "AuditD_archetypes")
    assert g_sparse_arch["status"] == "FAIL" and g_sparse_arch["observed"] == 2 and r_sparse["metrics"]["role_assignments"] == 4

    d6_outside = neg_dir / "d6_outside_round_boundary.json"
    d6_outside.write_text(json.dumps({
        "alpha_rank": {"pi": [0.45002, 0.04998, 0.25, 0.25]},
        "hodge": {"nti": 0.09998},
    }), encoding="utf-8")
    r_d6_out = eval_dim6_counterplay_and_recovery(we, d6_outside, None, None, DEFAULT_V34_GATES, 0)
    d6_out_by_id = {g["gate_id"]: g["status"] for g in r_d6_out["gates"]}
    assert d6_out_by_id["D6_alpha_rank_max_pi"] == "FAIL"
    assert d6_out_by_id["D6_alpha_rank_min_pi"] == "FAIL"
    assert d6_out_by_id["D6_hodge_nti"] == "FAIL"

    d6_inside = neg_dir / "d6_inside_round_boundary.json"
    d6_inside.write_text(json.dumps({
        "alpha_rank": {"pi": [0.44998, 0.05002, 0.25, 0.25]},
        "hodge": {"nti": 0.10002},
    }), encoding="utf-8")
    r_d6_in = eval_dim6_counterplay_and_recovery(we, d6_inside, None, None, DEFAULT_V34_GATES, 0)
    d6_in_by_id = {g["gate_id"]: g["status"] for g in r_d6_in["gates"]}
    assert d6_in_by_id["D6_alpha_rank_max_pi"] == "PASS"
    assert d6_in_by_id["D6_alpha_rank_min_pi"] == "PASS"
    assert d6_in_by_id["D6_hodge_nti"] == "PASS"
    return neg_dir
