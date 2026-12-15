"""Sequence distances, rank tests and paired group bootstrap on independent runs."""
from __future__ import annotations

from collections import Counter, defaultdict
from functools import lru_cache
import math
import random
from statistics import fmean, stdev
from typing import Any, Dict, List, Sequence, Tuple


def shannon_entropy_bits(counts: Dict[Any, int]) -> float:
    total = sum(v for v in counts.values() if v > 0)
    if total <= 0:
        return 0.0
    h = 0.0
    for v in counts.values():
        if v > 0:
            p = v / total
            h -= p * math.log2(p)
    return max(0.0, h)


def normalized_shannon_entropy(counts: Dict[Any, int], num_classes: int) -> float:
    if num_classes <= 1:
        return 0.0
    total = sum(v for v in counts.values() if v > 0)
    if total <= 0:
        return 0.0
    h = shannon_entropy_bits(counts)
    return max(0.0, min(1.0, h / math.log2(num_classes)))


def jaccard_distance(set_a: set[Any], set_b: set[Any]) -> float:
    if not set_a and not set_b:
        return 0.0
    union = len(set_a | set_b)
    if union == 0:
        return 0.0
    return 1.0 - (len(set_a & set_b) / union)


def jensen_shannon_divergence(counts_p: Dict[Any, float], counts_q: Dict[Any, float]) -> float:
    """Base-2 Jensen-Shannon Divergence in [0, 1]."""
    tot_p = sum(v for v in counts_p.values() if v > 0)
    tot_q = sum(v for v in counts_q.values() if v > 0)
    if tot_p <= 0 and tot_q <= 0:
        return 0.0
    if tot_p <= 0 or tot_q <= 0:
        return 1.0
    keys = sorted(set(counts_p.keys()) | set(counts_q.keys()), key=repr)
    jsd = 0.0
    for k in keys:
        p = max(0.0, float(counts_p.get(k, 0.0))) / tot_p
        q = max(0.0, float(counts_q.get(k, 0.0))) / tot_q
        m = 0.5 * (p + q)
        if p > 0.0:
            jsd += 0.5 * p * math.log2(p / m)
        if q > 0.0:
            jsd += 0.5 * q * math.log2(q / m)
    return max(0.0, min(1.0, jsd))


def normalized_levenshtein_distance(seq_a: Sequence[Any], seq_b: Sequence[Any]) -> float:
    """Normalized Levenshtein edit distance in [0, 1] using O(min(m, n)) space."""
    m, n = len(seq_a), len(seq_b)
    if m == 0 and n == 0:
        return 0.0
    if m == 0 or n == 0:
        return 1.0
    if n > m:
        seq_a, seq_b = seq_b, seq_a
        m, n = n, m
    prev = list(range(n + 1))
    for i in range(1, m + 1):
        cur = [i] + [0] * n
        ai = seq_a[i - 1]
        for j in range(1, n + 1):
            cost = 0 if ai == seq_b[j - 1] else 1
            cur[j] = min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost)
        prev = cur
    return prev[n] / max(m, n)


def pearson_r(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    mx = sum(xs[:n]) / n
    my = sum(ys[:n]) / n
    vx = sum((xs[i] - mx) ** 2 for i in range(n))
    vy = sum((ys[i] - my) ** 2 for i in range(n))
    if vx <= 1e-12 or vy <= 1e-12:
        return 0.0
    cov = sum((xs[i] - mx) * (ys[i] - my) for i in range(n))
    return max(-1.0, min(1.0, cov / math.sqrt(vx * vy)))


def _average_ranks(values: Sequence[float]) -> List[float]:
    n = len(values)
    indexed = sorted(enumerate(values), key=lambda kv: kv[1])
    ranks = [0.0] * n
    i = 0
    while i < n:
        j = i
        while j + 1 < n and indexed[j + 1][1] == indexed[i][1]:
            j += 1
        avg_rank = 0.5 * (i + j) + 1.0
        for k in range(i, j + 1):
            ranks[indexed[k][0]] = avg_rank
        i = j + 1
    return ranks


def spearman_rho(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    return pearson_r(_average_ranks(xs[:n]), _average_ranks(ys[:n]))


def ols_slope(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    mx = sum(xs[:n]) / n
    my = sum(ys[:n]) / n
    vx = sum((xs[i] - mx) ** 2 for i in range(n))
    if vx <= 1e-12:
        return 0.0
    return sum((xs[i] - mx) * (ys[i] - my) for i in range(n)) / vx


def exact_sign_test_p(wins: int, losses: int) -> Tuple[float, float]:
    """Return (two_sided_p, one_sided_greater_p) for exact binomial sign test."""
    n = wins + losses
    if n <= 0:
        return 1.0, 1.0
    # Keep both integers until division, even when 2**(-n) underflows.
    scale = 1 << n
    one_sided = sum(math.comb(n, k) for k in range(wins, n + 1)) / scale
    tail = min(wins, losses)
    two_sided = min(1.0, (2 * sum(math.comb(n, k) for k in range(tail + 1))) / scale)
    return max(0.0, min(1.0, two_sided)), max(0.0, min(1.0, one_sided))


def wilcoxon_signed_rank_p(diffs: Sequence[float]) -> Tuple[float, float]:
    """Return (two_sided_p, one_sided_greater_p) for Wilcoxon signed-rank test.

    Uses exact dynamic programming over doubled integer ranks for n <= 45
    (handles ties exactly!) and continuity-corrected normal approximation for n > 45.
    """
    nz = [float(d) for d in diffs if abs(float(d)) > 1e-12]
    n = len(nz)
    if n == 0:
        return 1.0, 1.0
    abs_vals = [abs(d) for d in nz]
    ranks = _average_ranks(abs_vals)
    w_plus = sum(r for d, r in zip(nz, ranks) if d > 0.0)
    total_r = sum(ranks)

    if n <= 45:
        # Double ranks so half-ranks from ties become exact integers
        int_ranks = [int(round(2.0 * r)) for r in ranks]
        w_obs = int(round(2.0 * w_plus))
        max_sum = sum(int_ranks)
        dp = [0] * (max_sum + 1)
        dp[0] = 1
        cur_max = 0
        for r in int_ranks:
            for s in range(cur_max, -1, -1):
                dp[s + r] += dp[s]
            cur_max += r
        total_outcomes = 1 << n
        p_greater = sum(dp[s] for s in range(w_obs, max_sum + 1)) / total_outcomes
        p_less = sum(dp[s] for s in range(0, w_obs + 1)) / total_outcomes
        p_two = min(1.0, 2.0 * min(p_greater, p_less))
        return max(0.0, min(1.0, p_two)), max(0.0, min(1.0, p_greater))

    # Continuity-corrected normal approximation with tie adjustment
    tie_counts = Counter(abs_vals)
    tie_adj = sum(t * (t * t - 1) for t in tie_counts.values() if t > 1)
    mean_w = 0.5 * total_r
    var_w = (n * (n + 1) * (2 * n + 1) - 0.5 * tie_adj) / 24.0
    if var_w <= 1e-12:
        return 1.0, 1.0
    sd_w = math.sqrt(var_w)
    z_greater = (w_plus - mean_w - 0.5) / sd_w
    p_greater = 0.5 * math.erfc(z_greater / math.sqrt(2.0))
    z_two = (abs(w_plus - mean_w) - 0.5) / sd_w
    p_two = math.erfc(max(0.0, z_two) / math.sqrt(2.0))
    return max(0.0, min(1.0, p_two)), max(0.0, min(1.0, p_greater))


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


def cluster_mean(records):
    """Return a mean estimator resampling whole groups and preserving their multiplicity."""
    by_group = defaultdict(list)
    for group, value in records:
        by_group[group].append(value)
    totals = {s: (sum(v), len(v)) for s, v in by_group.items()}

    def estimate(chosen):
        return sum(totals[s][0] for s in chosen) / sum(totals[s][1] for s in chosen)

    return estimate


def paired_differences(records, bootstrap_seed):
    """Consume (group, within-group key, control, treatment) input pairs, one per matched case."""
    seen = set()
    deltas = []
    grouped = []
    for group, key, before, after in records:
        if (group, key) in seen or group is None or not all(map(math.isfinite, (before, after))):
            raise ValueError("ambiguous group or invalid paired measurement")
        seen.add((group, key))
        deltas.append(after - before)
        grouped.append((group, after - before))
    groups = sorted({group for group, _ in seen})
    estimate = cluster_mean(grouped)
    return {"groups": len(groups), "paired_delta": summary(deltas),
            "ci95": bootstrap(groups, estimate, bootstrap_seed)}


def paired_group_mse(records, bootstrap_seed):
    """Compare two predictors with equal weight per independent group.

    Supply complete (group, key, observation, reference, alternative) cases
    on a common support. Filter ineligible targets explicitly in the adapter.
    Report the change in squared error, so a negative change is favorable.
    The bootstrap resamples group means, keeping all repeated measurements
    in the same group and retaining multiplicity when a group is drawn twice.
    """
    groups = defaultdict(list)
    seen = set()
    for group, key, y, a, b in records:
        if group is None or key is None or (group, key) in seen:
            raise ValueError("missing or duplicate observation key")
        if not all(map(math.isfinite, (y, a, b))):
            raise ValueError("invalid paired value")
        seen.add((group, key))
        groups[group].append(((y - a) ** 2, (y - b) ** 2))
    if not groups:
        return dict(groups=0, rows=0, skipped=True)
    pairs = [(g, 0, fmean(x for x, _ in rows), fmean(y for _, y in rows))
             for g, rows in groups.items()]
    result = paired_differences(pairs, bootstrap_seed)
    improved = sum(a > b for _, _, a, b in pairs)
    degraded = sum(a < b for _, _, a, b in pairs)
    result.update(rows=len(seen), reference=fmean(a for _, _, a, _ in pairs),
                  alternative=fmean(b for _, _, _, b in pairs),
                  improved=improved, degraded=degraded, equal=len(pairs) - improved - degraded,
                  sign_p_two_sided=exact_sign_test_p(improved, degraded)[0] if len(pairs) > 1 else None)
    return result
