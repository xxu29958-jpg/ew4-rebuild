"""Multi-run cohort aggregators for Dim 1 (Skill Trace) and Dim 7 (Replayability)."""
from __future__ import annotations

from collections import Counter, defaultdict
import os
from pathlib import Path
import statistics
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union

from .combat_and_endgame import _extract_campaign_record
from .io_and_identity import (
    _folder_campaign_identity,
    _normalize_declared_seeds,
    _safe_int,
    exact_sign_test_p,
    jaccard_distance,
    jensen_shannon_divergence,
    normalized_levenshtein_distance,
    ols_slope,
    records,
    round,
    shannon_entropy_bits,
    spearman_rho,
    wilcoxon_signed_rank_p,
)


def compute_skill_trace(
    tier_runs: Sequence[Union[Tuple[int, str, Sequence[Any]], Dict[str, Any]]],
    seat: Optional[int] = None,
    expected_seeds: Any = None,
    extra_cohort_error: Optional[str] = None,
) -> Dict[str, Any]:
    """Dim 1 — Ludii Skill Trace across ordered capability tiers on matched seeds."""
    normalized_tiers: List[Tuple[int, str, Sequence[Any], Optional[int]]] = []
    for entry in tier_runs:
        if isinstance(entry, dict):
            t_seat = entry.get("seat", seat) if ("seat" in entry and entry["seat"] is not None) else seat
            normalized_tiers.append(
                (int(entry["tier_idx"]), str(entry["tier_name"]), entry["case_dirs"], t_seat)
            )
        else:
            t_idx, t_name, c_dirs = entry
            normalized_tiers.append((int(t_idx), str(t_name), c_dirs, seat))
    normalized_tiers.sort(key=lambda item: item[0])
    if len(normalized_tiers) < 2:
        raise ValueError("compute_skill_trace requires at least 2 ordered tiers")
    if len({item[0] for item in normalized_tiers}) != len(normalized_tiers):
        raise ValueError("Duplicate tier_idx in skill_trace")

    decl_seeds, decl_err = _normalize_declared_seeds(expected_seeds)
    cohort_reasons: List[str] = []
    if extra_cohort_error:
        cohort_reasons.append(extra_cohort_error)
    tier_summaries: List[Dict[str, Any]] = []
    scores_by_tier_key: Dict[int, Dict[Tuple[int, str], float]] = {}
    all_tier_x: List[float] = []
    all_scores_y: List[float] = []
    key_scores: Dict[Tuple[int, str], List[Tuple[int, float]]] = defaultdict(list)
    seen_folders_across_tiers: set[str] = set()

    for tier_idx, tier_name, case_dirs, tier_seat in normalized_tiers:
        for c in case_dirs:
            if isinstance(c, (Path, str)):
                norm_f = os.path.normcase(os.path.abspath(str(c)))
                if norm_f in seen_folders_across_tiers:
                    cohort_reasons.append(f"duplicate campaign folder {c} across skill_trace tiers")
                seen_folders_across_tiers.add(norm_f)
        recs = [_extract_campaign_record(c, seat=tier_seat) for c in case_dirs]
        bad_id = next((r["_identity_mismatch"] for r in recs if r.get("_identity_mismatch")), None)
        if bad_id is not None and str(bad_id) not in cohort_reasons:
            cohort_reasons.append(str(bad_id))
        if any(r.get("_missing_rounds_tsv") for r in recs):
            cohort_reasons.append(f"missing rounds.tsv in skill_trace tier {tier_name}")
        scores = [r["score"] for r in recs]
        per_key: Dict[Tuple[int, str], float] = {}
        seen_tier_saves: set[str] = set()
        seen_tier_r1docs: set[str] = set()
        for r in recs:
            k = (r["seat"], r["seed"])
            if k in per_key:
                cohort_reasons.append(f"duplicate (seat, seed) {k} in skill_trace tier {tier_name}")
            sv_sha = r.get("_initial_save_sha256")
            if isinstance(sv_sha, str) and sv_sha:
                if sv_sha in seen_tier_saves:
                    cohort_reasons.append(f"duplicate initial.ew4save seed witness in skill_trace tier {tier_name}")
                seen_tier_saves.add(sv_sha)
            r1_sig = r.get("_r1doc_sig")
            if isinstance(r1_sig, str) and r1_sig:
                if r1_sig in seen_tier_r1docs:
                    cohort_reasons.append(f"duplicate Round-1 doctrine seed witness in skill_trace tier {tier_name}")
                seen_tier_r1docs.add(r1_sig)
            per_key[k] = r["score"]
            all_tier_x.append(float(tier_idx))
            all_scores_y.append(r["score"])
            key_scores[k].append((tier_idx, r["score"]))
        if not per_key:
            cohort_reasons.append(f"empty tier {tier_name} in skill_trace")
        scores_by_tier_key[tier_idx] = per_key
        tier_summaries.append({
            "tier_idx": tier_idx,
            "tier_name": tier_name,
            "n_runs": len(recs),
            "mean_score": statistics.mean(scores) if scores else 0.0,
            "median_score": statistics.median(scores) if scores else 0.0,
            "std_score": statistics.stdev(scores) if len(scores) >= 2 else 0.0,
            "mean_final_cities": statistics.mean(r["final_cities"] for r in recs) if recs else 0.0,
            "win_rate": sum(1 for r in recs if r["player_won"] is True) / max(1, len(recs)),
            "survival_rate": sum(1 for r in recs if r["survived"]) / max(1, len(recs)),
            "scores_by_seed": {f"{k[0]}:{k[1]}": v for k, v in sorted(per_key.items())},
        })

    tier_key_sets = [set(scores_by_tier_key[t["tier_idx"]].keys()) for t in tier_summaries]
    all_obs_seats = sorted({k[0] for ks in tier_key_sets for k in ks})
    if len(all_obs_seats) > 1:
        cohort_reasons.append(f"cross-seat skill_trace mixes seats {all_obs_seats}")
    if tier_key_sets and any(ks != tier_key_sets[0] for ks in tier_key_sets[1:]):
        cohort_reasons.append("mismatched campaign (seat, seed) sets across skill_trace tiers")
    if decl_err is not None:
        cohort_reasons.append(decl_err)
    elif decl_seeds is not None:
        for t_sum in tier_summaries:
            obs_t_seeds = {k.split(":", 1)[1] for k in t_sum["scores_by_seed"].keys() if ":" in k}
            if len(obs_t_seeds) != len(t_sum["scores_by_seed"]) or obs_t_seeds != set(decl_seeds):
                cohort_reasons.append("skill_trace tier seeds disagree with declared seeds")
                break

    if cohort_reasons:
        def _null_pair(idx_lo: int, name_lo: str, idx_hi: int, name_hi: str) -> Dict[str, Any]:
            common = sorted(set(scores_by_tier_key[idx_lo].keys()) & set(scores_by_tier_key[idx_hi].keys()))
            return {
                "lower_tier_idx": idx_lo,
                "lower_tier_name": name_lo,
                "higher_tier_idx": idx_hi,
                "higher_tier_name": name_hi,
                "matched_pairs": len(common),
                "wins": None,
                "losses": None,
                "ties": None,
                "win_rate": None,
                "strict_win_rate": None,
                "mean_delta": None,
                "median_delta": None,
                "sign_test_p_two_sided": None,
                "sign_test_p_one_sided": None,
                "wilcoxon_p_two_sided": None,
                "wilcoxon_p_one_sided": None,
            }

        out_st_inv: Dict[str, Any] = {
            "precision_mode": "float64_unrounded",
            "cohort_valid": False,
            "cohort_error": "; ".join(cohort_reasons),
            "n_tiers": len(tier_summaries),
            "tiers": tier_summaries,
            "ols_slope_beta": None,
            "tier_mean_ols_slope_beta": None,
            "spearman_rho_skill": None,
            "spearman_rho_raw": None,
            "spearman_rho_tier_means": None,
            "monotonic_tier_means": None,
            "adjacent_comparisons": [
                _null_pair(
                    tier_summaries[i]["tier_idx"],
                    tier_summaries[i]["tier_name"],
                    tier_summaries[i + 1]["tier_idx"],
                    tier_summaries[i + 1]["tier_name"],
                )
                for i in range(len(tier_summaries) - 1)
            ],
            "top_vs_bottom": _null_pair(
                tier_summaries[0]["tier_idx"],
                tier_summaries[0]["tier_name"],
                tier_summaries[-1]["tier_idx"],
                tier_summaries[-1]["tier_name"],
            ),
        }
        if decl_seeds is not None:
            out_st_inv["declared_seeds"] = decl_seeds
        return out_st_inv

    # Seed-centered scores isolate tier skill signal from seed difficulty variance
    centered_x: List[float] = []
    centered_y: List[float] = []
    for _, pairs in key_scores.items():
        if len(pairs) >= 2:
            m_k = sum(sc for _, sc in pairs) / len(pairs)
            for t_idx, sc in pairs:
                centered_x.append(float(t_idx))
                centered_y.append(sc - m_k)

    tier_xs = [float(t["tier_idx"]) for t in tier_summaries]
    tier_means = [float(t["mean_score"]) for t in tier_summaries]
    ols_beta = ols_slope(all_tier_x, all_scores_y)
    tier_mean_ols_beta = ols_slope(tier_xs, tier_means)
    rho_raw = spearman_rho(all_tier_x, all_scores_y)
    rho_matched = spearman_rho(centered_x, centered_y) if len(centered_x) >= 2 else rho_raw
    rho_tier_means = spearman_rho(tier_xs, tier_means)
    monotonic_tier_means = all(a < b for a, b in zip(tier_means, tier_means[1:]))

    def _compare_pair(idx_lo: int, name_lo: str, idx_hi: int, name_hi: str) -> Dict[str, Any]:
        map_lo = scores_by_tier_key[idx_lo]
        map_hi = scores_by_tier_key[idx_hi]
        common = sorted(set(map_lo.keys()) & set(map_hi.keys()))
        diffs = [map_hi[k] - map_lo[k] for k in common]
        wins = sum(1 for d in diffs if d > 1e-9)
        losses = sum(1 for d in diffs if d < -1e-9)
        ties = len(diffs) - wins - losses
        win_rate = (wins + 0.5 * ties) / len(diffs) if diffs else 0.0
        strict_wr = wins / len(diffs) if diffs else 0.0
        sign_p2, sign_p1 = exact_sign_test_p(wins, losses)
        wilc_p2, wilc_p1 = wilcoxon_signed_rank_p(diffs)
        return {
            "lower_tier_idx": idx_lo,
            "lower_tier_name": name_lo,
            "higher_tier_idx": idx_hi,
            "higher_tier_name": name_hi,
            "matched_pairs": len(common),
            "wins": wins,
            "losses": losses,
            "ties": ties,
            "win_rate": win_rate,
            "strict_win_rate": strict_wr,
            "mean_delta": statistics.mean(diffs) if diffs else 0.0,
            "median_delta": statistics.median(diffs) if diffs else 0.0,
            "sign_test_p_two_sided": sign_p2,
            "sign_test_p_one_sided": sign_p1,
            "wilcoxon_p_two_sided": wilc_p2,
            "wilcoxon_p_one_sided": wilc_p1,
        }

    adjacent_comparisons = [
        _compare_pair(
            tier_summaries[i]["tier_idx"],
            tier_summaries[i]["tier_name"],
            tier_summaries[i + 1]["tier_idx"],
            tier_summaries[i + 1]["tier_name"],
        )
        for i in range(len(tier_summaries) - 1)
    ]
    top_vs_bottom = _compare_pair(
        tier_summaries[0]["tier_idx"],
        tier_summaries[0]["tier_name"],
        tier_summaries[-1]["tier_idx"],
        tier_summaries[-1]["tier_name"],
    )

    return {
        "precision_mode": "float64_unrounded",
        "n_tiers": len(tier_summaries),
        "tiers": tier_summaries,
        "ols_slope_beta": ols_beta,
        "tier_mean_ols_slope_beta": tier_mean_ols_beta,
        "spearman_rho_skill": rho_matched,
        "spearman_rho_raw": rho_raw,
        "spearman_rho_tier_means": rho_tier_means,
        "monotonic_tier_means": monotonic_tier_means,
        "adjacent_comparisons": adjacent_comparisons,
        "top_vs_bottom": top_vs_bottom,
    }


def compute_replayability_metrics(
    seed_case_dirs: Sequence[Union[Path, str]],
    seat: Optional[int] = None,
    expected_seeds: Any = None,
) -> Dict[str, Any]:
    """Dim 7 — van Lent & Riedl Multi-Seed Replayability & Narrative Divergence."""
    dirs = [Path(d) for d in seed_case_dirs]
    if len(dirs) < 2:
        raise ValueError("compute_replayability_metrics requires at least 2 seed run directories")
    norm_dirs = [os.path.normcase(os.path.abspath(str(d))) for d in dirs]
    if len(norm_dirs) != len(set(norm_dirs)):
        raise ValueError("Duplicate seed run directory in replayability cohort")

    decl_seeds, decl_err = _normalize_declared_seeds(expected_seeds)
    fids = [_folder_campaign_identity(d) for d in dirs]
    exp_seeds = [fid.get("exp_seed") for fid in fids]
    exp_seats = [fid.get("exp_seat") for fid in fids]
    eff_hint_seeds = [fid["cohort_seed"] for fid in fids]
    conflicting_idx: set[int] = {
        idx for idx, fid in enumerate(fids) if fid.get("sidecar_conflict")
    }
    first_by_save_sha: Dict[str, int] = {}
    first_by_r1doc: Dict[str, int] = {}
    for idx, fid in enumerate(fids):
        sv_sha = fid.get("initial_save_sha256")
        if isinstance(sv_sha, str) and sv_sha:
            if sv_sha in first_by_save_sha:
                p_idx = first_by_save_sha[sv_sha]
                if eff_hint_seeds[idx] != eff_hint_seeds[p_idx]:
                    conflicting_idx.add(idx)
                if eff_hint_seeds[idx] is not None:
                    eff_hint_seeds[idx] = eff_hint_seeds[p_idx]
            else:
                first_by_save_sha[sv_sha] = idx
        r1_sig = fid.get("r1doc_sig")
        if isinstance(r1_sig, str) and r1_sig:
            if r1_sig in first_by_r1doc:
                p_idx = first_by_r1doc[r1_sig]
                if eff_hint_seeds[idx] != eff_hint_seeds[p_idx]:
                    conflicting_idx.add(idx)
                if eff_hint_seeds[idx] is not None:
                    eff_hint_seeds[idx] = eff_hint_seeds[p_idx]
            else:
                first_by_r1doc[r1_sig] = idx
    obs_seeds = [s for s in eff_hint_seeds if s is not None]
    distinct_seeds = sorted(set(obs_seeds))
    obs_seats = [int(fid["hint_seat"]) for fid in fids if fid.get("hint_seat") is not None]
    distinct_seats = sorted(set(obs_seats))

    missing_exp_dirs = [
        str(d) for d, s, st in zip(dirs, exp_seeds, exp_seats) if s is None or st is None
    ]
    conflicting_exp_dirs = [str(dirs[idx]) for idx in sorted(conflicting_idx)]
    cohort_reasons: List[str] = []
    if len({fid["scenario"] for fid in fids if fid["scenario"]}) > 1:
        cohort_reasons.append("replayability cohort mixes scenarios")
    if conflicting_exp_dirs:
        cohort_reasons.append("conflicting campaign sidecar metadata across replayability cohort")
    if missing_exp_dirs:
        cohort_reasons.append("incomplete campaign seed metadata across replayability cohort")
    if len(distinct_seeds) < len(obs_seeds) or len(distinct_seeds) < len(dirs):
        cohort_reasons.append(
            f"replayability cohort has {len(distinct_seeds)} distinct seed(s) across {len(dirs)} runs"
        )
    if len(distinct_seats) > 1:
        cohort_reasons.append(f"cross-seat replayability cohort mixes seats {distinct_seats}")
    elif seat is not None and distinct_seats and int(seat) != distinct_seats[0]:
        cohort_reasons.append(f"requested seat {seat} disagrees with cohort experiment.tsv seat {distinct_seats[0]}")
    if decl_err is not None:
        cohort_reasons.append(decl_err)
    elif decl_seeds is not None:
        if len(obs_seeds) != len(dirs) or len(distinct_seeds) != len(decl_seeds) or set(distinct_seeds) != set(decl_seeds):
            cohort_reasons.append("replayability seeds disagree with declared seeds")

    if cohort_reasons:
        rep_seat_out: Optional[int] = (
            int(seat)
            if (seat is not None and distinct_seats == [int(seat)])
            else (distinct_seats[0] if len(distinct_seats) == 1 else None)
        )
        out_rep_inv: Dict[str, Any] = {
            "precision_mode": "float64_unrounded",
            "cohort_valid": False,
            "cohort_error": "; ".join(cohort_reasons),
            "case_dirs": [str(d) for d in dirs],
            "missing_experiment_dirs": missing_exp_dirs,
            "n_seeds": len(distinct_seeds),
            "n_runs": len(dirs),
            "n_seats": len(distinct_seats),
            "observed_seats": distinct_seats,
            "distinct_seeds": distinct_seeds,
            "seat": rep_seat_out,
            "focal_captured_city_jaccard_distance": None,
            "global_captured_city_jaccard_distance": None,
            "global_city_conqueror_jaccard_distance": None,
            "diplomatic_graph_jaccard_distance": None,
            "opening_axis_jsd": None,
            "focal_opening_sector_jsd": None,
            "focal_opening_target_jsd": None,
            "focal_city_milestone_levenshtein": None,
            "global_city_milestone_levenshtein": None,
            "entropy_retention_curve": {},
            "doctrine_entropy_retention_ratio": None,
        }
        if conflicting_exp_dirs:
            out_rep_inv["conflicting_experiment_dirs"] = conflicting_exp_dirs
        if decl_seeds is not None:
            out_rep_inv["declared_seeds"] = decl_seeds
        return out_rep_inv

    if seat is None:
        seat = distinct_seats[0] if distinct_seats else 0

    all_have_cities = all((d / "cities.tsv").is_file() for d in dirs)
    all_have_dip = all((d / "diplomacy-events.tsv").is_file() for d in dirs)
    all_have_rounds = all((d / "rounds.tsv").is_file() for d in dirs)
    all_have_tm = all((d / "theater-metrics.tsv").is_file() for d in dirs)

    focal_captured_sets: List[set[int]] = []
    global_captured_sets: List[set[int]] = []
    global_conqueror_sets: List[set[Tuple[int, int]]] = []
    dip_graph_sets: List[set[Tuple[int, int, str, str]]] = []
    opening_axis_global: List[Counter[Tuple[int, str]]] = []
    opening_sector_focal: List[Counter[str]] = []
    opening_target_focal: List[Counter[str]] = []
    focal_milestones: List[List[str]] = []
    global_milestones: List[List[str]] = []

    # Per-run checkpoint snapshots for R1..R36 entropy retention curve
    doc_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    sec_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    tgt_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    run_max_rounds: List[int] = []
    tm_max_rounds: List[int] = []

    for d in dirs:
        # 1. cities.tsv (require complete cohort)
        if all_have_cities:
            c_rows = list(records(d / "cities.tsv"))
            c_rows.sort(key=lambda r: (_safe_int(r.get("round"), 0), _safe_int(r.get("step"), 0)))
            focal_caps: set[int] = set()
            global_caps: set[int] = set()
            global_conq: set[Tuple[int, int]] = set()
            f_seq: List[str] = []
            g_seq: List[str] = []
            for r in c_rows:
                tile = int(r["tile"])
                prev_s = int(r["previous_seat"])
                new_s = int(r["new_seat"])
                global_caps.add(tile)
                global_conq.add((tile, new_s))
                g_tok = f"{tile}:{new_s}"
                if not g_seq or g_seq[-1] != g_tok:
                    g_seq.append(g_tok)
                if new_s == seat:
                    focal_caps.add(tile)
                if new_s == seat or prev_s == seat:
                    f_tok = f"{tile}:{new_s}"
                    if not f_seq or f_seq[-1] != f_tok:
                        f_seq.append(f_tok)
            focal_captured_sets.append(focal_caps)
            global_captured_sets.append(global_caps)
            global_conqueror_sets.append(global_conq)
            focal_milestones.append(f_seq)
            global_milestones.append(g_seq)

        # 2. diplomacy-events.tsv (require complete cohort)
        if all_have_dip:
            edges: set[Tuple[int, int, str, str]] = set()
            for r in records(d / "diplomacy-events.tsv"):
                a = _safe_int(r.get("actor_a", r.get("country_a", -1)), -1)
                b = _safe_int(r.get("actor_b", r.get("country_b", -1)), -1)
                new_st = str(r.get("new_status", "")).strip().lower()
                reason = str(r.get("reason", "")).strip().lower()
                edges.add((a, b, new_st, reason))
            dip_graph_sets.append(edges)

        # 3. rounds.tsv (require complete cohort for opening axes + focus/target entropies)
        if all_have_rounds:
            oa_glob: Counter[Tuple[int, str]] = Counter()
            os_foc: Counter[str] = Counter()
            ot_foc: Counter[str] = Counter()
            max_r = 1
            for r in records(d / "rounds.tsv"):
                rnd = int(r["round"])
                c_seat = int(r["seat"])
                if rnd > max_r:
                    max_r = rnd
                sec = str(r.get("sector", "-1")).strip()
                tgt = str(r.get("target", "-1")).strip()
                if 1 <= rnd <= 5:
                    if sec != "-1":
                        oa_glob[(c_seat, sec)] += 1
                    if c_seat == seat:
                        if sec != "-1":
                            os_foc[sec] += 1
                        if tgt != "-1":
                            ot_foc[tgt] += 1
                if rnd in (1, 2, 6, 12, 24, 36):
                    sec_by_round_seat[rnd][c_seat][sec] += 1
                    tgt_by_round_seat[rnd][c_seat][tgt] += 1
            run_max_rounds.append(max_r)
            opening_axis_global.append(oa_glob)
            opening_sector_focal.append(os_foc)
            opening_target_focal.append(ot_foc)

        # 4. theater-metrics.tsv (require complete cohort so a subset never masquerades as full cohort)
        if all_have_tm:
            max_tm_r = 0
            for r in records(d / "theater-metrics.tsv"):
                rnd = int(r["round"])
                if rnd > max_tm_r:
                    max_tm_r = rnd
                if rnd in (1, 2, 6, 12, 24, 36):
                    doc_by_round_seat[rnd][int(r["seat"])][r["doctrine"]] += 1
            tm_max_rounds.append(max_tm_r)

    def _mean_pairwise(items: Sequence[Any], dist_fn) -> float:
        vals = [
            dist_fn(items[i], items[j])
            for i in range(len(items))
            for j in range(i + 1, len(items))
        ]
        return (sum(vals) / len(vals)) if vals else 0.0

    focal_city_j: Optional[float] = _mean_pairwise(focal_captured_sets, jaccard_distance) if all_have_cities else None
    global_city_j: Optional[float] = _mean_pairwise(global_captured_sets, jaccard_distance) if all_have_cities else None
    global_conq_j: Optional[float] = _mean_pairwise(global_conqueror_sets, jaccard_distance) if all_have_cities else None
    dip_j: Optional[float] = _mean_pairwise(dip_graph_sets, jaccard_distance) if all_have_dip else None

    opening_jsd_global: Optional[float] = _mean_pairwise(opening_axis_global, jensen_shannon_divergence) if all_have_rounds else None
    opening_jsd_focal_sec: Optional[float] = _mean_pairwise(opening_sector_focal, jensen_shannon_divergence) if all_have_rounds else None
    opening_jsd_focal_tgt: Optional[float] = _mean_pairwise(opening_target_focal, jensen_shannon_divergence) if all_have_rounds else None

    focal_lev: Optional[float] = _mean_pairwise(focal_milestones, normalized_levenshtein_distance) if all_have_cities else None
    global_lev: Optional[float] = _mean_pairwise(global_milestones, normalized_levenshtein_distance) if all_have_cities else None

    # Entropy retention curve across R1..R36 (every checkpoint reached by >= 2 runs)
    reach_rounds_src = run_max_rounds if all_have_rounds else (tm_max_rounds if all_have_tm else [])
    checkpoints = [
        ep for ep in (1, 2, 6, 12, 24, 36)
        if sum(1 for mr in reach_rounds_src if mr >= ep) >= 2
    ]
    entropy_curve: Dict[str, Dict[str, Any]] = {}
    for ep in checkpoints:
        doc_h = [shannon_entropy_bits(c) for c in doc_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_tm else []
        sec_h = [shannon_entropy_bits(c) for c in sec_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_rounds else []
        tgt_h = [shannon_entropy_bits(c) for c in tgt_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_rounds else []
        entropy_curve[f"R{ep}"] = {
            "seeds_reaching_round": sum(1 for mr in reach_rounds_src if mr >= ep),
            "mean_doctrine_entropy_bits": (statistics.mean(doc_h) if doc_h else None) if all_have_tm else None,
            "diverse_doctrine_nations": (sum(1 for h in doc_h if h > 0.0) if doc_h else 0) if all_have_tm else None,
            "mean_focus_sector_entropy_bits": (statistics.mean(sec_h) if sec_h else 0.0) if all_have_rounds else None,
            "diverse_focus_sector_nations": sum(1 for h in sec_h if h > 0.0) if all_have_rounds else None,
            "mean_target_entropy_bits": (statistics.mean(tgt_h) if tgt_h else 0.0) if all_have_rounds else None,
            "diverse_target_nations": sum(1 for h in tgt_h if h > 0.0) if all_have_rounds else None,
        }

    retention_ratio: Optional[float] = None
    if all_have_tm and checkpoints:
        h_first = entropy_curve[f"R{checkpoints[0]}"]["mean_doctrine_entropy_bits"]
        h_last = entropy_curve[f"R{checkpoints[-1]}"]["mean_doctrine_entropy_bits"]
        if h_first is not None and h_last is not None and h_first > 1e-9:
            retention_ratio = h_last / h_first

    return {
        "precision_mode": "float64_unrounded",
        "case_dirs": [str(d) for d in dirs],
        "n_seeds": len(dirs),
        "seat": seat,
        "focal_captured_city_jaccard_distance": focal_city_j,
        "global_captured_city_jaccard_distance": global_city_j,
        "global_city_conqueror_jaccard_distance": global_conq_j,
        "diplomatic_graph_jaccard_distance": dip_j,
        "opening_axis_jsd": opening_jsd_global,
        "focal_opening_sector_jsd": opening_jsd_focal_sec,
        "focal_opening_target_jsd": opening_jsd_focal_tgt,
        "focal_city_milestone_levenshtein": focal_lev,
        "global_city_milestone_levenshtein": global_lev,
        "entropy_retention_curve": entropy_curve,
        "doctrine_entropy_retention_ratio": retention_ratio,
    }
