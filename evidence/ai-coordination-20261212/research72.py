"""Bounded numerical and seeded optimization equivalence. No games or private data required."""
from pathlib import Path
import hashlib
import json
import random
import sys

sys.path.insert(0, str(Path.cwd() / "tools"))
import map_elites_doctrines as me
import metagame_alpha_rank as ma
from endgame_core import io_and_identity as s
from endgame_core import observatory_v2_stats as obs


def evaluate(phases, n):
    return [phases[2] / 200, phases[4] / 200, phases[7] / 200], (sum(phases) - 800) / 1400, {"position": n}


def run():
    out = {}
    for mode in ("grid2d", "cvt3d"):
        a = me.MapElitesArchive(mode=mode, grid_bins=6, cvt_k=7)
        me.run_map_elites(evaluate, a, n_init=13, n_generations=4, batch_size=9, seed=772)
        out[mode] = a.to_dict()
        out[mode]["extract"] = me.extract_quadrant_archetypes(a)
    out["cvar"] = me.compute_cvar_fitness([0.1, 0.5, -1, 0.4, -0.2], [0, 1, -0.3, 0, -0.1])
    out["loss"] = ma.evaluate_asymmetric_metagame(
        {"fra_vs_gbr": 0.28}, {"fra": {"survival": 0.72}, "aus": {"city_retention": 0.39},
                                "hai": {"win_share": 0.41}}, [0.01, 0.6, 0.39])
    cma = ma.SimpleCMAES([0.17, 0.1, 0.8], 0.11, [(-1, 1)] * 3, popsize=6, seed=50)
    out["opt"] = cma.optimize(lambda x: sum((u - 0.2) ** 2 for u in x), generations=7)
    rng = random.Random(188)
    mats = [[[rng.uniform(-1, 1) for j in range(3)] for i in range(3)] for k in range(5)]
    out["alpha"] = ma.alpha_sweep(mats[0], alphas=(0.1, 1.0, 5.0))
    out["asym"] = ma.alpha_rank_multipop(mats[:2], alpha=0.3)
    out["sinks"] = ma.tarjan_sink_sccs(mats[0])
    out["nontransitive"] = ma.hodge_non_transitivity_index(mats[0])
    out["bootstrap"] = ma.bootstrap_alpha_rank(mats, 0.3, n_boot=37, seed=5)
    x = [1.2, 3.4, 2.1, 1.1, 1.2, 5.6]
    y = [1, 0.3, 2.4, 3.1, 1.2, 0.2]
    out["stats"] = [
        s.spearman_rho(x, y), s.pearson_r(x, y), s.ols_slope(x, y), s.exact_sign_test_p(8, 3),
        s.wilcoxon_signed_rank_p([1, -1, 2, 0, 1]), s.wilcoxon_signed_rank_p(x * 8 + [-1]),
        s.normalized_levenshtein_distance(x, y), s.jaccard_distance(set(x), set(y)),
        s.shannon_entropy_bits({1: 2, 2: 3}), s.normalized_shannon_entropy({1: 2, 2: 3}, 4),
        s.jensen_shannon_divergence({1: 2, 2: 3}, {1: 1, 4: 8}),
        obs.wasserstein(x, y), obs.summary(x), obs.bootstrap(x, lambda ys: sum(ys) / len(ys), 77),
    ]
    row = {"method": "per_run_delta", "slice": {"category": None}}
    obs.contrasts(row, "planning", [(i // 2, i % 2, {"value": a}, {"value": b})
                                    for i, (a, b) in enumerate(zip(x, y))], {"bootstrap_seed": 78})
    out["contrasts"] = row
    return out


if __name__ == "__main__":
    payload = json.dumps(run(), allow_nan=False, sort_keys=True, separators=(",", ":")).encode()
    print(len(payload), hashlib.sha256(payload).hexdigest())
    with Path(sys.argv[1]).open("xb") as f:
        f.write(payload)
