"""v34_gameplay_eval synthetic self-test suite — Part C (Waves 33-40)."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import struct

from .audits_and_report import render_markdown_report, write_outputs
from .common import DEFAULT_V34_GATES, _unrounded_we
from .dim6_recovery import eval_dim6_counterplay_and_recovery
from .dim7_replayability import eval_dim7_replayability
from .pipeline import evaluate_all


def run_selftest_part_c(
    we,
    root: Path,
    neg_dir: Path,
    w30_inherit_wrong: Path,
    w30_override_ok: Path,
) -> None:
    cases = [we._make_synthetic_case(neg_dir / "w56" / f"fra_s{s}", seat=0, seed=s, n_rounds=3)
             for s in (1830, 1831)]
    frozen = neg_dir / "w56-replayability.json"
    with _unrounded_we(we):
        frozen.write_text(json.dumps(we.compute_replayability_metrics(cases)), encoding="utf-8")
    for folder in cases:
        for name in ("final.ew4save", "commands.tsv", "theater-metrics.tsv"):
            (folder / name).unlink()
        (folder / "country-turns.tsv").write_text(
            "round\tcountry\tfirst_step\tnext_step\telapsed_us\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario\n"
            "1\t1\t0\t23\t100\t0\t\t3002\tworld1805-theater.btl\n", encoding="utf-8")
    for source in (cases[0].parent, frozen):
        d7 = eval_dim7_replayability(we, source, DEFAULT_V34_GATES, None)
        assert d7["metrics"]["n_seeds"] == 0 and d7["metrics"]["cohort_valid"] is False
        assert all(g["status"] == "FAIL" and g["observed"] is None for g in d7["gates"]), d7
    for folder in cases:
        (folder / "experiment.tsv").unlink()
        (folder / "commands.tsv").write_text("round\tseat\tkind\tsource\ttarget\tdelegated\n", encoding="utf-8")
    partial = evaluate_all(we, longgame_dir=cases[0], seat=0)["gameplay_dimensions"]
    assert any(g["gate_id"] == "D3_swing_volatility" and g["status"] == "PENDING" and g["observed"] is None for g in partial[2]["gates"])
    assert all(g["status"] == "PENDING" and g["observed"] is None for g in partial[8]["gates"]), partial[8]
    crossed = evaluate_all(we, longgame_dir=cases[0].parent, seat=1)
    for idx in (2, 8):
        assert all(g["status"] == "FAIL" and g["observed"] is None for g in crossed["gameplay_dimensions"][idx]["gates"])
    # Wave 33 closures: W32-1 (native missing cities.tsv), W32-2 (partial & both-missing theater-metrics.tsv + PENDING diverse_doctrine_nations),
    # W32-3 (missing experiment.tsv sidecars with & without --seat 0), and W32-4 (deterministic JSD).
    w33_nat_root = neg_dir / "w33_native_missing_cities"
    w33_nat_rep = w33_nat_root / "replayability_10seed_36r"
    w33_c1 = we._make_synthetic_case(w33_nat_rep / "fra_s1805_12r", seat=0, seed=1805, n_rounds=12)
    w33_c2 = we._make_synthetic_case(w33_nat_rep / "fra_s1807_12r", seat=0, seed=1807, n_rounds=12)
    (w33_c2 / "theater-metrics.tsv").write_text(
        (w33_c2 / "theater-metrics.tsv").read_text(encoding="utf-8").replace("continental_push", "defensive_depth"),
        encoding="utf-8",
    )
    (w33_c2 / "cities.tsv").unlink()
    res_w32_1_dir = evaluate_all(we, replayability_source=w33_nat_rep)
    res_w32_1_disc = evaluate_all(we, research_root=w33_nat_root)
    for res_m in (res_w32_1_dir, res_w32_1_disc):
        d7_m = res_m["gameplay_dimensions"][6]
        g7_map = {g["gate_id"]: (g["status"], g["observed"]) for g in d7_m["gates"]}
        assert g7_map["D7_focal_city_jaccard"] == ("PENDING", None), g7_map
        assert g7_map["D7_doctrine_retention"] == ("PASS", 1.0), g7_map

    w33_both_no_tm = neg_dir / "w33_both_no_tm"
    w33_tm1 = we._make_synthetic_case(w33_both_no_tm / "fra_s1805_12r", seat=0, seed=1805, n_rounds=12)
    w33_tm2 = we._make_synthetic_case(w33_both_no_tm / "fra_s1807_12r", seat=0, seed=1807, n_rounds=12)
    (w33_tm2 / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\theld_since\tstep\n2\t5999\t1\t0\t1\t5\n", encoding="utf-8")
    full_tm_json = neg_dir / "w33_pre_tm_truth.json"
    with _unrounded_we(we):
        full_tm_payload = we.compute_replayability_metrics([w33_tm1, w33_tm2], seat=0)
    full_tm_payload["doctrine_entropy_retention_ratio"] = 0.85
    for ep_obj in full_tm_payload["entropy_retention_curve"].values():
        ep_obj["mean_doctrine_entropy_bits"] = 1.0
        ep_obj["diverse_doctrine_nations"] = 29
    full_tm_payload["entropy_retention_curve"]["R12"]["mean_doctrine_entropy_bits"] = 0.85
    full_tm_json.write_text(json.dumps(full_tm_payload), encoding="utf-8")
    (w33_tm1 / "theater-metrics.tsv").unlink()
    (w33_tm2 / "theater-metrics.tsv").unlink()
    res_w32_2 = evaluate_all(we, replayability_source=full_tm_json)
    md_w32_2 = render_markdown_report(res_w32_2)
    g7_w32_2 = {g["gate_id"]: (g["status"], g["observed"]) for g in res_w32_2["gameplay_dimensions"][6]["gates"]}
    assert g7_w32_2["D7_focal_city_jaccard"][0] == "PASS" and g7_w32_2["D7_doctrine_retention"] == ("PENDING", None), g7_w32_2
    assert "| R12 | 2 | PENDING | PENDING |" in md_w32_2, md_w32_2

    w33_noexp_root = neg_dir / "w33_noexp_root"
    w33_noexp_rep = w33_noexp_root / "replayability_10seed_36r"
    w33_ne_fra = we._make_synthetic_case(w33_noexp_rep / "unseen_fra_s1830_16r", seat=0, seed=1830, n_rounds=6)
    w33_ne_aus = we._make_synthetic_case(w33_noexp_rep / "unseen_aus_s1830_16r", seat=2, seed=1830, n_rounds=6)
    (w33_ne_fra / "experiment.tsv").unlink()
    (w33_ne_aus / "experiment.tsv").unlink()
    for s_opt in (None, 0):
        res_ne = evaluate_all(we, replayability_source=w33_noexp_rep, seat=s_opt)
        d7_ne = res_ne["gameplay_dimensions"][6]
        assert d7_ne["status"] == "FAIL" and all(g["observed"] is None for g in d7_ne["gates"]), (s_opt, d7_ne)
        assert d7_ne["metrics"].get("n_seeds") == 1 and d7_ne["metrics"].get("n_seats") == 2, (s_opt, d7_ne)
        assert len(d7_ne["metrics"].get("missing_experiment_dirs") or []) == 2, (s_opt, d7_ne)

    # Wave 34 checks: conflicting CLI --seat rejected on serialized replayability export (B1)
    w34_fra_exp = neg_dir / "w34_fra_rep_export.json"
    with _unrounded_we(we):
        w34_fra_rep = we.compute_replayability_metrics([w33_tm1_full := we._make_synthetic_case(neg_dir / "w34_f1", seat=0, seed=1805, n_rounds=8), we._make_synthetic_case(neg_dir / "w34_f2", seat=0, seed=1807, n_rounds=8)], seat=0)
    w34_fra_exp.write_text(json.dumps(w34_fra_rep), encoding="utf-8")
    res_b1_bad = evaluate_all(we, replayability_source=w34_fra_exp, seat=2)
    assert res_b1_bad["gameplay_dimensions"][6]["status"] == "FAIL" and all(
        g["observed"] is None for g in res_b1_bad["gameplay_dimensions"][6]["gates"]
    ), res_b1_bad["gameplay_dimensions"][6]
    res_b1_ok = evaluate_all(we, replayability_source=w34_fra_exp, seat=0)
    assert res_b1_ok["gameplay_dimensions"][6]["gates"][0]["observed"] is not None, res_b1_ok["gameplay_dimensions"][6]

    # Wave 35 checks: W34-1 inherited seat vs CLI --seat, W34-2 transplanted sidecar, W34-3 partial native discovery, W34-5 pre-transfer experience JSON
    r_w35_1_bad = eval_dim6_counterplay_and_recovery(we, None, None, w30_inherit_wrong, DEFAULT_V34_GATES, 0)
    g_w35_1_bad = next(g for g in r_w35_1_bad["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w35_1_bad["status"] == "FAIL" and g_w35_1_bad["observed"] is None, g_w35_1_bad
    r_w35_1_ok = eval_dim6_counterplay_and_recovery(
        we, None, None, w30_override_ok, {**DEFAULT_V34_GATES, "d6_min_recovery_elasticity": 0.0}, 0
    )
    g_w35_1_ok = next(g for g in r_w35_1_ok["gates"] if g["gate_id"] == "D6_blunder_recovery")
    assert g_w35_1_ok["status"] == "PASS" and g_w35_1_ok["observed"] == 0.0, g_w35_1_ok

    w35_sc_root = neg_dir / "w35_sidecar_root" / "replayability_10seed_36r"
    w35_sc_a = we._make_synthetic_case(w35_sc_root / "run_a", seat=0, seed=1830, n_rounds=6)
    w35_sc_b = we._make_synthetic_case(w35_sc_root / "run_b", seat=2, seed=1830, n_rounds=6)
    (w35_sc_b / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1831\n", encoding="utf-8")
    res_w35_2 = evaluate_all(we, research_root=w35_sc_root.parent, seat=0)
    d7_w35_2 = res_w35_2["gameplay_dimensions"][6]
    assert d7_w35_2["status"] == "FAIL" and all(g["observed"] is None for g in d7_w35_2["gates"]), d7_w35_2
    assert len(d7_w35_2["metrics"].get("conflicting_experiment_dirs") or []) == 1, d7_w35_2

    w35_disc_root = neg_dir / "w35_partial_disc"
    w35_disc_rep = w35_disc_root / "replayability_10seed_36r"
    w35_d1 = we._make_synthetic_case(w35_disc_rep / "fra_s1805_8r", seat=0, seed=1805, n_rounds=8)
    w35_d2 = we._make_synthetic_case(w35_disc_rep / "fra_s1807_8r", seat=0, seed=1807, n_rounds=8)
    # Skew w35_d2 commands so 2-run tactical entropy is strictly lower than w35_d1 single-run entropy
    with (w35_d2 / "commands.tsv").open("a", encoding="utf-8") as cf_skew:
        for extra_s in range(9000, 9060):
            cf_skew.write(f"{extra_s}\t1\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    with _unrounded_we(we):
        em_d1_only = we.experience_metrics(w35_d1, seat=0)
        em_d2_only = we.experience_metrics(w35_d2, seat=0)
    (w35_disc_root / "tactical_diversity.json").write_text(json.dumps(em_d1_only), encoding="utf-8")
    mid_cut = 0.5 * (float(em_d1_only["tactical_entropy"]) + 0.5 * (float(em_d1_only["tactical_entropy"]) + float(em_d2_only["tactical_entropy"])))
    (w35_d2 / "rounds.tsv").unlink()
    res_w35_3 = evaluate_all(we, research_root=w35_disc_root, gates_override={"d2_min_tactical_entropy": mid_cut})
    g_w35_3 = res_w35_3["gameplay_dimensions"][1]["gates"][0]
    assert g_w35_3["status"] == "FAIL" and res_w35_3["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w35_3["gameplay_dimensions"][1]

    w35_pre_em_file = neg_dir / "w35_pre_tm_em.json"
    with _unrounded_we(we):
        w35_pre_em_file.write_text(json.dumps(we.experience_metrics(w33_tm1_full, seat=0)), encoding="utf-8")
    (w33_tm1_full / "theater-metrics.tsv").unlink()
    res_w35_5 = evaluate_all(we, tactical_path=w35_pre_em_file, tension_path=w35_pre_em_file, war_pacing_path=w35_pre_em_file, cognitive_path=w35_pre_em_file)
    assert res_w35_5["gameplay_dimensions"][1]["status"] == "PASS", res_w35_5["gameplay_dimensions"][1]
    assert res_w35_5["gameplay_dimensions"][8]["gates"][1]["status"] == "PASS", res_w35_5["gameplay_dimensions"][8]
    _ = w33_tm1_full

    # Wave 36 synthetic regression checks (W35-1 through W35-5)
    w36_ms_root = neg_dir / "w36_multiseat_lg"
    w36_ms_a = we._make_synthetic_case(w36_ms_root / "s0_1805", seat=0, seed=1805, n_rounds=8)
    w36_ms_b = we._make_synthetic_case(w36_ms_root / "s1_1805", seat=1, seed=1805, n_rounds=8)
    res_w36_1 = evaluate_all(we, longgame_dir=w36_ms_root)
    assert res_w36_1["gameplay_dimensions"][2]["metrics"].get("n_runs") == 2, res_w36_1["gameplay_dimensions"][2]
    assert res_w36_1["gameplay_dimensions"][3]["metrics"].get("n_runs") == 2, res_w36_1["gameplay_dimensions"][3]
    _ = (w36_ms_a, w36_ms_b)

    res_w36_2 = evaluate_all(we, longgame_dir=w35_d1, seat=2)
    for d_idx_36 in (1, 2, 3, 7, 8):
        blk_36 = res_w36_2["gameplay_dimensions"][d_idx_36]
        assert blk_36["status"] == "FAIL" and all(g["status"] == "FAIL" and g["observed"] is None for g in blk_36["gates"]), blk_36

    w36_mix_root = neg_dir / "w36_partial_with_lg"
    w36_mix_rep = w36_mix_root / "replayability_10seed_36r"
    w36_mr1 = we._make_synthetic_case(w36_mix_rep / "fra_1805", seat=0, seed=1805, n_rounds=8)
    w36_mr2 = we._make_synthetic_case(w36_mix_rep / "fra_1807", seat=0, seed=1807, n_rounds=8)
    w36_mlg = we._make_synthetic_case(w36_mix_root / "longgame" / "fra_1805", seat=0, seed=1805, n_rounds=8)
    (w36_mr2 / "experiment.tsv").unlink()
    res_w36_3_both = evaluate_all(we, replayability_source=w36_mix_rep, longgame_dir=w36_mr1)
    res_w36_3_root = evaluate_all(we, research_root=w36_mix_root)
    for res_w36_3 in (res_w36_3_both, res_w36_3_root):
        assert res_w36_3["gameplay_dimensions"][1]["status"] == "PENDING", res_w36_3["gameplay_dimensions"][1]
        assert res_w36_3["gameplay_dimensions"][1]["metrics"].get("n_runs") is None, res_w36_3["gameplay_dimensions"][1]
    _ = w36_mlg

    w36_vienna_dir = we._make_synthetic_case(neg_dir / "w36_vienna_transfer", seat=0, seed=1809, n_rounds=25)
    (w36_vienna_dir / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1809\n", encoding="utf-8")
    (w36_vienna_dir / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\n21\t6811\t2\t0\n", encoding="utf-8")
    w36_vienna_em = neg_dir / "w36_vienna_pre.json"
    with _unrounded_we(we):
        w36_vienna_em.write_text(json.dumps(we.experience_metrics(w36_vienna_dir, seat=0)), encoding="utf-8")
    (w36_vienna_dir / "experiment.tsv").unlink()
    res_w36_4 = evaluate_all(
        we,
        tactical_path=w36_vienna_em,
        tension_path=w36_vienna_em,
        war_pacing_path=w36_vienna_em,
        narrative_path=w36_vienna_em,
        cognitive_path=w36_vienna_em,
    )
    assert res_w36_4["gameplay_dimensions"][1]["gates"][0]["status"] == "PASS", res_w36_4["gameplay_dimensions"][1]

    w36_fb_dir = we._make_synthetic_case(neg_dir / "w36_fallback_deleg", seat=1, seed=1805, n_rounds=8)
    # Legacy theater-metrics schema without player_sector_units / delegated_units -> commands_fallback
    (w36_fb_dir / "theater-metrics.tsv").write_text(
        "round\tseat\tdoctrine\tdirective_count\tassigned_reserves\tsupport_money\tsupport_industry\thonors_count\tdiplomatic_events\n"
        "1\t1\tattrition_defense\t1\t0\t0\t0\t0\t0\n",
        encoding="utf-8",
    )
    with _unrounded_we(we):
        em_fb_raw = dict(we.experience_metrics(w36_fb_dir, seat=1))
    assert em_fb_raw["delegation_source"] == "commands_fallback", em_fb_raw
    w36_fb_ok = neg_dir / "w36_fb_ok.json"
    w36_fb_bad = neg_dir / "w36_fb_bad.json"
    w36_fb_ok.write_text(json.dumps(em_fb_raw), encoding="utf-8")
    em_fb_tampered = dict(em_fb_raw, delegation_offload_ratio=1.0 if float(em_fb_raw["delegation_offload_ratio"] or 0.0) < 0.5 else 0.0)
    w36_fb_bad.write_text(json.dumps(em_fb_tampered), encoding="utf-8")
    res_w36_5_ok = evaluate_all(we, cognitive_path=w36_fb_ok, gates_override={"d9_min_delegation_offload_ratio": 0.0})
    res_w36_5_bad = evaluate_all(we, cognitive_path=w36_fb_bad, gates_override={"d9_min_delegation_offload_ratio": 0.0})
    assert res_w36_5_ok["gameplay_dimensions"][8]["gates"][0]["status"] == "PASS", res_w36_5_ok["gameplay_dimensions"][8]
    assert res_w36_5_bad["gameplay_dimensions"][8]["status"] == "FAIL" and all(
        g["status"] == "FAIL" and g["observed"] is None for g in res_w36_5_bad["gameplay_dimensions"][8]["gates"]
    ), res_w36_5_bad["gameplay_dimensions"][8]

    # Wave 37 synthetic regression checks (W36-1 through W36-4)
    w37_pm_root = neg_dir / "w37_partial_member" / "replayability_10seed_36r"
    w37_pm_a = we._make_synthetic_case(w37_pm_root / "fra_1805", seat=0, seed=1805, n_rounds=8)
    w37_pm_b = w37_pm_root / "fra_1807"
    w37_pm_b.mkdir(parents=True)
    (w37_pm_b / "initial.ew4save").write_bytes(b"EW4INIT")
    (w37_pm_b / "steps.txt").write_text("160\n", encoding="utf-8")
    res_w37_1a = evaluate_all(we, replayability_source=w37_pm_root, longgame_dir=w37_pm_a)
    assert res_w37_1a["gameplay_dimensions"][1]["status"] == "PENDING", res_w37_1a["gameplay_dimensions"][1]
    res_w37_1b = evaluate_all(we, replayability_source=w36_ms_root, longgame_dir=neg_dir / "w37_missing_lg", seat=0)
    assert res_w37_1b["gameplay_dimensions"][3]["status"] == "PENDING", res_w37_1b["gameplay_dimensions"][3]

    w37_rep_dir = neg_dir / "w37_rep_pair"
    w37_r1 = we._make_synthetic_case(w37_rep_dir / "r1", seat=0, seed=1805, n_rounds=8)
    w37_r2 = we._make_synthetic_case(w37_rep_dir / "r2", seat=0, seed=1806, n_rounds=8)
    w37_rep_json = neg_dir / "w37_rep_s0.json"
    with _unrounded_we(we):
        w37_rep_json.write_text(json.dumps(we.compute_replayability_metrics([w37_r1, w37_r2], seat=0)), encoding="utf-8")
    res_w37_2 = evaluate_all(we, replayability_source=w37_rep_json, longgame_dir=w36_ms_root, seat=0)
    assert res_w37_2["gameplay_dimensions"][3]["metrics"].get("n_runs") == 2, res_w37_2["gameplay_dimensions"][3]

    w37_copy_root = neg_dir / "w37_copied_lg"
    w37_ca = we._make_synthetic_case(w37_copy_root / "copy_a", seat=0, seed=1805, n_rounds=8)
    w37_cb = we._make_synthetic_case(w37_copy_root / "copy_b", seat=0, seed=1805, n_rounds=8)
    res_w37_3_lg = evaluate_all(we, longgame_dir=w37_copy_root)
    assert res_w37_3_lg["gameplay_dimensions"][1]["status"] == "PENDING", res_w37_3_lg["gameplay_dimensions"][1]
    w37_dup_em = neg_dir / "w37_dup_er.json"
    with _unrounded_we(we):
        w37_dup_em.write_text(
            json.dumps({"experience_runs": [we.experience_metrics(w37_ca, seat=0), we.experience_metrics(w37_cb, seat=0)]}),
            encoding="utf-8",
        )
    res_w37_3_er = evaluate_all(we, tactical_path=w37_dup_em)
    assert res_w37_3_er["gameplay_dimensions"][1]["status"] == "FAIL", res_w37_3_er["gameplay_dimensions"][1]

    w37_pair_root = neg_dir / "w37_paired_tuning"
    w37_pa = we._make_synthetic_case(w37_pair_root / "std", seat=0, seed=1805, n_rounds=8)
    w37_pb = we._make_synthetic_case(w37_pair_root / "ablate", seat=0, seed=1805, n_rounds=8)
    (w37_pb / "experiment.tsv").write_text(
        (w37_pb / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-joint-tree=0\n"),
        encoding="utf-8",
    )
    with (w37_pb / "commands.tsv").open("a", encoding="utf-8") as cf_w37p:
        cf_w37p.write("999\t1\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    res_w37_4 = evaluate_all(we, longgame_dir=w37_pair_root)
    assert res_w37_4["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w37_4["gameplay_dimensions"][1]
    _ = w37_pa

    # Wave 38 & Wave 39 synthetic regression checks (W37-1..4 and W38-1..5)
    assert res_w37_2["gameplay_dimensions"][8]["metrics"].get("n_runs") == 2, res_w37_2["gameplay_dimensions"][8]
    # W38-2: w36_ms_a (seat=0, seed=1805, 8r) is a copy of w37_r1, so Dim 2 union deduplicates across cohorts to 3 distinct runs
    assert res_w37_2["gameplay_dimensions"][1]["metrics"].get("n_runs") == 3, res_w37_2["gameplay_dimensions"][1]
    # W37-2: one of two duplicate experience_runs backing dirs moved offline still rejects as FAIL
    w37_cb.rename(neg_dir / "w37_cb_offline")
    res_w38_2 = evaluate_all(we, tactical_path=w37_dup_em)
    assert res_w38_2["gameplay_dimensions"][1]["status"] == "FAIL", res_w38_2["gameplay_dimensions"][1]
    # W38-3: partial-ledger duplicate (timing.tsv omitted at export) moved offline still rejects as FAIL
    w39_part_a = we._make_synthetic_case(neg_dir / "w39_part_a", seat=0, seed=1805, n_rounds=8)
    w39_part_b = we._make_synthetic_case(neg_dir / "w39_part_b", seat=0, seed=1805, n_rounds=8)
    (w39_part_b / "timing.tsv").unlink()
    w39_part_em = neg_dir / "w39_part_dup.json"
    with _unrounded_we(we):
        w39_part_em.write_text(
            json.dumps({"experience_runs": [we.experience_metrics(w39_part_a, seat=0), we.experience_metrics(w39_part_b, seat=0)]}),
            encoding="utf-8",
        )
    w39_part_b.rename(neg_dir / "w39_part_b_offline")
    res_w39_3 = evaluate_all(we, tactical_path=w39_part_em)
    assert res_w39_3["gameplay_dimensions"][1]["status"] == "FAIL", res_w39_3["gameplay_dimensions"][1]
    # W37-3 & W38-4: CRLF/LF and UTF-8 BOM on commands.tsv in native --longgame-dir still withholds PENDING
    w38_nl_root = neg_dir / "w38_nl_lg"
    w38_na = we._make_synthetic_case(w38_nl_root / "na", seat=0, seed=1805, n_rounds=8)
    w38_nb = we._make_synthetic_case(w38_nl_root / "nb", seat=0, seed=1805, n_rounds=8)
    (w38_na / "commands.tsv").write_bytes((w38_na / "commands.tsv").read_bytes().replace(b"\r\n", b"\n"))
    (w38_nb / "commands.tsv").write_bytes(b"\xef\xbb\xbf" + (w38_nb / "commands.tsv").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
    res_w38_3 = evaluate_all(we, longgame_dir=w38_nl_root)
    assert res_w38_3["gameplay_dimensions"][1]["status"] == "PENDING", res_w38_3["gameplay_dimensions"][1]
    # W37-4 & W38-5: empty or report-populated --output-dir (even under reserved 'replayability' name) excluded from discovery
    w38_out_sub = w37_pair_root / "report"
    w38_out_sub.mkdir(parents=True, exist_ok=True)
    res_w38_4 = evaluate_all(we, longgame_dir=w37_pair_root, output_dir=w38_out_sub)
    assert res_w38_4["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w38_4["gameplay_dimensions"][1]
    w39_disc_study = neg_dir / "w39_disc_study"
    we._make_synthetic_case(w39_disc_study / "longgame" / "s1", seat=0, seed=1805, n_rounds=8)
    we._make_synthetic_case(w39_disc_study / "longgame" / "s2", seat=0, seed=1806, n_rounds=8)
    w39_resv_out = w39_disc_study / "replayability"
    res_w39_5a = evaluate_all(we, research_root=w39_disc_study, output_dir=w39_resv_out)
    write_outputs(res_w39_5a, w39_resv_out)
    res_w39_5b = evaluate_all(we, research_root=w39_disc_study, output_dir=w39_resv_out)
    assert res_w39_5a["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    assert res_w39_5b["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    # W38-1: offline serialized focal cohort does not substitute nearby cognitive_load.json
    w39_foc_bundle = neg_dir / "w39_foc_bundle"
    w39_foc_bundle.mkdir(parents=True, exist_ok=True)
    (w39_foc_bundle / "cognitive_load.json").write_text(
        json.dumps({
            "mean_delegation_offload_ratio": 0.70,
            "median_human_apt": 12.0,
            "mean_human_apt_p95": 20.0,
            "mean_high_leverage_decision_ratio": 0.60,
        }),
        encoding="utf-8",
    )
    w37_rep_dir.rename(neg_dir / "w37_rep_pair_offline")
    (w39_foc_bundle / "replayability_summary.json").write_bytes(w37_rep_json.read_bytes())
    res_w39_1 = evaluate_all(we, research_root=w39_foc_bundle)
    assert res_w39_1["gameplay_dimensions"][8]["status"] == "PENDING", res_w39_1["gameplay_dimensions"][8]

    # Wave 40 synthetic regression checks (W39-1 through W39-4)
    # W39-1: partial-ledger copy missing theater-metrics.tsv (delegation_source mismatch) or commands.tsv rejected in both offline positions
    w40_t_orig = we._make_synthetic_case(neg_dir / "w40_t_orig", seat=0, seed=1805, n_rounds=8)
    w40_t_oth = we._make_synthetic_case(neg_dir / "w40_t_oth", seat=0, seed=1807, n_rounds=8)
    w40_t_copy = we._make_synthetic_case(neg_dir / "w40_t_copy", seat=0, seed=1805, n_rounds=8)
    (w40_t_copy / "theater-metrics.tsv").unlink()
    w40_t_json = neg_dir / "w40_tm_transfer.json"
    with _unrounded_we(we):
        w40_t_rows = [
            we.experience_metrics(w40_t_orig, seat=0),
            we.experience_metrics(w40_t_oth, seat=0),
            we.experience_metrics(w40_t_copy, seat=0),
        ]
    assert w40_t_rows[0]["delegation_source"] != w40_t_rows[2]["delegation_source"]
    assert abs(float(w40_t_rows[0]["delegation_offload_ratio"]) - float(w40_t_rows[2]["delegation_offload_ratio"])) > 0.05
    w40_t_json.write_text(json.dumps({"experience_runs": w40_t_rows}), encoding="utf-8")
    w40_t_copy.rename(neg_dir / "w40_t_copy_held")
    res_w40_1_copy_off = evaluate_all(we, tactical_path=w40_t_json)
    (neg_dir / "w40_t_copy_held").rename(w40_t_copy)
    w40_t_orig.rename(neg_dir / "w40_t_orig_held")
    res_w40_1_orig_off = evaluate_all(we, tactical_path=w40_t_json)
    (neg_dir / "w40_t_orig_held").rename(w40_t_orig)
    assert res_w40_1_copy_off["gameplay_dimensions"][1]["status"] == "FAIL" and res_w40_1_copy_off["gameplay_dimensions"][1]["gates"][0]["observed"] is None
    assert res_w40_1_orig_off["gameplay_dimensions"][1]["status"] == "FAIL" and res_w40_1_orig_off["gameplay_dimensions"][1]["gates"][0]["observed"] is None

    # W39-2: disjoint partial ledgers with narrative_telemetry_present=False withhold all 20 gates (PENDING/null, n_runs=None) in readable & offline states
    w40_dj_a = we._make_synthetic_case(neg_dir / "w40_dj" / "s1805", seat=0, seed=1805, n_rounds=8, with_narrative=False)
    w40_dj_b = we._make_synthetic_case(neg_dir / "w40_dj" / "s1807", seat=0, seed=1807, n_rounds=8, with_narrative=False)
    for p_rm in list(w40_dj_a.iterdir()):
        if p_rm.name not in ("experiment.tsv", "timing.tsv"):
            p_rm.unlink()
    for p_rm in list(w40_dj_b.iterdir()):
        if p_rm.name not in ("experiment.tsv", "rounds.tsv"):
            p_rm.unlink()
    w40_dj_json = neg_dir / "w40_disjoint.json"
    with _unrounded_we(we):
        w40_dj_batch = we.run_batch_metrics({"experience_runs": [str(w40_dj_a), str(w40_dj_b)]})
    w40_dj_json.write_text(json.dumps(w40_dj_batch), encoding="utf-8")
    res_w40_2_read = evaluate_all(
        we,
        tactical_path=w40_dj_json,
        tension_path=w40_dj_json,
        war_pacing_path=w40_dj_json,
        narrative_path=w40_dj_json,
        cognitive_path=w40_dj_json,
    )
    (neg_dir / "w40_dj").rename(neg_dir / "w40_dj_offline")
    res_w40_2_off = evaluate_all(
        we,
        tactical_path=w40_dj_json,
        tension_path=w40_dj_json,
        war_pacing_path=w40_dj_json,
        narrative_path=w40_dj_json,
        cognitive_path=w40_dj_json,
    )
    for res_dj in (res_w40_2_read, res_w40_2_off):
        for dim_i_dj in (1, 2, 3, 7, 8):
            blk_dj = res_dj["gameplay_dimensions"][dim_i_dj]
            assert blk_dj["metrics"].get("n_runs") is None and all(
                g["status"] == "PENDING" and g["observed"] is None for g in blk_dj["gates"]
            ), blk_dj

    # W39-3: interrupted commands.tsv prefix copy rejected across native & offline-serialized routes
    w40_ic_root = neg_dir / "w40_ic_study"
    w40_ic_a = we._make_synthetic_case(w40_ic_root / "s1805", seat=0, seed=1805, n_rounds=8)
    w40_ic_b = we._make_synthetic_case(w40_ic_root / "s1807", seat=0, seed=1807, n_rounds=8)
    w40_ic_clone = we._make_synthetic_case(w40_ic_root / "copy1805", seat=0, seed=1805, n_rounds=8)
    ic_cmd_lines = (w40_ic_clone / "commands.tsv").read_bytes().splitlines(keepends=True)
    (w40_ic_clone / "commands.tsv").write_bytes(b"".join(ic_cmd_lines[:-5]))
    res_w40_3_nat = evaluate_all(we, longgame_dir=w40_ic_root)
    assert res_w40_3_nat["gameplay_dimensions"][1]["status"] == "PENDING" and res_w40_3_nat["gameplay_dimensions"][1]["metrics"].get("n_runs") is None
    w40_ic_json = neg_dir / "w40_ic_three.json"
    with _unrounded_we(we):
        w40_ic_rows = [
            we.experience_metrics(w40_ic_a, seat=0),
            we.experience_metrics(w40_ic_b, seat=0),
            we.experience_metrics(w40_ic_clone, seat=0),
        ]
    assert w40_ic_rows[0]["tactical_class_counts"] != w40_ic_rows[2]["tactical_class_counts"]
    w40_ic_json.write_text(json.dumps({"experience_runs": w40_ic_rows}), encoding="utf-8")
    w40_ic_clone.rename(neg_dir / "w40_ic_clone_off")
    res_w40_3_ser = evaluate_all(we, tactical_path=w40_ic_json)
    assert res_w40_3_ser["gameplay_dimensions"][1]["status"] == "FAIL" and res_w40_3_ser["gameplay_dimensions"][1]["gates"][0]["observed"] is None

    # W39-4: relative case_dirs in replayability_summary.json resolve identically from empty sibling cwd
    w40_rel_bundle = neg_dir / "w40_rel_bundle"
    w40_rel_sib = neg_dir / "w40_rel_sibling"
    w40_rel_sib.mkdir(parents=True)
    we._make_synthetic_case(w40_rel_bundle / "members" / "s1805", seat=0, seed=1805, n_rounds=8)
    we._make_synthetic_case(w40_rel_bundle / "members" / "s1807", seat=0, seed=1807, n_rounds=8)
    prev_cwd_w40 = Path.cwd()
    try:
        os.chdir(w40_rel_bundle)
        with _unrounded_we(we):
            rel_rep_payload = we.compute_replayability_metrics([Path("members/s1805"), Path("members/s1807")], seat=0)
        w40_rel_rep_file = w40_rel_bundle / "replayability_summary.json"
        w40_rel_rep_file.write_text(json.dumps(rel_rep_payload), encoding="utf-8")
        res_w40_4_base = evaluate_all(we, research_root=w40_rel_bundle)
        os.chdir(w40_rel_sib)
        res_w40_4_disc_sib = evaluate_all(we, research_root=w40_rel_bundle)
        res_w40_4_exp_sib = evaluate_all(we, replayability_source=w40_rel_rep_file)
    finally:
        os.chdir(prev_cwd_w40)
    assert res_w40_4_base["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    assert res_w40_4_disc_sib["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    assert res_w40_4_exp_sib["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    assert res_w40_4_base["gameplay_dimensions"][1]["gates"] == res_w40_4_disc_sib["gameplay_dimensions"][1]["gates"]
    assert res_w40_4_base["gameplay_dimensions"][1]["gates"] == res_w40_4_exp_sib["gameplay_dimensions"][1]["gates"]

    # W40-1: interrupted cities.tsv prefix copy rejected when either copy or original goes offline
    w41_cit_root = neg_dir / "w41_cit_study"
    w41_cit_a = we._make_synthetic_case(w41_cit_root / "s1805", seat=0, seed=1805, n_rounds=8)
    w41_cit_b = we._make_synthetic_case(w41_cit_root / "s1807", seat=0, seed=1807, n_rounds=8)
    w41_cit_clone = we._make_synthetic_case(w41_cit_root / "copy1805", seat=0, seed=1805, n_rounds=8)
    cit_lines = (w41_cit_clone / "cities.tsv").read_bytes().splitlines(keepends=True)
    (w41_cit_clone / "cities.tsv").write_bytes(b"".join(cit_lines[:-1]))
    with _unrounded_we(we):
        w41_cit_rows = [
            we.experience_metrics(w41_cit_a, seat=0),
            we.experience_metrics(w41_cit_b, seat=0),
            we.experience_metrics(w41_cit_clone, seat=0),
        ]
    assert w41_cit_rows[0]["city_transfers_window"] != w41_cit_rows[2]["city_transfers_window"]
    w41_cit_json = neg_dir / "w41_cit_three.json"
    w41_cit_json.write_text(json.dumps({"experience_runs": w41_cit_rows}), encoding="utf-8")
    w41_cit_clone.rename(neg_dir / "w41_cit_clone_off")
    res_w41_cit_off1 = evaluate_all(we, tactical_path=w41_cit_json)
    assert res_w41_cit_off1["gameplay_dimensions"][1]["status"] == "FAIL" and res_w41_cit_off1["gameplay_dimensions"][1]["gates"][0]["observed"] is None
    (neg_dir / "w41_cit_clone_off").rename(w41_cit_clone)
    w41_cit_a.rename(neg_dir / "w41_cit_orig_off")
    res_w41_cit_off2 = evaluate_all(we, tactical_path=w41_cit_json)
    assert res_w41_cit_off2["gameplay_dimensions"][1]["status"] == "FAIL" and res_w41_cit_off2["gameplay_dimensions"][1]["gates"][0]["observed"] is None

    # W40-2: distinct policy runs sharing an identical theater-metrics.tsv opening prefix are NOT treated as duplicates
    w41_pol_root = neg_dir / "w41_pol_study"
    w41_pol_a = we._make_synthetic_case(w41_pol_root / "pol_a", seat=0, seed=1805, n_rounds=8)
    w41_pol_b = we._make_synthetic_case(w41_pol_root / "pol_b", seat=0, seed=1805, n_rounds=8)
    (w41_pol_a / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_POLICY_A")
    (w41_pol_b / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_POLICY_B")
    (w41_pol_b / "experiment.tsv").write_text(
        (w41_pol_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-breach-seq=0\n"),
        encoding="utf-8",
    )
    with (w41_pol_b / "commands.tsv").open("a", encoding="utf-8") as cf_w41:
        cf_w41.write("99\t2\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    (w41_pol_a / "commands.tsv").write_text(
        (w41_pol_a / "commands.tsv").read_text(encoding="utf-8") + "98\t2\t0\tmove\t6500\t6501\t-1\t-1\tscreen\tfrontline\t0\n",
        encoding="utf-8",
    )
    tm_pref = (w41_pol_a / "theater-metrics.tsv").read_bytes().splitlines(keepends=True)[:3]
    for dp_w41 in (w41_pol_a, w41_pol_b):
        (dp_w41 / "theater-metrics.tsv").write_bytes(b"".join(tm_pref))
    with _unrounded_we(we):
        w41_pol_batch = we.run_batch_metrics({"experience_runs": [str(w41_pol_a), str(w41_pol_b)]})
    assert len(w41_pol_batch["experience_runs"]) == 2
    res_w41_pol_nat = evaluate_all(we, longgame_dir=w41_pol_root)
    assert res_w41_pol_nat["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2

    # W41-1: 1-record rounds.tsv truncation (changing only swing_volatility) still rejects offline duplicate
    w42_r1_root = neg_dir / "w42_r1_study"
    w42_r1_a = we._make_synthetic_case(w42_r1_root / "s1805", seat=0, seed=1805, n_rounds=8)
    w42_r1_b = we._make_synthetic_case(w42_r1_root / "s1807", seat=0, seed=1807, n_rounds=8)
    w42_r1_clone = we._make_synthetic_case(w42_r1_root / "copy1805", seat=0, seed=1805, n_rounds=8)
    for dp_r1 in (w42_r1_a, w42_r1_b, w42_r1_clone):
        (dp_r1 / "steps.txt").unlink(missing_ok=True)
    r1_lines = (w42_r1_clone / "rounds.tsv").read_bytes().splitlines(keepends=True)
    (w42_r1_clone / "rounds.tsv").write_bytes(b"".join(r1_lines[:-1]))
    with _unrounded_we(we):
        w42_r1_rows = [we.experience_metrics(d, seat=0) for d in (w42_r1_a, w42_r1_b, w42_r1_clone)]
    w42_r1_json = neg_dir / "w42_r1_three.json"
    w42_r1_json.write_text(json.dumps({"experience_runs": w42_r1_rows}), encoding="utf-8")
    w42_r1_clone.rename(neg_dir / "w42_r1_clone_off")
    res_w42_r1 = evaluate_all(we, tactical_path=w42_r1_json)
    assert res_w42_r1["gameplay_dimensions"][1]["status"] == "FAIL" and res_w42_r1["gameplay_dimensions"][1]["gates"][0]["observed"] is None

    # W41-2: mid-digit byte prefix on cities.tsv detected by producer & native longgame
    w42_bp_root = neg_dir / "w42_bp_study"
    w42_bp_a = we._make_synthetic_case(w42_bp_root / "s1805", seat=0, seed=1805, n_rounds=8)
    we._make_synthetic_case(w42_bp_root / "s1807", seat=0, seed=1807, n_rounds=8)
    w42_bp_clone = we._make_synthetic_case(w42_bp_root / "copy1805", seat=0, seed=1805, n_rounds=8)
    bp_orig = (w42_bp_a / "cities.tsv").read_bytes().rstrip(b"\r\n")
    (w42_bp_clone / "cities.tsv").write_bytes(bp_orig[:-1])
    assert we._same_campaign_observation(w42_bp_a, w42_bp_clone)
    res_w42_bp_nat = evaluate_all(we, longgame_dir=w42_bp_root)
    assert res_w42_bp_nat["gameplay_dimensions"][1]["status"] == "PENDING"

    # W41-3: fixed intact 2-policy archive evaluated alongside partial theater-metrics.tsv prefix preserves D2 n_runs=2
    w42_fx_root = neg_dir / "w42_fx_study"
    w42_fx_a = we._make_synthetic_case(w42_fx_root / "pol_a", seat=0, seed=1805, n_rounds=8)
    w42_fx_b = we._make_synthetic_case(w42_fx_root / "pol_b", seat=0, seed=1805, n_rounds=8)
    (w42_fx_a / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_FX_A")
    (w42_fx_b / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_FX_B")
    (w42_fx_b / "experiment.tsv").write_text(
        (w42_fx_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-breach-seq=0\n"),
        encoding="utf-8",
    )
    with (w42_fx_b / "commands.tsv").open("a", encoding="utf-8") as cf_w42:
        cf_w42.write("99\t2\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    with _unrounded_we(we):
        w42_fx_intact = we.run_batch_metrics({"experience_runs": [str(w42_fx_a), str(w42_fx_b)]})
    w42_fx_json = neg_dir / "w42_fx_intact.json"
    w42_fx_json.write_text(json.dumps(w42_fx_intact), encoding="utf-8")
    tm_fx_pref = (w42_fx_a / "theater-metrics.tsv").read_bytes().splitlines(keepends=True)[:3]
    for dp_fx in (w42_fx_a, w42_fx_b):
        (dp_fx / "theater-metrics.tsv").write_bytes(b"".join(tm_fx_pref))
    res_w42_fx = evaluate_all(we, tactical_path=w42_fx_json)
    assert res_w42_fx["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w42_fx["gameplay_dimensions"][1]

    # W42-1: offline duplicate where commands.tsv + rounds.tsv + timing.tsv end 1 round earlier while auxiliary ledgers match
    w43_lt_root = neg_dir / "w43_late_transfer"
    w43_lt_a = we._make_synthetic_case(w43_lt_root / "fra_1805", seat=0, seed=1805, n_rounds=30)
    w43_lt_b = we._make_synthetic_case(w43_lt_root / "fra_1807", seat=0, seed=1807, n_rounds=30)
    with (w43_lt_b / "commands.tsv").open("a", encoding="utf-8") as cf_w43b:
        cf_w43b.write("310\t2\t0\tattack\t6500\t6510\t-1\t-1\tsiege_breach\tfortified_target\t0\n")
    w43_lt_clone = w43_lt_root / "fra_1805_r29"
    shutil.copytree(w43_lt_a, w43_lt_clone)
    (w43_lt_clone / "timing.tsv").write_bytes(b"".join((w43_lt_a / "timing.tsv").read_bytes().splitlines(keepends=True)[:-1]))
    (w43_lt_clone / "rounds.tsv").write_bytes(b"".join((w43_lt_a / "rounds.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    (w43_lt_clone / "commands.tsv").write_bytes(b"".join((w43_lt_a / "commands.tsv").read_bytes().splitlines(keepends=True)[:-10]))
    with _unrounded_we(we):
        w43_lt_rows = [dict(we.experience_metrics(dp, seat=0)) for dp in (w43_lt_a, w43_lt_b, w43_lt_clone)]
    shutil.rmtree(w43_lt_clone)
    w43_lt_json = neg_dir / "w43_lt.json"
    w43_lt_json.write_text(json.dumps({"experience_runs": w43_lt_rows}), encoding="utf-8")
    res_w43_lt = evaluate_all(we, tactical_path=w43_lt_json)
    assert res_w43_lt["gameplay_dimensions"][1]["status"] == "FAIL" and res_w43_lt["gameplay_dimensions"][1]["gates"][0]["observed"] is None

    # W42-2: fixed intact 2-policy archive retains D2 when 1 policy's cities.tsv loses its final event or theater-metrics loses final snapshot
    w43_sp_root = neg_dir / "w43_single_pol_pref"
    w43_sp_a = we._make_synthetic_case(w43_sp_root / "pol_a", seat=0, seed=1805, n_rounds=8)
    w43_sp_b = we._make_synthetic_case(w43_sp_root / "pol_b", seat=0, seed=1805, n_rounds=8)
    (w43_sp_a / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_SPA")
    (w43_sp_b / "final.ew4save").write_bytes(b"REAL_FINAL_SAVE_SPB")
    (w43_sp_b / "experiment.tsv").write_text(
        (w43_sp_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-breach-seq=0\n"),
        encoding="utf-8",
    )
    with (w43_sp_b / "commands.tsv").open("a", encoding="utf-8") as cf_w43sp:
        cf_w43sp.write("99\t2\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    with _unrounded_we(we):
        w43_sp_fixed = we.run_batch_metrics({"experience_runs": [str(w43_sp_a), str(w43_sp_b)]})
    w43_sp_json = neg_dir / "w43_sp_fixed.json"
    w43_sp_json.write_text(json.dumps(w43_sp_fixed), encoding="utf-8")
    (w43_sp_a / "cities.tsv").write_bytes(b"".join((w43_sp_a / "cities.tsv").read_bytes().splitlines(keepends=True)[:-1]))
    res_w43_sp_cit = evaluate_all(we, tactical_path=w43_sp_json)
    assert res_w43_sp_cit["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w43_sp_cit["gameplay_dimensions"][1]

    # W43-1: short (<26r) no-narrative offline copy (19 vs 20 rounds) cannot increase eligible D2 population
    w44_sh_root = neg_dir / "w44_short_copy"
    w44_sh_a = we._make_synthetic_case(w44_sh_root / "pol_a", seat=0, seed=1805, n_rounds=20)
    w44_sh_b = we._make_synthetic_case(w44_sh_root / "pol_b", seat=0, seed=1805, n_rounds=20)
    (w44_sh_b / "experiment.tsv").write_text(
        (w44_sh_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-legacy-joint-eval=0\n"),
        encoding="utf-8",
    )
    with (w44_sh_b / "commands.tsv").open("a", encoding="utf-8") as cf_w44b:
        cf_w44b.write("210\t2\t0\tattack\t6500\t6510\t-1\t-1\tsiege_breach\tfortified_target\t0\n")
    for dp_sh in (w44_sh_a, w44_sh_b):
        for fn_nar in ("merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv", "unit-lineage.tsv"):
            (dp_sh / fn_nar).unlink(missing_ok=True)
    w44_sh_copy = w44_sh_root / "pol_a_r19"
    shutil.copytree(w44_sh_a, w44_sh_copy)
    (w44_sh_copy / "timing.tsv").write_bytes(b"".join((w44_sh_a / "timing.tsv").read_bytes().splitlines(keepends=True)[:-1]))
    (w44_sh_copy / "rounds.tsv").write_bytes(b"".join((w44_sh_a / "rounds.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    (w44_sh_copy / "commands.tsv").write_bytes(b"".join((w44_sh_a / "commands.tsv").read_bytes().splitlines(keepends=True)[:-8]))
    with _unrounded_we(we):
        w44_sh_rows = [dict(we.experience_metrics(dp, seat=0)) for dp in (w44_sh_a, w44_sh_b, w44_sh_copy)]
    shutil.rmtree(w44_sh_copy)
    w44_sh_json = neg_dir / "w44_sh.json"
    w44_sh_json.write_text(json.dumps({"experience_runs": w44_sh_rows}), encoding="utf-8")
    res_w44_sh = evaluate_all(we, tactical_path=w44_sh_json)
    assert res_w44_sh["gameplay_dimensions"][1]["metrics"].get("n_runs") is None, res_w44_sh["gameplay_dimensions"][1]

    # W43-2 + W44-1..3: missing final non-focal country row OR missing whole final snapshot keeps D2 while withholding all 5 winner keys & cohort D3
    w44_nr_root = neg_dir / "w44_native_round"
    w44_nr_a = we._make_synthetic_case(w44_nr_root / "run0", seat=0, seed=1805, n_rounds=28, comeback=True)
    w44_nr_b = we._make_synthetic_case(w44_nr_root / "run1", seat=0, seed=1807, n_rounds=28, comeback=True)
    for idx_nr, dp_nr in enumerate((w44_nr_a, w44_nr_b)):
        (dp_nr / "final.ew4save").write_bytes(f"FINAL_SAVE_NR_{idx_nr}".encode("ascii"))
        (dp_nr / "steps.txt").write_text("560\n", encoding="utf-8")
    with _unrounded_we(we):
        w45_fixed_batch = we.run_batch_metrics({"experience_runs": [str(w44_nr_a), str(w44_nr_b)]})
    w45_fixed_json = neg_dir / "w45_fixed_batch.json"
    w45_fixed_json.write_text(json.dumps(w45_fixed_batch), encoding="utf-8")
    nr_a_lines = (w44_nr_a / "rounds.tsv").read_bytes().splitlines(keepends=True)
    nr_b_lines = (w44_nr_b / "rounds.tsv").read_bytes().splitlines(keepends=True)
    w45_wkeys = ("player_won", "eventual_winner_seat", "ludii_drama", "max_comeback_deficit", "global_lead_changes_per_30r")
    w45_d3keys = ("mean_global_lead_changes_per_30r", "mean_ludii_drama", "max_ludii_drama", "comeback_run_fraction", "mean_max_comeback_deficit")
    for cut_a, cut_b in ((1, 0), (1, 1), (2, 0)):
        (w44_nr_a / "rounds.tsv").write_bytes(b"".join(nr_a_lines[:-cut_a] if cut_a else nr_a_lines))
        (w44_nr_b / "rounds.tsv").write_bytes(b"".join(nr_b_lines[:-cut_b] if cut_b else nr_b_lines))
        w44_nr_m = we.experience_metrics(w44_nr_a, seat=0)
        assert all(k in w44_nr_m and w44_nr_m[k] is None for k in w45_wkeys) and w44_nr_m["tactical_entropy"] is not None
        with _unrounded_we(we):
            w44_nr_batch = we.run_batch_metrics({"experience_runs": [str(w44_nr_a), str(w44_nr_b)]})
        assert len(w44_nr_batch["experience_runs"]) == 2
        assert all(k in w44_nr_batch["experience_runs"][0] and w44_nr_batch["experience_runs"][0][k] is None for k in w45_wkeys)
        w45_fresh_json = neg_dir / f"w45_fresh_{cut_a}_{cut_b}.json"
        w45_fresh_json.write_text(json.dumps(w44_nr_batch), encoding="utf-8")
        res_w44_nat = evaluate_all(we, longgame_dir=w44_nr_root)
        res_w45_fr = evaluate_all(we, tension_path=w45_fresh_json, tactical_path=w45_fresh_json)
        res_w45_fx = evaluate_all(we, tactical_path=w45_fixed_json)
        assert res_w44_nat["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
        assert res_w45_fr["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
        assert res_w45_fx["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
        for r_chk in (res_w44_nat, res_w45_fr):
            d3_b = r_chk["gameplay_dimensions"][2]
            d3_g = next(g for g in d3_b["gates"] if g["gate_id"] == "D3_ludii_drama")
            assert d3_g["status"] == "PENDING" and d3_g["observed"] is None and any(reason in d3_g["detail"] for reason in ("missing_proved_winner", "observation_censored")), d3_g
            assert all(d3_b["metrics"].get(dk) is None for dk in w45_d3keys), d3_b["metrics"]
            md_chk = render_markdown_report(r_chk)
            assert "comeback_fraction=PENDING" in md_chk and "comeback_fraction=0.0" not in md_chk and "comeback_fraction=None" not in md_chk
    (w44_nr_a / "rounds.tsv").write_bytes(b"".join(nr_a_lines))
    (w44_nr_b / "rounds.tsv").write_bytes(b"".join(nr_b_lines))

    # W45-2: pre-Wave-45 historical archive row with numeric winner fields on a 5-ledger prefix still preserves genuine 2-policy D2
    w46_hist_root = neg_dir / "w46_hist_five_ledger"
    w46_h_ctrl = we._make_synthetic_case(w46_hist_root / "control", seat=0, seed=1805, n_rounds=20)
    w46_h_copy = we._make_synthetic_case(w46_hist_root / "copy", seat=0, seed=1805, n_rounds=20)
    (w46_h_copy / "experiment.tsv").write_text(
        (w46_h_copy / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-breach-seq=0\n"),
        encoding="utf-8",
    )
    with (w46_h_copy / "commands.tsv").open("a", encoding="utf-8") as cf_w46:
        cf_w46.write("210\t1\t0\tattack\t6500\t6510\t-1\t-1\tsiege_breach\tfortified_target\t0\n")
    (w46_h_copy / "country-turns.tsv").write_text("round\tcountry\tfirst_step\tnext_step\telapsed_us\n19\t1\t380\t390\t100\n", encoding="utf-8")
    (w46_h_copy / "timing.tsv").write_bytes(b"".join((w46_h_copy / "timing.tsv").read_bytes().splitlines(keepends=True)[:-1]))
    (w46_h_copy / "rounds.tsv").write_bytes(b"".join((w46_h_copy / "rounds.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    (w46_h_copy / "commands.tsv").write_bytes(b"".join((w46_h_copy / "commands.tsv").read_bytes().splitlines(keepends=True)[:-10]))
    (w46_h_copy / "theater-metrics.tsv").write_bytes(b"".join((w46_h_copy / "theater-metrics.tsv").read_bytes().splitlines(keepends=True)[:-4]))
    with _unrounded_we(we):
        w46_r_ctrl = dict(we.experience_metrics(w46_h_ctrl, seat=0))
        w46_r_copy = dict(we.experience_metrics(w46_h_copy, seat=0))
    w46_r_copy.pop("player_won", None)
    w46_r_copy.update({"eventual_winner_seat": 1, "ludii_drama": 0.0, "max_comeback_deficit": 0.0, "global_lead_changes_per_30r": 0.0})
    w46_hist_json = neg_dir / "w46_hist_two_pol.json"
    w46_hist_json.write_text(json.dumps({"experience_runs": [w46_r_ctrl, w46_r_copy]}), encoding="utf-8")
    res_w46_hist = evaluate_all(we, tactical_path=w46_hist_json)
    assert res_w46_hist["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2, res_w46_hist["gameplay_dimensions"][1]

    # W46-3: empty 0-byte steps.txt preserves D2 while keeping D3 PENDING across native and serialized routes
    (w44_nr_a / "steps.txt").write_bytes(b"")
    with _unrounded_we(we):
        w47_emp_batch = we.run_batch_metrics({"experience_runs": [str(w44_nr_a), str(w44_nr_b)]})
    assert all(w47_emp_batch["experience_runs"][0][k] is None for k in w45_wkeys)
    res_w47_emp_nat = evaluate_all(we, longgame_dir=w44_nr_root)
    assert res_w47_emp_nat["gameplay_dimensions"][1]["metrics"].get("n_runs") == 2
    assert res_w47_emp_nat["gameplay_dimensions"][2]["gates"][0]["status"] == "PENDING"
    (w44_nr_a / "steps.txt").write_text("560\n", encoding="utf-8")

    # W47-1: authentic cached endgame.json without final.ew4save never certifies an incomplete terminal round across all 3 D3 routes
    w48_c_root = neg_dir / "w48_cache_midround"
    w48_c_camp = w48_c_root / "00-1805-enhanced-enhanced"
    w48_c_camp.mkdir(parents=True, exist_ok=True)
    (w48_c_camp / "experiment.tsv").write_text(
        "scenario\tseat\tseed\thuman_policy\topposition_policy\tworld_domination\trevised_combat\tobservation_rounds\tcontent_id\ttuning\n"
        "world1805-theater.btl\t0\t1805\tenhanced\tenhanced\t1\t1\t120\tdev\tstandard\n",
        encoding="utf-8",
    )
    (w48_c_camp / "rounds.tsv").write_bytes(b"".join(nr_a_lines[:-2]))
    (w48_c_camp / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 28, "final_snapshot_round": 28, "observed_steps": 560, "city_transfers": 5}),
        encoding="utf-8",
    )
    for w48_with_step in (False, True):
        if w48_with_step:
            (w48_c_camp / "steps.txt").write_text("560\n", encoding="utf-8")
        elif (w48_c_camp / "steps.txt").exists():
            (w48_c_camp / "steps.txt").unlink()
        with _unrounded_we(we):
            w48_s_row = we.experience_metrics(w48_c_camp, seat=0)
            w48_b_obj = we.run_batch_metrics({"experience_runs": [str(w48_c_camp)]})
        assert all(w48_s_row[k] is None for k in w45_wkeys), (w48_with_step, w48_s_row)
        assert all(w48_b_obj["experience_runs"][0][k] is None for k in w45_wkeys)
        w48_s_json = neg_dir / f"w48_s_{int(w48_with_step)}.json"
        w48_b_json = neg_dir / f"w48_b_{int(w48_with_step)}.json"
        w48_s_json.write_text(json.dumps(w48_s_row), encoding="utf-8")
        w48_b_json.write_text(json.dumps(w48_b_obj), encoding="utf-8")
        for r_w48 in (
            evaluate_all(we, longgame_dir=w48_c_root),
            evaluate_all(we, tension_path=w48_s_json),
            evaluate_all(we, tension_path=w48_b_json),
        ):
            d3_w48 = r_w48["gameplay_dimensions"][2]
            g_w48 = next(g for g in d3_w48["gates"] if g["gate_id"] == "D3_ludii_drama")
            assert g_w48["status"] == "PENDING" and g_w48["observed"] is None and "missing_proved_winner" in g_w48["detail"], g_w48
            assert all(d3_w48["metrics"].get(dk) is None for dk in w45_d3keys), d3_w48["metrics"]

    # W48-1 & W48-2: older cache preserves verified step-bound D3; partial first country snapshot preserves D2 and withholds D3 across native & frozen exports
    w49_r31_root = neg_dir / "w49_older_cache"
    w49_r31 = we._make_synthetic_case(w49_r31_root / "s02_standard", seat=0, seed=1805, n_rounds=30, comeback=False)
    (w49_r31 / "final.ew4save").unlink()
    (w49_r31 / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 29, "final_snapshot_round": 29, "observed_steps": 100, "city_transfers": 3}),
        encoding="utf-8",
    )
    assert evaluate_all(we, longgame_dir=w49_r31_root)["gameplay_dimensions"][2]["gates"][0]["status"] == "PENDING"
    w49_p_root = neg_dir / "w49_first_snap"
    w49_p_s31 = we._make_synthetic_case(w49_p_root / "01-1805-enhanced-enhanced", seat=1, seed=1805, n_rounds=10)
    with _unrounded_we(we):
        w49_int_s = we.experience_metrics(w49_p_s31)
    w49_frz_s = neg_dir / "w49_frz_s.json"
    w49_frz_s.write_text(json.dumps(w49_int_s), encoding="utf-8")
    w49_p_lines = (w49_p_s31 / "rounds.tsv").read_bytes().splitlines(keepends=True)
    for w49_cut in (w49_p_lines[0] + w49_p_lines[1][:24], b"".join(w49_p_lines[:2])):
        (w49_p_s31 / "rounds.tsv").write_bytes(w49_cut)
        r_w49_nat = evaluate_all(we, longgame_dir=w49_p_root)
        r_w49_frz = evaluate_all(we, tension_path=w49_frz_s)
        assert r_w49_nat["gameplay_dimensions"][1]["gates"][0]["observed"] is not None
        assert r_w49_nat["gameplay_dimensions"][2]["gates"][0]["status"] == "PENDING"
        assert r_w49_frz["gameplay_dimensions"][2]["gates"][0]["status"] == "PENDING"

    # W49-1 & W49-2: foreign endgame.json preserves frozen D3/D2 exports; early focal opening prefix with partial/missing initial.ew4save keeps swing/surge PENDING
    w50_fc_root = neg_dir / "w50_foreign_cache"
    w50_fc = we._make_synthetic_case(w50_fc_root / "00-1805-enhanced-enhanced", seat=0, seed=1805, n_rounds=30, comeback=True)
    (w50_fc / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 30, "final_snapshot_round": 31, "observed_steps": 600, "city_transfers": int((w50_fc / "cities.tsv").read_text(encoding="utf-8").count("\n") - 1)}),
        encoding="utf-8",
    )
    with _unrounded_we(we):
        w50_frz_single = we.experience_metrics(w50_fc, seat=0)
        w50_frz_batch = we.run_batch_metrics({"experience_runs": [str(w50_fc)]})
    assert w50_frz_single["player_won"] is False and w50_frz_single["ludii_drama"] is None and w50_frz_single["eventual_winner_seat"] is None
    w50_fs_p = neg_dir / "w50_frz_single.json"
    w50_fb_p = neg_dir / "w50_frz_batch.json"
    w50_fs_p.write_text(json.dumps(w50_frz_single), encoding="utf-8")
    w50_fb_p.write_text(json.dumps(w50_frz_batch), encoding="utf-8")
    (w50_fc / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 29, "final_snapshot_round": 29, "observed_steps": 44551, "city_transfers": 111}),
        encoding="utf-8",
    )
    for w50_rm_save in (False, True):
        if w50_rm_save and (w50_fc / "final.ew4save").exists():
            (w50_fc / "final.ew4save").unlink()
        for w50_jp in (w50_fs_p, w50_fb_p):
            r_w50_fc = evaluate_all(we, tension_path=w50_jp, tactical_path=w50_jp)
            assert r_w50_fc["gameplay_dimensions"][2]["gates"][0]["status"] == "PENDING", (w50_rm_save, r_w50_fc["gameplay_dimensions"][2])
            assert r_w50_fc["gameplay_dimensions"][1]["gates"][0]["observed"] is not None, (w50_rm_save, r_w50_fc["gameplay_dimensions"][1])
    w50_ef_root = neg_dir / "w50_early_focal"
    w50_ef = we._make_synthetic_case(w50_ef_root / "00-1805-enhanced-enhanced", seat=0, seed=1805, n_rounds=10)
    w50_ef_lines = (w50_ef / "rounds.tsv").read_bytes().splitlines(keepends=True)
    (w50_ef / "rounds.tsv").write_bytes(b"".join(w50_ef_lines[:2]))
    for w50_iv in (b"EW4CPPS\x00" + b"\x00" * 1016, None):
        if w50_iv is not None:
            (w50_ef / "initial.ew4save").write_bytes(w50_iv)
        elif (w50_ef / "initial.ew4save").exists():
            (w50_ef / "initial.ew4save").unlink()
        r_w50_ef = evaluate_all(we, longgame_dir=w50_ef_root)
        assert [g["status"] for g in r_w50_ef["gameplay_dimensions"][2]["gates"]] == ["PENDING", "PENDING", "PENDING"], r_w50_ef["gameplay_dimensions"][2]

    # W50-2 & W50-3: sparse 4-file opening transfer keeps swing/surge PENDING; tampered archived winning ludii_drama rejected even with save+cache withheld
    w51_sp_root = neg_dir / "w51_sparse_root"
    w51_sp_d = w51_sp_root / "00-1805-enhanced-enhanced"
    w51_sp_d.mkdir(parents=True, exist_ok=True)
    for fn_sp in ("experiment.tsv", "timing.tsv", "steps.txt", "rounds.tsv"):
        (w51_sp_d / fn_sp).write_bytes((w50_ef / fn_sp).read_bytes())
    assert [g["status"] for g in evaluate_all(we, longgame_dir=w51_sp_root)["gameplay_dimensions"][2]["gates"]] == ["PENDING", "PENDING", "PENDING"]
    w51_w_root = neg_dir / "w51_win_drama_tamper"
    w51_w_d = we._make_synthetic_case(w51_w_root / "s00_seed1805_win", seat=0, seed=1805, n_rounds=20, comeback=False)
    # Give seat 1 higher final power while seat 0 wins via endgame.json player_won=True after an early deficit
    w51_r_txt = (w51_w_d / "rounds.tsv").read_text(encoding="utf-8").splitlines()
    w51_new_r = [w51_r_txt[0]]
    for rl in w51_r_txt[1:]:
        cols_r = rl.split("\t")
        if int(cols_r[1]) == 1:
            cols_r[7] = "20"
            cols_r[11] = "900"
        elif int(cols_r[0]) <= 5:
            cols_r[7] = "5"
        w51_new_r.append("\t".join(cols_r))
    (w51_w_d / "rounds.tsv").write_text("\n".join(w51_new_r) + "\n", encoding="utf-8")
    (w51_w_d / "endgame.json").write_text(
        json.dumps({"player_won": True, "last_played_round": 20, "final_snapshot_round": 21, "observed_steps": 400, "city_transfers": int((w51_w_d / "cities.tsv").read_text(encoding="utf-8").count("\n") - 1)}),
        encoding="utf-8",
    )
    with _unrounded_we(we):
        w51_gen_s = we.experience_metrics(w51_w_d, seat=0)
    assert w51_gen_s["player_won"] is True and w51_gen_s["eventual_winner_seat"] == 0 and 0.05 < w51_gen_s["ludii_drama"] < 0.85
    w51_gen_p = neg_dir / "w51_gen_s.json"
    w51_mut_p = neg_dir / "w51_mut_s.json"
    w51_gen_p.write_text(json.dumps(w51_gen_s), encoding="utf-8")
    w51_mut_p.write_text(json.dumps(dict(w51_gen_s, ludii_drama=0.95)), encoding="utf-8")
    (w51_w_d / "endgame.json").unlink()
    (w51_w_d / "final.ew4save").unlink()
    w51_gates = {"d3_min_mean_ludii_drama": 0.90}
    r_w51_gen = evaluate_all(we, tension_path=w51_gen_p, gates_override=w51_gates)
    r_w51_mut = evaluate_all(we, tension_path=w51_mut_p, gates_override=w51_gates)
    assert r_w51_gen["gameplay_dimensions"][2]["gates"][0]["status"] == "FAIL" and r_w51_gen["gameplay_dimensions"][2]["gates"][0]["observed"] is not None
    assert r_w51_mut["gameplay_dimensions"][2]["gates"][0]["status"] == "FAIL" and r_w51_mut["gameplay_dimensions"][2]["gates"][0]["observed"] is None

    # W51-1: replacing experiment.tsv with another seat on a single-human checkpoint rejects native --longgame-dir as FAIL / null
    r7_w52 = Path(r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\asymmetric-paired-ablation\s00_seed1805_seat-ablate-combined-arms")
    if r7_w52.is_dir():
        w52_lg = neg_dir / "w52_foreign_exp_seat" / "s00_seed1805"
        w52_lg.mkdir(parents=True, exist_ok=True)
        for fn52 in ("initial.ew4save", "final.ew4save", "rounds.tsv", "timing.tsv", "steps.txt", "country-turns.tsv", "cities.tsv"):
            (w52_lg / fn52).write_bytes((r7_w52 / fn52).read_bytes())
        (w52_lg / "experiment.tsv").write_text((r7_w52 / "experiment.tsv").read_text(encoding="utf-8").replace("\t0\t1805\t", "\t31\t1805\t"), encoding="utf-8")
        r_w52_bad = evaluate_all(we, longgame_dir=w52_lg.parent, gates_override={"d3_min_mean_ludii_drama": 0.5})
        assert r_w52_bad["gameplay_dimensions"][2]["gates"][0]["status"] == "FAIL" and r_w52_bad["gameplay_dimensions"][2]["gates"][0]["observed"] is None
        (w52_lg / "experiment.tsv").write_bytes((r7_w52 / "experiment.tsv").read_bytes())
        r_w52_ok = evaluate_all(we, longgame_dir=w52_lg.parent, gates_override={"d3_min_mean_ludii_drama": 0.5})
        assert r_w52_ok["gameplay_dimensions"][2]["gates"][0]["status"] == "FAIL" and r_w52_ok["gameplay_dimensions"][2]["gates"][0]["observed"] == 0.4918
        # W52-1: 388-byte R7 opening player-command prefix (saves withheld) rejects foreign seat-31 sidecar & explicit seat 7
        for sv53 in ("initial.ew4save", "final.ew4save"):
            (w52_lg / sv53).unlink()
        (w52_lg / "commands.tsv").write_bytes(b"".join((r7_w52 / "commands.tsv").read_bytes().splitlines(keepends=True)[:13]))
        (w52_lg / "experiment.tsv").write_text((r7_w52 / "experiment.tsv").read_text(encoding="utf-8").replace("\t0\t1805\t", "\t31\t1805\t"), encoding="utf-8")
        r_w53_for = evaluate_all(we, longgame_dir=w52_lg.parent)
        assert r_w53_for["gameplay_dimensions"][2]["gates"][1]["status"] == "FAIL" and r_w53_for["gameplay_dimensions"][2]["gates"][1]["observed"] is None
        assert r_w53_for["gameplay_dimensions"][8]["gates"][2]["status"] == "FAIL" and r_w53_for["gameplay_dimensions"][8]["gates"][2]["observed"] is None
        (w52_lg / "experiment.tsv").unlink()
        r_w53_s7 = evaluate_all(we, longgame_dir=w52_lg.parent, seat=7)
        assert r_w53_s7["gameplay_dimensions"][2]["gates"][1]["status"] == "FAIL" and r_w53_s7["gameplay_dimensions"][2]["gates"][1]["observed"] is None
        r_w53_s0 = evaluate_all(we, longgame_dir=w52_lg.parent, seat=0)
        assert r_w53_s0["gameplay_dimensions"][2]["gates"][1]["status"] == "PASS" and r_w53_s0["gameplay_dimensions"][8]["gates"][2]["observed"] == 11.0
        # W54-1: header-only commands + R1 country-turns.tsv rejects foreign seat 31 & explicit seat 7
        for fn_rm55 in ("initial.ew4save", "final.ew4save", "theater-metrics.tsv"):
            (w52_lg / fn_rm55).unlink(missing_ok=True)
        (w52_lg / "commands.tsv").write_bytes((r7_w52 / "commands.tsv").read_bytes().splitlines(keepends=True)[0])
        (w52_lg / "country-turns.tsv").write_bytes((r7_w52 / "country-turns.tsv").read_bytes())
        (w52_lg / "experiment.tsv").write_text((r7_w52 / "experiment.tsv").read_text(encoding="utf-8").replace("\t0\t1805\t", "\t31\t1805\t"), encoding="utf-8")
        r_w55_f31 = evaluate_all(we, longgame_dir=w52_lg.parent)
        assert r_w55_f31["gameplay_dimensions"][2]["gates"][1]["status"] == "FAIL" and r_w55_f31["gameplay_dimensions"][2]["gates"][1]["observed"] is None
        (w52_lg / "experiment.tsv").unlink()
        r_w55_s7 = evaluate_all(we, longgame_dir=w52_lg.parent, seat=7)
        assert r_w55_s7["gameplay_dimensions"][2]["gates"][1]["status"] == "FAIL" and r_w55_s7["gameplay_dimensions"][2]["gates"][1]["observed"] is None
        # W53-1..3: mid-turn R1 country-turns.tsv (country=1) + advisor_seed=1806 passes; foreign v3 map on theater save fails
        for rs54 in ("initial.ew4save", "final.ew4save", "commands.tsv"):
            (w52_lg / rs54).write_bytes((r7_w52 / rs54).read_bytes())
        ct54_lns = (r7_w52 / "country-turns.tsv").read_text(encoding="utf-8").splitlines()
        ct54_lns[1] = "1\t1\t0\t30\t100"
        (w52_lg / "country-turns.tsv").write_text("\n".join(ct54_lns) + "\n", encoding="utf-8")
        (w52_lg / "experiment.tsv").write_text(
            "scenario\tseat\tseed\tplayer_policy\tenemy_policy\tdomination\tsteady\tobservation_rounds\tcontent\ttuning\tadvisor_seed\n"
            "world1805-theater.btl\t0\t1805\tenhanced\tenhanced\t0\t1\t20\tdev\tstandard\t1806\n",
            encoding="utf-8",
        )
        r_w54_ok = evaluate_all(we, longgame_dir=w52_lg.parent)
        assert r_w54_ok["gameplay_dimensions"][2]["gates"][0]["status"] == "PASS" and r_w54_ok["gameplay_dimensions"][2]["gates"][0]["observed"] == 0.4918
        (w52_lg / "experiment.tsv").write_text((w52_lg / "experiment.tsv").read_text(encoding="utf-8").replace("world1805-theater.btl", "world1805-v3.btl"), encoding="utf-8")
        r_w54_bad = evaluate_all(we, longgame_dir=w52_lg.parent)
        assert r_w54_bad["gameplay_dimensions"][2]["gates"][0]["status"] == "FAIL" and r_w54_bad["gameplay_dimensions"][2]["gates"][0]["observed"] is None




