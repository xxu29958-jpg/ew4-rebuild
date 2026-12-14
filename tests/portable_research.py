"""Exercise the portable research library without a game evaluator or game data."""
from hashlib import sha256
import json
import math
from pathlib import Path
import sys
import tempfile
import warnings

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab import alpha_rank as rank
from strategy_lab import diversity as qd
from strategy_lab import optimization as opt
from strategy_lab import statistics as stats
from strategy_lab.artifacts import atomic_json


def require(ok):
    if not ok:
        raise AssertionError("research invariant failed")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise RuntimeError("invalid experiment accepted")


def study(root, mode):
    space = qd.Space(4, 1, 20, ((4, 10, 4, 2), (12, 2, 1, 1)))
    # Nine children per generation leave a pending Gaussian value at the checkpoint.
    settings = dict(n_init=7, batch_size=9, sigma_iso=2.0, sigma_line=0.3,
                    seed=19, experiment="allocation.v1")
    def archive():
        return qd.MapElitesArchive(mode=mode, grid_bins=4, cvt_k=8,
                                   cvt_centroids=qd.build_cvt_centroids_3d(8, 1, 60, 2)
                                   if mode == "cvt3d" else None)

    proposals = {}

    def evaluate(g, eid):
        proposals[eid] = tuple(g)
        # Competing ways to allocate finite hours to four service lines.
        value = sum(min(x, cap) for x, cap in zip(g, (3, 9, 8, 5))) - max(0, sum(g) - 27)
        return [g[0] / 20, g[1] / 20, g[2] / 20], value, {"eid": eid}

    golden = archive()
    qd.run_map_elites(evaluate, golden, space, n_generations=3, **settings)
    original = proposals.copy()
    proposals.clear()
    ckpt = root / (mode + ".json")
    other = archive()
    qd.run_map_elites(evaluate, other, space, n_generations=1, max_workers=3,
                      checkpoint_path=ckpt, **settings)
    loaded = json.loads(ckpt.read_text())
    require(loaded["resume"]["rng"][2] is not None)
    # JSON object order must not become a hidden dependency of parent sampling.
    ckpt.write_text(json.dumps(loaded, sort_keys=True))
    resumed = qd.MapElitesArchive.load(ckpt)
    require(resumed.total_evaluations == 16 and resumed.experiment == settings["experiment"])
    for invalid in ({"seed": 20}, {"experiment": "allocation.v2"}):
        reject(lambda: qd.run_map_elites(evaluate, resumed, space, **(settings | invalid)))
    reject(lambda: qd.run_map_elites(evaluate, resumed, qd.Space(3, 1, 20), **settings))
    reject(lambda: qd.run_map_elites(lambda g, i: ([0., 0., 0.], float("nan"), {}), resumed, space, **settings))
    require(resumed.to_dict() == other.to_dict())
    qd.run_map_elites(evaluate, resumed, space, n_generations=2, max_workers=2, **settings)
    require(len(proposals) == 34 and proposals == original)
    require(resumed.total_evaluations == 34 and resumed.to_dict() == golden.to_dict())
    require(list(resumed.cells) == list(golden.cells))
    loaded["total_evaluations"] += 1
    ckpt.write_text(json.dumps(loaded))
    reject(lambda: qd.MapElitesArchive.load(ckpt))
    old = root / "old.json"
    atomic_json(old, other.to_dict())
    digest = sha256(old.read_bytes()).digest()
    reject(lambda: atomic_json(old, {"oops": float("inf")}))
    require(sha256(old.read_bytes()).digest() == digest)
    with warnings.catch_warnings(record=True) as log:
        warnings.simplefilter("always")
        legacy = qd.MapElitesArchive.load(old)
        require(legacy.to_dict() == other.to_dict())
        qd.run_map_elites(evaluate, legacy, space, n_generations=1, **settings)
        require(len(log) == 1 and "Legacy archive" in str(log[0].message))
    return golden


def main():
    with tempfile.TemporaryDirectory() as d:
        a = study(Path(d), "grid2d")
        study(Path(d), "cvt3d")
    targets = (("left", (0.2, 0.5), ((0, 0.5), (0, 1))), ("right", (0.8, 0.5), ((0.5, 1), (0, 1))))
    result = qd.extract_quadrant_archetypes(a, targets)
    require(len(result["archetypes"]) == 2 and result["meets_separation_gate"])
    payoffs = [[0, -1, 1], [1, 0, -1], [-1, 1, 0]]
    pi = rank.alpha_rank_singlepop(payoffs, 2.0)["pi"]
    require(all(abs(p - 1 / 3) < 1e-10 for p in pi))
    band = opt.interval_loss([("delay", "store2", 7., (2., 5.))], {"delay": 3.})
    require(band["total_loss"] == 12.)
    reject(lambda: opt.interval_loss([("delay", "store2", math.nan, (2., 5.))], {"delay": 3.}))
    loss = opt.SimpleCMAES([0.2, 0.6], 0.1, [(0, 1)] * 2, seed=21)
    require(loss.optimize(lambda g: (g[0] - g[1]) ** 2, generations=10)[1] < 0.005)
    pairs = [(1, 0, 2., 1.), (1, 1, 3., 2.), (2, 0, 2., 7.)]
    paired = stats.paired_differences(pairs, 81)
    require(paired["groups"] == 2 and paired["paired_delta"]["mean"] == 1 and paired["ci95"] == [-1., 5.])
    require(stats.paired_differences(pairs[:2], 81)["ci95"] is None)
    reject(lambda: stats.paired_differences(pairs + pairs, 81))
    print("OK: independent four-variable search, two archives, exact resume, rank and paired statistics")


if __name__ == "__main__":
    main()
