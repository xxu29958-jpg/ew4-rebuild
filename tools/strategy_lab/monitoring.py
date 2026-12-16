"""Finite, paired policy audits at the independent initial-state level.

Only the adapter knows the eligible interventions, their authority, and
which initial states are independent. Freeze manifests, roles, strata,
exposure scale, rivals and family error allocations before evaluation.
Within a cluster observations may be arbitrarily dependent. The intervals
use independent fresh clusters, a predeclared count and common population
within each stratum. On a fixed archive the empirical sets remain useful,
but the sampling guarantee need not apply.
"""
from __future__ import annotations

from dataclasses import dataclass
from decimal import Decimal, ROUND_CEILING, localcontext
from fractions import Fraction as Q
from typing import Iterable, Mapping


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _value(x):
    _require(type(x) in (int, Q), "expected an exact rational")
    return Q(x)


def _mass(x):
    _require(0 <= _value(x) <= 1, "invalid mass")
    return Q(x)


def _keys(keys, *, empty=True):
    items = tuple(keys)
    _require((empty or items) and None not in items and len(set(items)) == len(items),
             "missing or duplicate identity")
    return items


def fresh(*phases):
    """One independent key can belong to at most one of these phases."""
    _require(len(phases) > 0, "no phases")
    _keys((k for group in phases for k in _keys(group, empty=False)), empty=False)


def share(alpha, epoch: int, family: int) -> Q:
    """A summable budget for a frozen round on previously unused data."""
    _require(0 < _mass(alpha) < 1 and type(epoch) is type(family) is int and min(epoch, family) > 0,
             "invalid confidence budget")
    return Q(alpha) / (epoch * (epoch + 1) * family)


def radius(n: int, delta) -> Q:
    """Unit-width, two-sided Hoeffding radius rounded outwards."""
    _require(type(n) is int and n >= 0 and 0 < _mass(delta) < 1, "invalid confidence budget")
    if n == 0:
        return Q(1)
    with localcontext() as c:
        c.prec = 48
        c.rounding = ROUND_CEILING
        ratio = Decimal(2 * delta.denominator) / delta.numerator
        # ln and sqrt are rounded to nearest even, regardless of context.
        return min(Q(1), Q((ratio.ln().next_plus() / (2*n)).sqrt().next_plus()))


@dataclass(frozen=True)
class Interval:
    low: Q
    high: Q

    def __post_init__(self):
        _require(_value(self.low) <= _value(self.high), "empty support")

    def absolute(self):
        return Interval(max(0, self.low, -self.high), max(abs(self.low), abs(self.high)))

    def extend(self, margin, support):
        _require(_value(margin) >= 0 and support.low <= self.low <= self.high <= support.high,
                 "invalid outer band")
        return Interval(max(self.low-margin, support.low), min(self.high+margin, support.high))


@dataclass(frozen=True)
class Bounds:
    empirical: Interval
    population: Interval


@dataclass(frozen=True)
class Comparison:
    groups: int
    paired: Q
    current_only: Q
    reference_only: Q
    neither: Q
    change: Bounds


def compare(groups, roles: Mapping, rows: Iterable, support: Interval, delta) -> Comparison:
    """Rows = (initial key, fixed role, current or None, reference or None).

    The two outcomes must come from independently reset instances of the
    same start. Missing cells inherit both supports. Coverage is per group
    averaged with the original role weights. Positive means an increase.
    """
    groups = _keys(groups)
    weights = {k: _mass(roles[k]) for k in _keys(roles, empty=False)}
    _require(min(weights.values()) > 0 and sum(weights.values()) == 1, "role weights")
    n = len(groups)
    allowed = set(groups)
    seen = set()
    both = current = reference = Q(0)
    width = support.high - support.low
    full = Interval(-width, width)
    lo, hi = -Q(n)*width, Q(n)*width
    for key, role, a, b in rows:
        _require(key in allowed and role in weights and (key, role) not in seen, "unmatched or repeated observation")
        seen.add((key, role))
        for y in (a, b):
            _require(y is None or support.low <= _value(y) <= support.high, "outside support")
        w = weights[role]
        if a is not None:
            lo += w*(a - support.low)
            hi -= w*(support.high - a)
            current += w
        if b is not None:
            lo += w*(support.high - b)
            hi -= w*(b - support.low)
            reference += w
        if a is not None and b is not None:
            both += w
    eps = 2 * width * radius(n, delta)
    sample = Interval(lo/n, hi/n) if n else full
    divisor = n or 1
    return Comparison(n, both/divisor, (current-both)/divisor, (reference-both)/divisor,
                      1-(current+reference-both)/divisor, Bounds(sample, sample.extend(eps, full)))


@dataclass(frozen=True)
class Bin:
    groups: int
    at_risk: int
    exposure: Q
    labeled: Q
    prediction: Q | None
    outcome: Bounds
    signed_error: Bounds
    brier: Bounds


def reliability(groups, rows: Iterable, edges, delta) -> tuple[Bin, ...]:
    """Rows = (initial key, forecast ID, weight, issued probability, binary outcome or None).

    Use a common, prespecified scale so the total offered weight per
    cluster is at most one. Non-issuance contributes no mass. A missing
    receipt for an issued prediction contributes the full binary range.
    The target is E[weighted total] / E[exposure], not a mean of group
    ratios. Bounds are simultaneous over bins and all three statistics.
    Intervals are [left, right), except the last includes 1.
    """
    groups = _keys(groups)
    edges = tuple(_mass(e) for e in edges)
    _require(len(edges) >= 2 and edges[0] == 0 and edges[-1] == 1 and
             all(a < b for a, b in zip(edges, edges[1:])), "invalid bins")
    total = {k: Q() for k in groups}
    seen = set()
    bins = [[] for _ in edges[1:]]
    for key, event, w, p, y in rows:
        _require(key in total and event is not None and (key, event) not in seen, "unknown or repeated forecast")
        seen.add((key, event))
        _require(_mass(w) > 0 and (y is None or type(y) is int and y in (0, 1)), "invalid event")
        total[key] += w
        _require(total[key] <= 1, "overweight cluster")
        p = _mass(p)
        i = next(i for i, edge in enumerate(edges[1:]) if p < edge or edge == 1)
        bins[i].append((key, Q(w), p, y))
    n = len(groups)
    eps = n * radius(n, _mass(delta)/(3*len(bins)))
    _require(0 < delta < 1, "invalid confidence budget")
    result = []
    for left, right, part in zip(edges[:-1], edges[1:], bins, strict=True):
        mass = sum((w for _, w, _, _ in part), Q())
        known = sum((w for _, w, _, y in part if y is not None), Q())
        predicted = sum((w*p for _, w, p, _ in part), Q())
        success = sum((w for _, w, _, y in part if y == 1), Q())
        low = high = Q()
        for _, w, p, y in part:
            scores = [(p-v)**2 for v in ((0, 1) if y is None else (y,))]
            low += w * min(scores)
            high += w * max(scores)

        def band(a, b, floor=0, ceiling=1):
            full = Interval(floor, ceiling)
            if not mass:
                return Bounds(full, full)
            sample = Interval(a/mass, b/mass)
            # At the true conditional mean t, S_i-t W_i has mean
            # zero and width at most ceiling-floor. Invert for t.
            return Bounds(sample, sample.extend((ceiling-floor)*eps/mass, full))

        upper = success + mass - known
        result.append(Bin(n, len({k for k, *_ in part}), mass, known, predicted/mass if mass else None,
                          band(success, upper), band(success-predicted, upper-predicted, -right, 1-left),
                          band(low, high)))
    return tuple(result)


@dataclass(frozen=True)
class Mixture:
    change: Interval
    pessimistic: tuple[Q, ...]
    optimistic: tuple[Q, ...]


def envelope(effects, masses, variation, support: Interval) -> Mixture:
    """Outer range under exogenous stratum masses and conditional TV bounds.

    All arrays are parallel in the caller's frozen order. None for a
    within-stratum bound means no transfer assumption for that stratum.
    A common TV bound applies to the *joint paired effect* distribution.
    Do not substitute a bound on just one arm or a post-action stratum.
    """
    parts = tuple(zip(effects, masses, variation, strict=True))
    _require(parts and sum(m.low for _, m, _ in parts) <= 1 <= sum(m.high for _, m, _ in parts), "mass infeasible")
    shifted = []
    for effect, weight, tv in parts:
        _mass(weight.low)
        _mass(weight.high)
        margin = (support.high-support.low) * (1 if tv is None else _mass(tv))
        shifted.append(effect.extend(margin, support))

    def fill(values, reverse):
        w = [Q(m.low) for _, m, _ in parts]
        left = 1-sum(w)
        for i in sorted(range(len(parts)), key=values.__getitem__, reverse=reverse):
            extra = min(left, parts[i][1].high-w[i])
            w[i] += extra
            left -= extra
        return sum(x*y for x, y in zip(values, w)), tuple(w)

    low, a = fill([t.low for t in shifted], False)
    high, b = fill([t.high for t in shifted], True)
    return Mixture(Interval(low, high), a, b)


@dataclass(frozen=True)
class Surveillance:
    count: int
    first: int | None
    peak: Q
    end: Q


def regressions(groups, losses: Iterable, stake, alpha) -> Surveillance:
    """Anytime alarm for a stream of fresh, bounded, paired losses.

    One entry per independent evaluation unit, in prespecified order.
    Under the null each next loss has conditional mean <= 0 given the
    entire past. Restart components get mass 1/(t(t+1)) before taking
    their first bet. The unstarted remainder stays in cash. This does
    not justify reuse of a holdout or prove equivalence without an alarm.
    """
    keys = _keys(groups)
    _require(0 < _mass(stake) <= 1 and 0 < _mass(alpha) < 1, "invalid bet")
    running, high, first, value = Q(0), Q(1), None, Q(1)
    for i, (key, (observed, loss)) in enumerate(zip(keys, losses, strict=True), 1):
        _require(key == observed and -1 <= _value(loss) <= 1, "out of order or unbounded")
        running = (running + Q(1, i*(i+1))) * (1+stake*loss)
        value = running + Q(1, i+1)
        high = max(high, value)
        if first is None and value*alpha >= 1:
            first = i
    return Surveillance(len(keys), first, high, value)
