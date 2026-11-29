"""world_endgame self-test suite — Part A (Dims 1-9 core synthetic checks)."""
from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, Tuple

from .cohorts_agency_batch import compute_agency_metrics, compute_blunder_recovery_metrics, run_batch_metrics
from .cohorts_skill_replay import compute_skill_trace
from .experience import experience_metrics
from .observatory_and_synth import _make_synthetic_case, compute_observatory_diff, _write_tsv


def _settlement_cases(root):
    import csv
    game = _make_synthetic_case(root / "settlement", seat=1, n_rounds=3)
    (game / "final.ew4save").unlink()
    censored = experience_metrics(game)
    assert censored["campaign_ended"] is False and censored["ludii_drama"] is None
    assert censored["eventual_winner_seat"] is None and censored["swing_volatility"] is not None
    rounds = game / "rounds.tsv"
    rows = list(csv.DictReader(rounds.read_text().splitlines(), delimiter="\t"))
    for r in rows:
        r["flags"] = str(4 * int(r["seat"]) if int(r["round"]) >= 3 else 2)
    _write_tsv(rounds, list(rows[0]), [list(r.values()) for r in rows])
    tm = game / "theater-metrics.tsv"
    opening = tm.read_bytes().splitlines(True)
    nonfocal = opening[-2].decode().split("\t")
    nonfocal[0], nonfocal[13:16] = "4", ["0", "0", "0"]
    tm.write_bytes(b"".join(opening) + "\t".join(nonfocal).encode())
    proved = experience_metrics(game)
    assert (proved["eventual_winner_seat"], proved["victory_condition"]) == (1, "hegemony_objectives")
    short_theater = tm.read_bytes()
    # The transfer can deliver other seats from a later flush at the same round.
    unobserved = opening[-1].decode().split("\t")
    unobserved[0], unobserved[13:16] = "4", ["", "", ""]
    tm.write_bytes(short_theater + "\t".join(unobserved).encode() + "\t".join(nonfocal).encode())
    assert experience_metrics(game)["eventual_winner_seat"] == 1
    tm.write_bytes(short_theater)
    focal = opening[-1].decode().split("\t")
    focal[0], focal[13:16] = "4", ["3", "4", "1"]
    tm.write_bytes(tm.read_bytes() + "\t".join(focal).encode())
    assert experience_metrics(game)["eventual_winner_seat"] is None
    focal[13:16] = ["4", "4", "2"]
    tm.write_bytes(b"".join(opening) + "\t".join(nonfocal).encode() + "\t".join(focal).encode())
    assert experience_metrics(game)["winner_witness"] == "theater-metrics.tsv focal seat"

    tm.unlink()
    three = []
    for row in rows:
        if row["seat"] == "1" and row["round"] == "4":
            row["defeated"] = "1"
        three.append(row)
        if row["seat"] == "1":
            three.append(dict(row, seat="2", defeated="0"))
    _write_tsv(rounds, list(rows[0]), [list(r.values()) for r in three])
    loss = experience_metrics(game)
    assert loss["campaign_ended"] and loss["player_won"] is False
    assert loss["eventual_winner_seat"] is None and loss["victory_condition"] == "human_defeated_multi_survivor"

    for row in three:
        if row["round"] == "4" and row["seat"] == "2":
            row["defeated"] = "1"
    _write_tsv(rounds, list(rows[0]), [list(row.values()) for row in three])
    unique = experience_metrics(game)
    assert (unique["player_won"], unique["eventual_winner_seat"], unique["victory_condition"]) == (False, 0, "ai_elimination")

    # Check the battle round limit and objective-loss branches before considering global survivors.
    from .settlement_witness import _save_condition
    save = dict(player_won=False, human_seat=1, game_mode=2, round=6, battle_round_limit=5,
                defeated={0: False, 1: False, 2: False}, domination=0, entry_mode=0, continuing=False,
                theater_diplomacy=True, group_opponents=2, allied_flags=0, unallied_flags=3)
    assert _save_condition(save) == "battle_round_limit_exceeded"
    save.update(battle_round_limit=100)
    assert _save_condition(save) == "all_objectives_lost"
    save.update(player_won=True, allied_flags=3, unallied_flags=0)
    assert _save_condition(save) == "alliance_objectives"
    save.update(entry_mode=2, countries={0:(0,0,0,0), 1:(0,0,0,9), 2:(0,0,0,0)})
    assert _save_condition(save) == "global_conquest"
    save.update(entry_mode=1, defeated={0: True, 1: False, 2: True})
    assert _save_condition(save) == "elimination"


def run_selftest_part_a(root: Path) -> Tuple[Dict[str, Any], Dict[str, Any], Dict[str, Any]]:
    _settlement_cases(root)
    # 1. Dim 1 — Skill Trace: Perfect monotonic ladder vs Inverted ladder
    perfect_tiers = [
        (0, "T0_random", [{"seat": 0, "seed": s, "score": 100.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
        (1, "T1_local", [{"seat": 0, "seed": s, "score": 250.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
        (2, "T2_ply1", [{"seat": 0, "seed": s, "score": 450.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
        (3, "T3_full", [{"seat": 0, "seed": s, "score": 700.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
    ]
    st_perf = compute_skill_trace(perfect_tiers)
    assert st_perf["ols_slope_beta"] > 150.0, st_perf
    assert abs(st_perf["spearman_rho_skill"] - 1.0) < 1e-9, st_perf
    assert abs(st_perf["spearman_rho_tier_means"] - 1.0) < 1e-9, st_perf
    assert st_perf["monotonic_tier_means"] is True
    assert all(c["win_rate"] == 1.0 and c["wilcoxon_p_one_sided"] < 0.01 for c in st_perf["adjacent_comparisons"])

    inverted_tiers = [
        (0, "T0_random", [{"seat": 0, "seed": s, "score": 700.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
        (1, "T1_local", [{"seat": 0, "seed": s, "score": 400.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
        (2, "T2_full", [{"seat": 0, "seed": s, "score": 100.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
    ]
    st_inv = compute_skill_trace(inverted_tiers)
    assert st_inv["ols_slope_beta"] < -200.0, st_inv
    assert abs(st_inv["spearman_rho_skill"] - (-1.0)) < 1e-9, st_inv
    assert st_inv["monotonic_tier_means"] is False
    assert st_inv["top_vs_bottom"]["win_rate"] == 0.0
    print(
        f"[PASS] Dim 1 Skill Trace: perfect(beta={st_perf['ols_slope_beta']}, rho={st_perf['spearman_rho_skill']}, "
        f"p={st_perf['top_vs_bottom']['wilcoxon_p_one_sided']}) vs inverted(beta={st_inv['ols_slope_beta']}, rho={st_inv['spearman_rho_skill']})"
    )

    # 2. Dims 2, 3, 4, 8, 9 on synthetic Wave 4 decisive comeback vs ping-pong + legacy fallback
    decisive_dir = _make_synthetic_case(root / "synth_decisive_w4", outcome=True, wave4=True, ping_pong=False, comeback=True, with_narrative=True)
    pingpong_dir = _make_synthetic_case(root / "synth_pingpong_w4", wave4=True, ping_pong=True, comeback=True, with_narrative=False)
    legacy_dir = _make_synthetic_case(root / "synth_legacy", outcome=True, wave4=False, ping_pong=False, comeback=False, with_narrative=False)

    m_dec = experience_metrics(decisive_dir, seat=0)
    m_pp = experience_metrics(pingpong_dir, seat=0)
    m_leg = experience_metrics(legacy_dir, seat=0)

    # Dim 2 checks
    assert m_dec["tactical_schema"] == "wave4"
    assert m_dec["tactical_entropy"] > 0.95, m_dec["tactical_entropy"]
    assert m_dec["dead_tactic_rate"] == 0.0
    assert m_dec["tactical_appropriateness"]["withdrawal_adverse_rate"] == 1.0
    assert m_dec["tactical_appropriateness"]["siege_fortified_rate"] == 1.0
    assert m_dec["tactical_appropriateness"]["encirclement_exposed_rate"] == 1.0
    assert m_leg["tactical_schema"] == "legacy"
    assert m_leg["tactical_appropriateness"]["overall_appropriateness"] is None
    print(
        f"[PASS] Dim 2 Tactical Diversity: wave4(H={m_dec['tactical_entropy']}, dead={m_dec['dead_tactic_rate']}, "
        f"app={m_dec['tactical_appropriateness']['overall_appropriateness']}) | legacy(H={m_leg['tactical_entropy']})"
    )

    # Dim 3 checks
    assert m_dec["ludii_drama"] > 0.25 and m_dec["max_comeback_deficit"] > 0.15, m_dec
    assert m_dec["lead_changes_per_30r"] >= 1.0
    assert m_dec["swing_volatility"] > 0.0
    assert m_dec["surge_territorial_coupling"] > 0.30, m_dec["surge_territorial_coupling"]
    assert m_leg["ludii_drama"] == 0.0 and m_leg["max_comeback_deficit"] == 0.0
    print(
        f"[PASS] Dim 3 Tension/Drama: comeback(drama={m_dec['ludii_drama']}, deficit={m_dec['max_comeback_deficit']}, "
        f"flips/30r={m_dec['lead_changes_per_30r']}, r_surge={m_dec['surge_territorial_coupling']}) | wire-to-wire(drama={m_leg['ludii_drama']})"
    )

    # Dim 4 checks: decisive breakthrough (1.0) vs pure ping-pong (<= 0.1)
    assert m_dec["decisive_breakthrough_rate"] == 1.0, m_dec["decisive_breakthrough_rate"]
    assert m_pp["decisive_breakthrough_rate"] <= 0.10, m_pp["decisive_breakthrough_rate"]
    assert m_dec["late_choke_ratio"] is not None and m_dec["late_choke_ratio"] > 0.5
    print(
        f"[PASS] Dim 4 War Pacing: decisive_breakthrough={m_dec['decisive_breakthrough_rate']} vs "
        f"ping_pong={m_pp['decisive_breakthrough_rate']} | late_choke={m_dec['late_choke_ratio']}"
    )

    # Dim 8 checks: causal arc linkage, career arcs, force_preserved, diplomacy consequence, veteran lineages
    assert m_dec["narrative_telemetry_present"] is True
    assert abs(m_dec["causal_arc_continuity"] - 0.5) < 1e-6, m_dec["causal_arc_continuity"]
    assert m_dec["commander_career_arcs"] == 1
    assert m_dec["force_preserved_events"] == 2
    assert m_dec["diplomatic_consequence_rate"] == 1.0
    assert m_dec["veteran_regiment_lineages"] == 2
    assert m_leg["narrative_telemetry_present"] is False
    assert m_leg["causal_arc_continuity"] is None and m_leg["commander_career_arcs"] == 0
    print(
        f"[PASS] Dim 8 Emergent Narrative: continuity={m_dec['causal_arc_continuity']}, "
        f"arcs={m_dec['commander_career_arcs']}, preserved={m_dec['force_preserved_events']}, "
        f"dip_conseq={m_dec['diplomatic_consequence_rate']}, veterans={m_dec['veteran_regiment_lineages']}"
    )

    # Dim 9 checks: delegation offload (6 / (4+6) = 0.60), APT, HLDR
    assert m_dec["delegation_source"] == "theater_metrics"
    assert abs(m_dec["delegation_offload_ratio"] - 0.60) < 1e-6, m_dec["delegation_offload_ratio"]
    assert m_dec["human_apt_median"] == 6.0 and m_dec["human_apt_p95"] == 6.0
    assert abs(m_dec["high_leverage_decision_ratio"] - (5.0 / 6.0)) < 1e-3, m_dec["high_leverage_decision_ratio"]
    assert m_leg["delegation_source"] == "commands_fallback"
    print(
        f"[PASS] Dim 9 Cognitive Load: offload={m_dec['delegation_offload_ratio']} ({m_dec['delegation_source']}), "
        f"APT med/p95={m_dec['human_apt_median']}/{m_dec['human_apt_p95']}, HLDR={m_dec['high_leverage_decision_ratio']}"
    )

    # 3. Dim 5 — Counterfactual Agency: 4/4 Pareto Frontier vs 1/4 No-Brainer
    pareto_full_rows = [
        {"decision_id": "d1", "option": "push", "owned_cities": "1,2,3,4", "front_tiles": "10,11", "final_strength": 1500, "econ_score": 400, "axis_territory": 9, "axis_force": 5, "axis_economy": 4, "axis_coalition": 3},
        {"decision_id": "d1", "option": "defend", "owned_cities": "1,2", "front_tiles": "20,21", "final_strength": 2400, "econ_score": 600, "axis_territory": 4, "axis_force": 10, "axis_economy": 6, "axis_coalition": 5},
        {"decision_id": "d1", "option": "reform", "owned_cities": "1,5", "front_tiles": "30,31", "final_strength": 1700, "econ_score": 1100, "axis_territory": 5, "axis_force": 6, "axis_economy": 10, "axis_coalition": 4},
        {"decision_id": "d1", "option": "coalition", "owned_cities": "1,6", "front_tiles": "40,41", "final_strength": 1600, "econ_score": 550, "axis_territory": 5, "axis_force": 6, "axis_economy": 5, "axis_coalition": 10},
    ]
    ag_full = compute_agency_metrics(pareto_full_rows)
    assert ag_full["pareto_non_dominance_ratio"] == 1.0 and ag_full["no_brainer_rate"] == 0.0
    assert ag_full["cdd_composite"] > 0.40

    nobrainer_tsv = root / "nobrainer.tsv"
    _write_tsv(
        nobrainer_tsv,
        ["decision_id", "option", "owned_cities", "front_tiles", "final_strength", "econ_score", "axis_territory", "axis_force", "axis_economy", "axis_coalition"],
        [
            ["d2", "dominant", "1,2,3,4", "10,11", 2500, 1200, 10, 10, 10, 10],
            ["d2", "weak_a", "1,2", "10,12", 1400, 500, 5, 6, 4, 5],
            ["d2", "weak_b", "1,3", "10,13", 1300, 450, 4, 5, 5, 4],
            ["d2", "weak_c", "1", "10,14", 1200, 400, 3, 4, 3, 3],
        ],
    )
    ag_nb = compute_agency_metrics(nobrainer_tsv)
    assert abs(ag_nb["pareto_non_dominance_ratio"] - 0.25) < 1e-6 and ag_nb["no_brainer_rate"] == 1.0
    print(
        f"[PASS] Dim 5 Agency: 4/4 Pareto(ratio={ag_full['pareto_non_dominance_ratio']}, CDD={ag_full['cdd_composite']}, "
        f"opp_cost={ag_full['mean_opportunity_cost']}) vs 1/4 No-Brainer(ratio={ag_nb['pareto_non_dominance_ratio']}, nb_rate={ag_nb['no_brainer_rate']})"
    )

    # 4. Dim 6 — Blunder Recovery Elasticity R_rec
    br_good = compute_blunder_recovery_metrics(
        {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30, "power_curve": [2500, 2800, 3200]},
        {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18, "power_curve": [2500, 1800, 1900]},
        {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27, "power_curve": [2500, 1800, 2900]},
        seat=0,
    )
    assert abs(br_good["recovery_elasticity"] - 0.70) < 1e-6, br_good
    br_snowball = compute_blunder_recovery_metrics(
        {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
        {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
        {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
        seat=0,
    )
    assert br_snowball["recovery_elasticity"] == 0.0
    br_offset = compute_blunder_recovery_metrics(
        {"seat": 0, "seed": "1806", "score": 362.2, "final_cities": 28, "power_by_round": {8: 430.0, 11: 420.0}},
        {"seat": 0, "seed": "1806", "score": 602.9, "final_cities": 29, "power_by_round": {8: 323.55, 11: 343.35}},
        {"seat": 0, "seed": "1806", "score": 1050.95, "final_cities": 33, "power_by_round": {8: 323.55, 11: 500.0}},
        seat=0,
    )
    assert abs(br_offset["recovery_elasticity"] - (448.05 / 106.45)) < 1e-12, br_offset
    assert br_offset["shared_rounds"] == [8, 11] and br_offset["max_gap_round"] == 8, br_offset
    assert abs(br_offset["transient_gap"] - 106.45) < 1e-12 and "8" in br_offset["clean_power_by_round"], br_offset
    br_cross_seed = compute_blunder_recovery_metrics(
        {"seat": 0, "seed": "1815", "score": 491.8, "final_cities": 29},
        {"seat": 0, "seed": "1815", "score": -1139.7, "final_cities": 14},
        {"seat": 0, "seed": "1806", "score": 1050.95, "final_cities": 33},
        seat=0,
        expected_seed=1815,
    )
    assert br_cross_seed.get("triplet_valid") is False and br_cross_seed["recovery_elasticity"] is None, br_cross_seed
    br_dup_batch = run_batch_metrics({
        "seat": 0,
        "blunder_recovery": [
            {
                "seed": 1805,
                "clean_dir": {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
                "blunder_local_dir": {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
                "blunder_enhanced_dir": {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27},
            },
            {
                "seed": 1805,
                "clean_dir": {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
                "blunder_local_dir": {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
                "blunder_enhanced_dir": {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27},
            },
        ],
    })["blunder_recovery"]
    assert br_dup_batch.get("triplet_valid") is False and br_dup_batch["transient_alignment"] == "duplicate_campaign_identity", br_dup_batch
    assert br_dup_batch["mean_recovery_elasticity"] is None, br_dup_batch
    obs_diff = compute_observatory_diff([pingpong_dir], [decisive_dir], seat=0)
    assert obs_diff["mode"] == "non_blocking_distribution_telemetry"
    assert obs_diff["metric_distributions"]["decisive_breakthrough_rate"]["delta_mean"] > 0.8
    return br_good, br_snowball, br_offset
