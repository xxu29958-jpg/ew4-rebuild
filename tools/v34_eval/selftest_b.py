"""v34_gameplay_eval synthetic self-test suite — Part B (Waves 23-32)."""
from __future__ import annotations

import json
from pathlib import Path
from typing import Tuple

from .audits_and_report import _headline_metric
from .common import DEFAULT_V34_GATES, _unrounded_we
from .dim1_to_4 import eval_dim1_skill_trace, eval_dim4_war_pacing
from .dim6_recovery import eval_dim6_counterplay_and_recovery
from .dim7_replayability import eval_dim7_replayability
from .dim8_to_9 import eval_dim8_emergent_narrative
from .pipeline import evaluate_all


def run_selftest_part_b(we, root: Path, neg_dir: Path) -> Tuple[Path, Path]:
    # Wave 23 closure: round-aligned blunder recovery (R1..R6 clean vs R4..R6 resumed branch)
    br_aligned_manifest = neg_dir / "br_round_aligned.json"
    br_aligned_manifest.write_text(json.dumps({
        "triplets": [{
            "seat": 0,
            "clean_dir": {"seat": 0, "seed": "1806", "score": 100.0, "rounds": [1, 2, 3, 4, 5, 6], "power_curve": [500.0, 500.0, 500.0, 600.0, 500.0, 500.0]},
            "blunder_local_dir": {"seat": 0, "seed": "1806", "score": 110.0, "rounds": [4, 5, 6], "power_curve": [400.0, 480.0, 490.0]},
            "blunder_enhanced_dir": {"seat": 0, "seed": "1806", "score": 260.0, "rounds": [4, 5, 6], "power_curve": [400.0, 520.0, 620.0]},
        }],
    }), encoding="utf-8")
    # At common round 4, gap = 600 - 400 = 200 (whereas positional index 0 would compare R1=500 vs R4=400 -> gap=100!).
    # recovery_gain = 260 - 110 = 150 -> exact same-round elasticity = 150 / 200 = 0.75 (not 1.50!).
    r_br_al = eval_dim6_counterplay_and_recovery(
        we, None, None, br_aligned_manifest, {**DEFAULT_V34_GATES, "d6_min_recovery_elasticity": 1.0}, 0
    )
    assert next(g for g in r_br_al["gates"] if g["gate_id"] == "D6_blunder_recovery")["status"] == "FAIL"

    # Wave 26 closures: sourceless transient export without round-keyed series vs verified series, and absent narrative headline vs measured zero
    br_unverifiable = neg_dir / "br_unverifiable_w24.json"
    br_unverifiable.write_text(json.dumps({
        "blunder_recovery": {
            "precision_mode": "float64_unrounded",
            "transient_alignment": "common_round",
            "n_cases": 1,
            "mean_recovery_elasticity": 5.170802077322557,
            "enhanced_survival_rate": 1.0,
            "cases": [{
                "precision_mode": "float64_unrounded",
                "transient_alignment": "common_round",
                "seat": 0, "seed": "1806",
                "clean_score": 362.2, "blunder_local_score": 602.9, "blunder_enhanced_score": 1050.95,
                "clean_final_cities": 28, "blunder_local_final_cities": 29, "blunder_enhanced_final_cities": 33,
                "clean_survived": True, "local_survived": True, "enhanced_survived": True,
                "blunder_damage_local": -240.7, "blunder_damage_enhanced": -688.75,
                "recovery_gain_enhanced_vs_local": 448.05,
                "blunder_effective": False,
                "recovery_elasticity": 5.170802077322557,
                "trough_recovery_enhanced": 0.2318,
            }],
        }
    }), encoding="utf-8")
    r_br_unv = eval_dim6_counterplay_and_recovery(
        we, None, None, br_unverifiable, {**DEFAULT_V34_GATES, "d6_min_recovery_elasticity": 4.5}, 0
    )
    g_br_unv = next(g for g in r_br_unv["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_br_unv["status"] == "FAIL" and g_br_unv["observed"] is None, g_br_unv

    # Wave 27 closure: stale blunder_effective=false with clean_score > blunder_local_score must fail closed
    br_crossover = neg_dir / "br_crossover_tamper.json"
    br_crossover.write_text(json.dumps({
        "blunder_recovery": {
            "precision_mode": "float64_unrounded",
            "transient_alignment": "common_round",
            "n_cases": 1,
            "mean_recovery_elasticity": 448.05 / 106.45,
            "enhanced_survival_rate": 1.0,
            "cases": [{
                "precision_mode": "float64_unrounded",
                "transient_alignment": "common_round",
                "seat": 0, "seed": "1806",
                "clean_score": 1050.95, "blunder_local_score": 602.9, "blunder_enhanced_score": 1050.95,
                "blunder_effective": False,
                "recovery_elasticity": 448.05 / 106.45,
                "clean_power_by_round": {"8": 430.0},
                "blunder_local_power_by_round": {"8": 323.55},
                "shared_rounds": [8],
                "max_gap_round": 8,
                "transient_gap": 106.45,
            }],
        }
    }), encoding="utf-8")
    r_br_cross = eval_dim6_counterplay_and_recovery(
        we, None, None, br_crossover, {**DEFAULT_V34_GATES, "d6_min_recovery_elasticity": 4.0}, 0
    )
    g_br_cross = next(g for g in r_br_cross["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_br_cross["status"] == "FAIL" and g_br_cross["observed"] is None, g_br_cross

    d8_absent = eval_dim8_emergent_narrative(
        {"narrative_telemetry_present": False, "commander_career_arcs": 0, "force_preserved_events": 0, "veteran_regiment_lineages": 0},
        [], DEFAULT_V34_GATES,
    )
    assert d8_absent["status"] == "PENDING" and _headline_metric(d8_absent) == "arc_cont=PENDING, arcs=PENDING, preserved=PENDING, dip=PENDING, vet=PENDING"
    d8_meas_zero = eval_dim8_emergent_narrative(
        {"narrative_telemetry_present": True, "causal_arc_continuity": 1.0, "commander_career_arcs": 12, "force_preserved_events": 0, "diplomatic_consequence_rate": 0.7321, "veteran_regiment_lineages": 377},
        [], DEFAULT_V34_GATES,
    )
    g_fp0 = next(g for g in d8_meas_zero["gates"] if g["gate_id"] == "D8_force_preserved")
    assert g_fp0["status"] == "FAIL" and g_fp0["observed"] == 0 and "preserved=0" in _headline_metric(d8_meas_zero)

    # Wave 29 closures: W28-1 (stale legacy batch mean), W28-2 (producer envelope with null/omitted cases),
    # and W28-3 (legacy 4-decimal explicit zero-gain score override with restored source folders).
    for bad_name, bad_payload in [
        ("w28_2_null_w23", {"blunder_recovery": {"n_cases": 3, "mean_recovery_elasticity": 2.2557, "enhanced_survival_rate": 1.0, "cases": None}}),
        ("w28_2_omitted_w23", {"blunder_recovery": {"n_cases": 3, "mean_recovery_elasticity": 2.2557, "enhanced_survival_rate": 1.0}}),
        ("w28_2_null_w24", {"blunder_recovery": {"precision_mode": "float64_unrounded", "transient_alignment": "common_round", "n_cases": 3, "mean_recovery_elasticity": 1.9351395513611755, "enhanced_survival_rate": 1.0, "cases": None}}),
        ("w28_2_omitted_w24", {"blunder_recovery": {"precision_mode": "float64_unrounded", "transient_alignment": "common_round", "n_cases": 3, "mean_recovery_elasticity": 1.9351395513611755, "enhanced_survival_rate": 1.0}}),
    ]:
        bp = neg_dir / f"{bad_name}.json"
        bp.write_text(json.dumps(bad_payload), encoding="utf-8")
        rb = eval_dim6_counterplay_and_recovery(we, None, None, bp, DEFAULT_V34_GATES, 0)
        gb = next(g for g in rb["gates"] if g["gate_id"] == "D6_blunder_recovery")
        assert gb["status"] == "FAIL" and gb["observed"] is None, (bad_name, gb)

    w29_src = neg_dir / "w29_src"
    for sub_n, r_list, p_list, c_fin, s_fin in [
        ("clean", [1, 2], [400.0, 500.0], 4, 200),
        ("local", [2], [350.0], 3, 100),
        ("enh", [2], [550.0], 5, 300),
    ]:
        sd = w29_src / sub_n
        sd.mkdir(parents=True)
        (sd / "experiment.tsv").write_text("seat\tseed\n0\t1806\n", encoding="utf-8")
        r_lines = ["round\tseat\tcities\tstrength\tgold\tindustry\tdefeated"]
        for idx_r, rn in enumerate(r_list):
            c_v = int(p_list[idx_r] // 100)
            s_v = int(round((p_list[idx_r] - 100.0 * c_v) / 0.15))
            r_lines.append(f"{rn}\t0\t{c_v}\t{s_v}\t0\t0\t0")
        (sd / "rounds.tsv").write_text("\n".join(r_lines) + "\n", encoding="utf-8")

    # W28-1: legacy 2-case batch retaining stale 3-case mean must FAIL/null
    w28_1_stale = neg_dir / "w28_1_stale_legacy_mean.json"
    w28_1_stale.write_text(json.dumps({
        "blunder_recovery": {
            "n_cases": 2,
            "mean_recovery_elasticity": 2.2557,
            "enhanced_survival_rate": 1.0,
            "cases": [
                {
                    "seat": 0, "seed": "1805",
                    "clean_score": 200.0, "blunder_local_score": 100.0, "blunder_enhanced_score": 250.0,
                    "blunder_damage_local": 100.0, "blunder_damage_enhanced": -50.0, "recovery_gain_enhanced_vs_local": 150.0,
                    "enhanced_survived": True, "blunder_effective": True, "recovery_elasticity": 1.5,
                    "clean_folder": str(w29_src / "clean"), "blunder_local_folder": str(w29_src / "local"), "blunder_enhanced_folder": str(w29_src / "enh"),
                },
                {
                    "seat": 0, "seed": "1806",
                    "clean_score": 100.0, "blunder_local_score": 100.0, "blunder_enhanced_score": 300.0,
                    "blunder_damage_local": 0.0, "blunder_damage_enhanced": -200.0, "recovery_gain_enhanced_vs_local": 200.0,
                    "enhanced_survived": True, "blunder_effective": False, "recovery_elasticity": 4.0,
                    "clean_folder": str(w29_src / "clean"), "blunder_local_folder": str(w29_src / "local"), "blunder_enhanced_folder": str(w29_src / "enh"),
                },
            ],
        }
    }), encoding="utf-8")
    r_w28_1 = eval_dim6_counterplay_and_recovery(we, None, None, w28_1_stale, DEFAULT_V34_GATES, 0)
    g_w28_1 = next(g for g in r_w28_1["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w28_1["status"] == "FAIL" and g_w28_1["observed"] is None, g_w28_1

    # W28-3: legacy 4-decimal export with explicit zero-gain score override + restored source folders must preserve 0.0
    w28_3_zero = neg_dir / "w28_3_zero_gain_legacy.json"
    w28_3_zero.write_text(json.dumps({
        "blunder_recovery": {
            "n_cases": 1,
            "mean_recovery_elasticity": 0.0,
            "enhanced_survival_rate": 1.0,
            "cases": [{
                "seat": 0, "seed": "1806",
                "clean_score": 100.0, "blunder_local_score": 100.0, "blunder_enhanced_score": 100.0,
                "blunder_damage_local": 0.0, "blunder_damage_enhanced": 0.0, "recovery_gain_enhanced_vs_local": 0.0,
                "enhanced_survived": True, "blunder_effective": False, "recovery_elasticity": 0.0,
                "clean_folder": str(w29_src / "clean"), "blunder_local_folder": str(w29_src / "local"), "blunder_enhanced_folder": str(w29_src / "enh"),
            }],
        }
    }), encoding="utf-8")
    r_w28_3 = eval_dim6_counterplay_and_recovery(we, None, None, w28_3_zero, DEFAULT_V34_GATES, 0)
    g_w28_3 = next(g for g in r_w28_3["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w28_3["status"] == "FAIL" and g_w28_3["observed"] == 0.0, g_w28_3
    assert r_w28_3["metrics"]["blunder_recovery"]["cases"][0]["blunder_enhanced_score"] == 100.0

    # Wave 30 closures: W29-1 (cross-seed / cross-checkpoint recovery triplet), W29-2 (contradictory doctrine_entropy_retention_ratio),
    # and W29-3 (metadata-only partial campaign transfer preserving missing_round_identity -> PENDING).
    w29_other = neg_dir / "w29_other_1806"
    w29_other.mkdir(parents=True)
    (w29_other / "experiment.tsv").write_text("seat\tseed\n0\t9999\n", encoding="utf-8")
    (w29_other / "initial.ew4save").write_bytes(b"DIFF_CHECKPOINT")
    (w29_other / "rounds.tsv").write_text("round\tseat\tcities\tstrength\tgold\tindustry\tdefeated\n2\t0\t8\t500\t0\t0\t0\n", encoding="utf-8")
    w29_1_manifest = neg_dir / "w29_1_cross_seed_manifest.json"
    w29_1_manifest.write_text(json.dumps({
        "triplets": [{
            "seed": 1806, "seat": 0,
            "clean_dir": str(w29_src / "clean"),
            "blunder_local_dir": str(w29_src / "local"),
            "blunder_enhanced_dir": str(w29_other),
        }]
    }), encoding="utf-8")
    r_w29_1 = eval_dim6_counterplay_and_recovery(we, None, None, w29_1_manifest, DEFAULT_V34_GATES, 0)
    g_w29_1 = next(g for g in r_w29_1["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w29_1["status"] == "FAIL" and g_w29_1["observed"] is None, g_w29_1

    w29_2_stale_ret = neg_dir / "w29_2_stale_retention.json"
    w29_2_stale_ret.write_text(json.dumps({
        "precision_mode": "float64_unrounded",
        "n_seeds": 2,
        "focal_captured_city_jaccard_distance": 0.68,
        "global_captured_city_jaccard_distance": 0.55,
        "global_city_milestone_levenshtein": 0.85,
        "doctrine_entropy_retention_ratio": 0.9879477613675017,
        "entropy_retention_curve": {
            "R1": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 0.90625},
            "R36": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 0.59375},
        },
    }), encoding="utf-8")
    r_w29_2 = eval_dim7_replayability(we, w29_2_stale_ret, DEFAULT_V34_GATES, 0)
    assert r_w29_2["status"] == "FAIL" and all(g["observed"] is None for g in r_w29_2["gates"]), r_w29_2

    w29_meta = neg_dir / "w29_meta_only"
    for sub_m in ("clean", "local", "enh"):
        md_p = w29_meta / sub_m
        md_p.mkdir(parents=True)
        (md_p / "experiment.tsv").write_text("seat\tseed\n0\t1806\n", encoding="utf-8")
    w29_3_export = neg_dir / "w29_3_meta_transfer.json"
    w29_3_export.write_text(json.dumps({
        "blunder_recovery": {
            "precision_mode": "float64_unrounded",
            "transient_alignment": "missing_round_identity",
            "n_cases": 1,
            "mean_recovery_elasticity": None,
            "enhanced_survival_rate": 1.0,
            "cases": [{
                "precision_mode": "float64_unrounded",
                "transient_alignment": "missing_round_identity",
                "seat": 0, "seed": "1806",
                "clean_score": 362.2, "blunder_local_score": 602.9, "blunder_enhanced_score": 1050.95,
                "blunder_damage_local": -240.7, "blunder_damage_enhanced": -688.75, "recovery_gain_enhanced_vs_local": 448.05,
                "enhanced_survived": True, "blunder_effective": False, "recovery_elasticity": None,
                "clean_folder": str(w29_meta / "clean"),
                "blunder_local_folder": str(w29_meta / "local"),
                "blunder_enhanced_folder": str(w29_meta / "enh"),
            }],
        }
    }), encoding="utf-8")
    r_w29_3 = eval_dim6_counterplay_and_recovery(we, None, None, w29_3_export, DEFAULT_V34_GATES, 0)
    g_w29_3 = next(g for g in r_w29_3["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w29_3["status"] == "PENDING" and g_w29_3["observed"] is None, g_w29_3

    # Wave 31 closures: W30-1 (manifest default seat inheritance + per-row override),
    # W30-2 (repeated campaign identity in blunder_recovery), and W30-3 (checkpoint curve vs case_dirs telemetry).
    w30_inherit_wrong = neg_dir / "w30_1_inherit_wrong_seat.json"
    w30_inherit_wrong.write_text(json.dumps({
        "seat": 4,
        "triplets": [{
            "seed": 1806,
            "clean_dir": str(w29_src / "clean"),
            "blunder_local_dir": str(w29_src / "local"),
            "blunder_enhanced_dir": str(w29_src / "enh"),
        }],
    }), encoding="utf-8")
    r_w30_1_bad = eval_dim6_counterplay_and_recovery(we, None, None, w30_inherit_wrong, DEFAULT_V34_GATES, None)
    g_w30_1_bad = next(g for g in r_w30_1_bad["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w30_1_bad["status"] == "FAIL" and g_w30_1_bad["observed"] is None, g_w30_1_bad

    w30_override_ok = neg_dir / "w30_1_override_seat0.json"
    w30_override_ok.write_text(json.dumps({
        "seat": 4,
        "triplets": [{
            "seed": 1806,
            "seat": 0,
            "clean_dir": str(w29_src / "clean"),
            "blunder_local_dir": str(w29_src / "local"),
            "blunder_enhanced_dir": str(w29_src / "enh"),
        }],
    }), encoding="utf-8")
    r_w30_1_ok = eval_dim6_counterplay_and_recovery(
        we, None, None, w30_override_ok, {**DEFAULT_V34_GATES, "d6_min_recovery_elasticity": 0.0}, None
    )
    g_w30_1_ok = next(g for g in r_w30_1_ok["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w30_1_ok["status"] == "PASS" and g_w30_1_ok["observed"] == 0.0, g_w30_1_ok

    w30_dup_manifest = neg_dir / "w30_2_dup_manifest.json"
    w30_dup_manifest.write_text(json.dumps({
        "seat": 0,
        "triplets": [
            {"seed": 1806, "clean_dir": str(w29_src / "clean"), "blunder_local_dir": str(w29_src / "local"), "blunder_enhanced_dir": str(w29_src / "enh")},
            {"seed": 1806, "clean_dir": str(w29_src / "clean"), "blunder_local_dir": str(w29_src / "local"), "blunder_enhanced_dir": str(w29_src / "enh")},
        ],
    }), encoding="utf-8")
    r_w30_2_m = eval_dim6_counterplay_and_recovery(we, None, None, w30_dup_manifest, DEFAULT_V34_GATES, None)
    g_w30_2_m = next(g for g in r_w30_2_m["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w30_2_m["status"] == "FAIL" and g_w30_2_m["observed"] is None, g_w30_2_m

    w30_dup_export = neg_dir / "w30_2_dup_export.json"
    w30_dup_export.write_text(json.dumps({
        "blunder_recovery": {
            "precision_mode": "float64_unrounded",
            "transient_alignment": "common_round",
            "n_cases": 2,
            "mean_recovery_elasticity": 4.0,
            "enhanced_survival_rate": 1.0,
            "cases": [
                {
                    "precision_mode": "float64_unrounded", "transient_alignment": "common_round",
                    "seat": 0, "seed": "1806",
                    "clean_score": 500.0, "blunder_local_score": 300.0, "blunder_enhanced_score": 1100.0,
                    "enhanced_survived": True, "blunder_effective": True, "recovery_elasticity": 4.0,
                },
                {
                    "precision_mode": "float64_unrounded", "transient_alignment": "common_round",
                    "seat": 0, "seed": "1806",
                    "clean_score": 500.0, "blunder_local_score": 300.0, "blunder_enhanced_score": 1100.0,
                    "enhanced_survived": True, "blunder_effective": True, "recovery_elasticity": 4.0,
                },
            ],
        }
    }), encoding="utf-8")
    r_w30_2_e = eval_dim6_counterplay_and_recovery(we, None, None, w30_dup_export, DEFAULT_V34_GATES, None)
    g_w30_2_e = next(g for g in r_w30_2_e["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w30_2_e["status"] == "FAIL" and g_w30_2_e["observed"] is None, g_w30_2_e

    # Wave 32 closures: W31-1 (skill_trace missing top-tier run / missing declared seed),
    # W31-2 (partial telemetry without cities.tsv reconciling theater-metrics.tsv independently),
    # and W31-3 (cross-seat same-seed replayability cohort rejected as n_seeds=1).
    w31_st_unequal = neg_dir / "w31_1_st_unequal.json"
    w31_st_unequal.write_text(json.dumps({
        "skill_trace": {
            "precision_mode": "float64_unrounded",
            "n_tiers": 2,
            "tiers": [
                {"tier_idx": 0, "tier_name": "T0", "n_runs": 2, "mean_score": 200.0, "scores_by_seed": {"0:1820": 100.0, "0:1823": 300.0}},
                {"tier_idx": 1, "tier_name": "T1", "n_runs": 1, "mean_score": 250.0, "scores_by_seed": {"0:1820": 250.0}},
            ],
            "ols_slope_beta": 50.0,
            "spearman_rho_tier_means": 1.0,
            "top_vs_bottom": {"matched_pairs": 1, "win_rate": 1.0, "wilcoxon_p_one_sided": 0.5},
        }
    }), encoding="utf-8")
    r_w31_1 = eval_dim1_skill_trace(we, w31_st_unequal, DEFAULT_V34_GATES, None)
    assert r_w31_1["status"] == "FAIL" and all(g["observed"] is None for g in r_w31_1["gates"]), r_w31_1

    w31_rep_a = neg_dir / "w31_rep_1805"
    w31_rep_b = neg_dir / "w31_rep_1807_no_cities"
    w31_rep_a.mkdir(parents=True)
    w31_rep_b.mkdir(parents=True)
    (w31_rep_a / "experiment.tsv").write_text("seat\tseed\n0\t1805\n", encoding="utf-8")
    (w31_rep_b / "experiment.tsv").write_text("seat\tseed\n0\t1807\n", encoding="utf-8")
    (w31_rep_a / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\tstep\n2\t5001\t1\t0\t10\n", encoding="utf-8")
    # Deliberately omit cities.tsv in w31_rep_b while providing rounds.tsv and theater-metrics.tsv in both!
    for rp_d, doc_early, doc_r12 in [(w31_rep_a, "continental_push", "continental_push"), (w31_rep_b, "maritime_flank", "continental_push")]:
        (rp_d / "rounds.tsv").write_text(
            "round\tseat\tsector\ttarget\n1\t0\t6\t6800\n2\t0\t6\t6800\n6\t0\t6\t6800\n12\t0\t6\t6800\n", encoding="utf-8"
        )
        (rp_d / "theater-metrics.tsv").write_text(
            f"round\tseat\tdoctrine\n1\t0\t{doc_early}\n2\t0\t{doc_early}\n6\t0\t{doc_early}\n12\t0\t{doc_r12}\n", encoding="utf-8"
        )
    # True doctrine entropy across 2 runs for seat 0: R1=1.0, R2=1.0, R6=1.0, R12=0.0 -> ratio=0.0
    w31_2_truth = neg_dir / "w31_2_partial_truth.json"
    w31_2_truth.write_text(json.dumps({
        "precision_mode": "float64_unrounded",
        "case_dirs": [str(w31_rep_a), str(w31_rep_b)],
        "n_seeds": 2,
        "seat": 0,
        "focal_captured_city_jaccard_distance": 0.90,
        "global_captured_city_jaccard_distance": 0.90,
        "global_city_milestone_levenshtein": 0.90,
        "opening_axis_jsd": 0.0,
        "focal_opening_sector_jsd": 0.0,
        "focal_opening_target_jsd": 0.0,
        "doctrine_entropy_retention_ratio": 0.0,
        "entropy_retention_curve": {
            "R1": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 1.0, "diverse_doctrine_nations": 1, "mean_focus_sector_entropy_bits": 0.0, "diverse_focus_sector_nations": 0, "mean_target_entropy_bits": 0.0, "diverse_target_nations": 0},
            "R2": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 1.0, "diverse_doctrine_nations": 1, "mean_focus_sector_entropy_bits": 0.0, "diverse_focus_sector_nations": 0, "mean_target_entropy_bits": 0.0, "diverse_target_nations": 0},
            "R6": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 1.0, "diverse_doctrine_nations": 1, "mean_focus_sector_entropy_bits": 0.0, "diverse_focus_sector_nations": 0, "mean_target_entropy_bits": 0.0, "diverse_target_nations": 0},
            "R12": {"seeds_reaching_round": 2, "mean_doctrine_entropy_bits": 0.0, "diverse_doctrine_nations": 0, "mean_focus_sector_entropy_bits": 0.0, "diverse_focus_sector_nations": 0, "mean_target_entropy_bits": 0.0, "diverse_target_nations": 0},
        },
    }), encoding="utf-8")
    r_w31_2_ok = eval_dim7_replayability(we, w31_2_truth, DEFAULT_V34_GATES, None)
    g_w31_2_doc = next(g for g in r_w31_2_ok["gates"] if g["gate_id"] == "D7_doctrine_retention")
    g_w31_2_city = next(g for g in r_w31_2_ok["gates"] if g["gate_id"] == "D7_focal_city_jaccard")
    assert g_w31_2_doc["status"] == "FAIL" and g_w31_2_doc["observed"] == 0.0, g_w31_2_doc
    assert g_w31_2_city["status"] == "PENDING" and g_w31_2_city["observed"] is None, g_w31_2_city

    w31_2_spoof = neg_dir / "w31_2_partial_spoof.json"
    spoof_obj = json.loads(w31_2_truth.read_text(encoding="utf-8"))
    spoof_obj["entropy_retention_curve"]["R12"]["mean_doctrine_entropy_bits"] = 1.0
    spoof_obj["doctrine_entropy_retention_ratio"] = 1.0
    w31_2_spoof.write_text(json.dumps(spoof_obj), encoding="utf-8")
    r_w31_2_bad = eval_dim7_replayability(we, w31_2_spoof, DEFAULT_V34_GATES, None)
    assert r_w31_2_bad["status"] == "FAIL" and all(g["observed"] is None for g in r_w31_2_bad["gates"]), r_w31_2_bad
    assert not r_w31_2_bad["metrics"].get("entropy_retention_curve"), r_w31_2_bad

    w31_cs_dir = neg_dir / "w31_cross_seat_rep"
    for cs_name, cs_seat in [("fra_1830", 0), ("aus_1830", 2)]:
        csd = w31_cs_dir / cs_name
        csd.mkdir(parents=True)
        (csd / "experiment.tsv").write_text(f"seat\tseed\n{cs_seat}\t1830\n", encoding="utf-8")
        (csd / "rounds.tsv").write_text("round\tseat\tsector\ttarget\n1\t0\t6\t6800\n", encoding="utf-8")
        (csd / "timing.tsv").write_text("round\tplanning_ticks\n1\t10\n", encoding="utf-8")
        (csd / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\tstep\n", encoding="utf-8")
    r_w31_3 = eval_dim7_replayability(we, w31_cs_dir, DEFAULT_V34_GATES, None)
    assert r_w31_3["status"] == "FAIL" and all(g["observed"] is None for g in r_w31_3["gates"]), r_w31_3
    assert r_w31_3["metrics"].get("n_seeds") == 1 and r_w31_3["metrics"].get("n_seats") == 2, r_w31_3
    # Wave 61 (W60-4): applicable >= R26 cohort member with unverified late_choke_ratio defers D4_min_late_choke; short < R26 run excluded
    r_w61_defer = eval_dim4_war_pacing(None, [
        {"seat": 0, "played_rounds": 36, "late_choke_ratio": 0.4688, "_has_timing_tsv": True, "_has_cities_tsv": True},
        {"seat": 0, "played_rounds": 36, "late_choke_ratio": None, "_has_timing_tsv": True, "_has_cities_tsv": True},
    ], {**DEFAULT_V34_GATES, "d4_min_late_choke_ratio": 0.468})
    g_w61_d = next(g for g in r_w61_defer["gates"] if g["gate_id"] == "D4_min_late_choke")
    assert g_w61_d["status"] == "PENDING" and g_w61_d["observed"] is None, g_w61_d
    r_w61_short = eval_dim4_war_pacing(None, [
        {"seat": 0, "played_rounds": 16, "late_choke_ratio": None, "_has_timing_tsv": True, "_has_cities_tsv": True},
        {"seat": 0, "played_rounds": 36, "late_choke_ratio": 0.4672, "_has_timing_tsv": True, "_has_cities_tsv": True},
    ], {**DEFAULT_V34_GATES, "d4_min_late_choke_ratio": 0.468})
    g_w61_s = next(g for g in r_w61_short["gates"] if g["gate_id"] == "D4_min_late_choke")
    assert g_w61_s["status"] == "FAIL" and abs(float(g_w61_s["observed"]) - 0.4672) < 1e-6, g_w61_s
    bounded = eval_dim4_war_pacing(None, [
        {"played_rounds": None, "played_rounds_upper_bound": 20},
        {"played_rounds": 36, "late_choke_ratio": 0.4672}], dict(DEFAULT_V34_GATES))
    assert next(g for g in bounded["gates"] if g["gate_id"] == "D4_min_late_choke")["observed"] == 0.4672

    # Wave 62 (W61-3, W61-4): ineligible < R26 run missing timing.tsv or carrying continuation late_choke_ratio never alters D4_min_late_choke
    r_w62_mix = eval_dim4_war_pacing(None, [
        {"seat": 0, "played_rounds": 16, "late_choke_ratio": None, "_has_timing_tsv": False, "_has_rounds_tsv": True, "_has_cities_tsv": True},
        {"seat": 0, "played_rounds": 1, "late_choke_ratio": 0.0, "_has_timing_tsv": True, "_has_rounds_tsv": True, "_has_cities_tsv": True},
        {"seat": 0, "played_rounds": 36, "late_choke_ratio": 0.4672, "_has_timing_tsv": True, "_has_rounds_tsv": True, "_has_cities_tsv": True},
    ], DEFAULT_V34_GATES)
    g_w62_m = next(g for g in r_w62_mix["gates"] if g["gate_id"] == "D4_min_late_choke")
    assert g_w62_m["status"] == "PASS" and abs(float(g_w62_m["observed"]) - 0.4672) < 1e-6, g_w62_m
    r_w62_all_short = eval_dim4_war_pacing(None, [
        {"seat": 0, "played_rounds": 1, "late_choke_ratio": 20.0, "_has_timing_tsv": True, "_has_rounds_tsv": True, "_has_cities_tsv": True},
    ], DEFAULT_V34_GATES)
    g_w62_as = next(g for g in r_w62_all_short["gates"] if g["gate_id"] == "D4_min_late_choke")
    assert g_w62_as["status"] == "PENDING" and g_w62_as["observed"] is None, g_w62_as
    # Wave 63 (W62-2): short < R26 member with timing prefix (_has_timing_tsv=False) + snapshot duration still keeps >= R26 late_choke
    r_w63_tpref = eval_dim4_war_pacing(None, [
        {"seat": 0, "played_rounds": 16, "late_choke_ratio": None, "_has_timing_tsv": False, "_has_rounds_tsv": True, "_has_cities_tsv": True},
        {"seat": 0, "played_rounds": 36, "late_choke_ratio": 0.4672, "_has_timing_tsv": True, "_has_rounds_tsv": True, "_has_cities_tsv": True},
    ], {**DEFAULT_V34_GATES, "d4_min_late_choke_ratio": 0.468})
    g_w63_tp = next(g for g in r_w63_tpref["gates"] if g["gate_id"] == "D4_min_late_choke")
    assert g_w63_tp["status"] == "FAIL" and abs(float(g_w63_tp["observed"]) - 0.4672) < 1e-6, g_w63_tp
    return w30_inherit_wrong, w30_override_ok
