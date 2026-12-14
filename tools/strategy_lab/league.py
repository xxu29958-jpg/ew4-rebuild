"""Complete, identity-checked payoff matrices with optional role reversal."""
from __future__ import annotations

import math

from . import alpha_rank as rank


def grid(samples, strategies, results):
    """rows are (independent sample, first strategy, second strategy, first payoff).
    No imputation. A recorded zero is different from a missing matchup.
    """
    samples, strategies = tuple(samples), tuple(strategies)
    if not samples or len(samples) != len(set(samples)) or None in samples:
        raise ValueError("missing or ambiguous samples")
    if not strategies or len(strategies) != len(set(strategies)) or None in strategies:
        raise ValueError("missing or ambiguous policies")
    allowed = {(s, a, b) for s in samples for a in strategies for b in strategies}
    entries = {}
    for s, a, b, value in results:
        key = s, a, b
        if key not in allowed or key in entries:
            raise ValueError("unknown or repeated match")
        if isinstance(value, bool) or not math.isfinite(value):
            raise ValueError("invalid payoff")
        entries[key] = value
    if entries.keys() != allowed:
        raise ValueError("incomplete payoff matrix")
    return [[[entries[s, a, b] for b in strategies] for a in strategies] for s in samples]


def paired_roles(matrix):
    """Combine both positions for matched zero-sum margins. Diagonal is exactly zero."""
    n = len(matrix)
    if not n or any(len(row) != n for row in matrix):
        raise ValueError("expected a square matrix")
    if not all(math.isfinite(x) for row in matrix for x in row):
        raise ValueError("non-finite margin")
    return [[.5 * (matrix[i][j] - matrix[j][i]) for j in range(n)] for i in range(n)]


def report(matrices, *, alpha, population, resamples, seed):
    """Each resampled unit is the entire matrix, preserving within-sample dependence."""
    if not matrices or not matrices[0] or population < 2 or resamples < 1 or not math.isfinite(alpha):
        raise ValueError("invalid ranking inputs")
    n = len(matrices[0])
    if any(len(m) != n or any(len(r) != n or not all(math.isfinite(x) for x in r) for r in m)
           for m in matrices):
        raise ValueError("inconsistent payoff matrices")
    mean = rank._avg_nested(matrices)
    return {
        "mean_payoff": mean,
        "per_seed_payoffs": matrices,
        "alpha_rank": rank.alpha_rank_singlepop(mean, alpha, m=population),
        "sink_sccs": rank.tarjan_sink_sccs(mean, multipop=False, m=population),
        "hodge": rank.hodge_non_transitivity_index(mean),
        "bootstrap": rank.bootstrap_alpha_rank(matrices, alpha=alpha, m=population, n_boot=resamples, seed=seed),
    }
