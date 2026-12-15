"""Group-held-out comparison of independent, pooled and partially pooled ridge fits.

The adapter supplies a pre-outcome membership flag and one fraction per
measurement. In particular a fraction and its complement are one observation.
This module is offline only. It supplies point predictions, not intervals.
"""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass
import math
from statistics import fmean

from . import bayesian as b

MODES = ("independent", "pooled", "partial")


@dataclass(frozen=True)
class Observation:
    group: object
    key: object
    features: tuple[float, ...]
    member: bool
    outcome: float | None

    def __post_init__(self):
        if self.group is None or self.key is None:
            raise ValueError("missing independent group or observation key")
        if self.outcome is not None and not 0 <= self.outcome <= 1:
            raise ValueError("invalid fraction")
        if type(self.member) is not bool or not self.features or not all(map(math.isfinite, self.features)):
            raise ValueError("expected finite features and a Boolean member flag")


@dataclass(frozen=True)
class Fit:
    mode: str
    penalty: float
    mean: tuple[float, ...]
    scale: tuple[float, ...]
    weights: tuple[tuple[float, ...], tuple[float, ...]]
    validation: tuple[tuple[float, float], ...]  # grid value, member MSE averaged across groups
    excluded_groups: frozenset

    def predict(self, features, member):
        if type(member) is not bool or len(features) != len(self.mean) or not all(map(math.isfinite, features)):
            raise ValueError("invalid prediction input")
        z = [1.] + [(x - m) / s for x, m, s in zip(features, self.mean, self.scale)]
        return _predict(self.weights[member], z)

    def holdout(self, cases):
        rows = _check(cases, len(self.mean))
        if any(r.group in self.excluded_groups for r in rows):
            raise ValueError("training or tuning group in holdout")
        return [self.predict(r.features, r.member) for r in rows]


def _check(cases, width):
    rows = tuple(cases)
    seen = set()
    for r in rows:
        if len(r.features) != width or (r.group, r.key) in seen:
            raise ValueError("wrong width or duplicated measurement")
        seen.add((r.group, r.key))
    return rows


def _predict(weights, z):
    mu = b.dot(weights, z)
    if not math.isfinite(mu):
        raise ValueError("non-finite prediction")
    return max(0., min(1., mu))


def _moments(cases, design, width):
    # Keep disjoint sufficient statistics and combine them only after accumulation.
    gram = [[[0.] * width for _ in range(width)] for _ in range(2)]
    rhs = [[0.] * width for _ in range(2)]
    for row, z in zip(cases, design, strict=True):
        h, t = gram[row.member], rhs[row.member]
        for i, zi in enumerate(z):
            t[i] += zi * row.outcome
            dest = h[i]
            for j in range(i + 1):
                dest[j] += zi * z[j]
    for matrix in gram:
        for i, vec in enumerate(matrix):
            for j in range(i):
                matrix[j][i] = vec[j]
    joint = [[a + b0 for a, b0 in zip(u, v)] for u, v in zip(*gram)]
    total = [a + b0 for a, b0 in zip(*rhs)]
    return (*gram, joint), (*rhs, total)


def _solve(h, rhs, penalty):
    matrix = [row[:] for row in h]
    for i, row in enumerate(matrix):
        row[i] += penalty if i else 1e-6
    beta = b.solve_cholesky(b.cholesky_decompose(matrix), rhs)
    if not all(map(math.isfinite, beta)):
        raise ValueError("invalid ridge fit")
    return tuple(beta)


def _models(gram, rhs, penalty):
    # All three designs see the same observations and try the same number of
    # regularization values. For partial pooling, gamma=lambda also penalizes
    # the subgroup intercept shift. The common intercept has a tiny ridge.
    h0, h1, h = gram
    t0, t1, t = rhs
    yield "independent", (_solve(h0, t0, penalty), _solve(h1, t1, penalty))
    common = _solve(h, t, penalty)
    yield "pooled", (common, common)
    system = [u + v for u, v in zip(h, h1)] + [v + v for v in h1]
    params = _solve(system, t + t1, penalty)
    base, delta = params[:len(t)], params[len(t):]
    yield "partial", (base, tuple(a + d for a, d in zip(base, delta)))


def fit(train, validation, grid=b.DEFAULT_LAMBDA_GRID):
    """Select one penalty per design, using validation members only, without test inputs."""
    training, grid = tuple(train), tuple(grid)
    if not training or not grid or len(set(grid)) != len(grid) or not all(
            math.isfinite(v) and v > 0 for v in grid):
        raise ValueError("empty training data or invalid grid")
    n = len(training[0].features)
    training, tuning = _check(training, n), _check(validation, n)
    used = {r.group for r in training}
    other = {r.group for r in tuning}
    if used & other:
        raise ValueError("shared training and validation group")
    observed = [r for r in training if r.outcome is not None]
    members = [r for r in tuning if r.member and r.outcome is not None]
    if {r.member for r in observed} != {False, True} or not members:
        raise ValueError("both training regimes and validation members require labels")
    records = [{"features": r.features} for r in observed]
    means, scales = b.fit_standardizer(records)
    design = b.build_design_matrix(records, means, scales, range(n))
    gram, rhs = _moments(observed, design, n + 1)
    member_rows = [{"features": r.features} for r in members]
    zval = b.build_design_matrix(member_rows, means, scales, range(n))
    curves, best = defaultdict(list), {}
    for penalty in grid:
        for mode, weights in _models(gram, rhs, penalty):
            errors = defaultdict(list)
            for row, z in zip(members, zval, strict=True):
                errors[row.group].append((_predict(weights[1], z) - row.outcome) ** 2)
            mse = fmean(fmean(v) for v in errors.values())
            curves[mode].append((penalty, mse))
            if mode not in best or mse < best[mode][0]:
                best[mode] = (mse, penalty, weights)
    return {mode: Fit(mode, penalty, tuple(means), tuple(scales), weights,
                      tuple(curves[mode]), frozenset(used | other))
            for mode, (_, penalty, weights) in best.items()}
