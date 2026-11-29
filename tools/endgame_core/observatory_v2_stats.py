"""Paired runs, marginal distributions and seed-cluster (not event-level) resampling."""

from collections import Counter, defaultdict
from functools import lru_cache
from itertools import combinations
import math
import random
from statistics import fmean, stdev

from .io_and_identity import (
    jaccard_distance,
    jensen_shannon_divergence,
    normalized_levenshtein_distance,
    shannon_entropy_bits,
)


def quantile(sorted_values, p):
    pos = (len(sorted_values) - 1) * p
    i = int(pos)
    return sorted_values[i] + (sorted_values[math.ceil(pos)] - sorted_values[i]) * (pos - i)


def summary(values):
    if not values:
        return None
    xs = sorted(values)
    return dict(
        n=len(xs),
        mean=fmean(xs),
        p10=quantile(xs, 0.1),
        p50=quantile(xs, 0.5),
        p90=quantile(xs, 0.9),
        min=xs[0],
        max=xs[-1],
        stdev=stdev(xs) if len(xs) > 1 else None,
    )


def wasserstein(a, b):
    if not a or not b:
        return None
    ac, bc = Counter(a), Counter(b)
    last = min(min(a), min(b))
    n = m = 0
    w = 0.0
    for x in sorted(ac.keys() | bc.keys()):
        w += (x - last) * abs(n / len(a) - m / len(b))
        n += ac[x]
        m += bc[x]
        last = x
    return w


@lru_cache(maxsize=80)
def draws(count, seed):
    rng = random.Random(seed)
    return [tuple(rng.randrange(count) for _ in range(count)) for _ in range(2000)]


def bootstrap(seeds, fn, seed):
    if len(seeds) < 2:
        return None
    values = sorted(
        v for trial in draws(len(seeds), seed) if (v := fn([seeds[i] for i in trial])) is not None
    )
    return [quantile(values, 0.025), quantile(values, 0.975)] if len(values) == 2000 else None


def distance(a, b, which):
    if which == "jaccard":
        return jaccard_distance(set(a["tiles"]), set(b["tiles"]))
    aa, bb = [tuple(x) for x in a["milestones"]], [tuple(x) for x in b["milestones"]]
    if which == "tile_owner_jaccard":
        return jaccard_distance(set(map(tuple, a["owner_tiles"])), set(map(tuple, b["owner_tiles"])))
    return normalized_levenshtein_distance(aa, bb)


def contrasts(row, metric, records, plan):
    """records are complete (seed, focal seat, baseline cell, candidate cell)."""
    if not records:
        return
    clusters = sorted({r[0] for r in records})
    variant = row["slice"]["category"] or ""
    method = row["method"]
    groups = defaultdict(list)
    for seed_id, seat, b, c in records:
        groups[seed_id].append((seat, b, c))
    if metric in ("final_cities_w1", "tactical_class_jsd"):
        target = "w1" if metric == "final_cities_w1" else "jsd_bits"
        if target == "w1":
            calc = lambda ss: wasserstein(*([x[i]["value"] for s in ss for x in groups[s]] for i in (1, 2)))
        else:
            counts = {
                s: [sum((Counter(x[i]["support"]["classes"]) for x in groups[s]), Counter()) for i in (1, 2)]
                for s in clusters
            }

            def calc(ss):
                hist = [sum((counts[s][i] for s in ss), Counter()) for i in (0, 1)]
                return jensen_shannon_divergence(*hist) if all(h.total() for h in hist) else None

        row[target] = calc(clusters)
        if row[target] is None:
            return
    elif metric in ("alpha_rank", "hodge_nti"):
        from alpha_rank_dynamics import alpha_rank_multipop, hodge_non_transitivity_index

        @lru_cache(maxsize=4096)
        def estimate(idx, ss):
            mats = [x[idx]["support"]["matrix"] for s in ss for x in groups[s]]
            n = len(mats[0][0])
            t = [[[fmean(m[k][i][j] for m in mats) for j in range(n)] for i in range(n)] for k in (0, 1)]
            if metric == "alpha_rank":
                return alpha_rank_multipop(t, plan.get("alpha", 10), plan.get("population_size", 50))["n_eff"]
            m = [[t[0][i][j] - t[1][i][j] for j in range(n)] for i in range(n)]
            return (
                hodge_non_transitivity_index(m)["nti"]
                if any(m[i][j] != m[j][i] for i in range(n) for j in range(i))
                else None
            )

        for i, k in enumerate(("baseline", "candidate"), 1):
            v = estimate(i, tuple(clusters))
            if v is None:
                return
            row[k] = dict(estimate=v, seed_clusters=len(clusters))
        row["cohort_delta"] = row["candidate"]["estimate"] - row["baseline"]["estimate"]

        def calc(ss):
            vals = [estimate(i, tuple(sorted(ss))) for i in (1, 2)]
            return vals[1] - vals[0] if None not in vals else None

        target = "cohort_delta"
    elif method == "cohort_contrast" and metric == "doctrine_entropy":

        def hist(which, chosen):
            return Counter(
                x[which]["value"] for s in chosen for x in groups[s] if x[which]["value"] is not None
            )

        for idx, k in enumerate(("baseline", "candidate"), 1):
            counts = hist(idx, clusters)
            if counts:
                alive = sum(any(x[idx]["value"] is not None for x in groups[s]) for s in clusters)
                row[k] = dict(estimate=shannon_entropy_bits(counts), seed_clusters=alive)
        if row["baseline"] is None or row["candidate"] is None:
            return
        row["jsd_bits"] = jensen_shannon_divergence(hist(1, clusters), hist(2, clusters))
        row["cohort_delta"] = row["candidate"]["estimate"] - row["baseline"]["estimate"]

        def calc(ss):
            a, b = hist(1, ss), hist(2, ss)
            return shannon_entropy_bits(b) - shannon_entropy_bits(a) if a and b else None

        target = "cohort_delta"
    elif method == "cohort_contrast" and metric == "city_path":
        matrix = {}
        which = variant.split("within_", 1)[1]
        for i in records:
            for j in records:
                if i[1] == j[1] and i[0] <= j[0]:
                    matrix[i[1], i[0], j[0]] = tuple(
                        distance(i[a]["support"], j[a]["support"], which) for a in (2, 3)
                    )
        seats = {r[1] for r in records}

        def estimate(idx, selected):
            ds = [
                matrix[s, min(a, b), max(a, b)][idx]
                for s in seats
                for a, b in combinations(selected, 2)
                if (s, min(a, b), max(a, b)) in matrix
            ]
            return fmean(ds) if ds else None

        vals = [estimate(i, clusters) for i in (0, 1)]
        if None in vals:
            return
        for k, v in zip(("baseline", "candidate"), vals):
            row[k] = dict(estimate=v, seed_clusters=len(clusters))
        row["cohort_delta"] = vals[1] - vals[0]
        target, calc = "cohort_delta", lambda ss: estimate(1, ss) - estimate(0, ss)
    else:
        bvals, cvals = ([r[i]["value"] for r in records] for i in (2, 3))
        vals = (
            [distance(b["support"], c["support"], variant) for _, _, b, c in records]
            if method == "paired_distance"
            else [c - b for b, c in zip(bvals, cvals)]
        )
        key, target = (
            ("paired_distance", "mean_distance")
            if method == "paired_distance"
            else ("paired_delta", "mean_delta")
        )
        row[key] = summary(vals)
        if method == "per_run_delta":
            row["w1"] = wasserstein(bvals, cvals)
        if metric == "tactical_entropy":
            hist = [sum((Counter(r[i]["support"]["classes"]) for r in records), Counter()) for i in (2, 3)]
            if all(v.total() for v in hist):
                row["jsd_bits"] = jensen_shannon_divergence(*hist)
        by_seed = defaultdict(list)
        for record, v in zip(records, vals):
            by_seed[record[0]].append(v)
        totals = {s: (sum(v), len(v)) for s, v in by_seed.items()}

        def calc(ss):
            return sum(totals[s][0] for s in ss) / sum(totals[s][1] for s in ss)

    row["ci95"] = bootstrap(clusters, calc, plan["bootstrap_seed"])
    row["ci_target"] = target if row["ci95"] is not None else None
