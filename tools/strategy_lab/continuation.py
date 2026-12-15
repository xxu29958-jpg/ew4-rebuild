"""Offline value of a feasible joint continuation at the original decision.

Use the caller's validated, paid, aligned worlds. Evaluate whole policies,
never independently maximize within each world. No transitions or domain
rules here. The exact rational blend audits, but cannot replace, an adapter's
floating point implementation. Supply its actual score for reconciliation.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from typing import Hashable, Iterable

from .batches import integer_risk


def _require(condition, why):
    if not condition:
        raise ValueError(why)


def _exact(x):
    return type(x) in (int, Q)


@dataclass(frozen=True)
class Segment:
    """One physical interval. A refinement with no elapsed time is (0,1)."""
    net: Q = Q()
    discount: Q = Q(1)

    def __post_init__(self):
        _require(_exact(self.net) and _exact(self.discount) and self.discount >= 0, "invalid segment")

    def value(self, end):
        _require(_exact(end), "missing continuation")
        return self.net + self.discount * end

    def then(self, later):
        return Segment(self.value(later.net), self.discount * later.discount)

    def innovation(self, start, end):
        _require(_exact(start), "missing initial estimate")
        return self.value(end) - start


@dataclass(frozen=True)
class Objective:
    weight: Q
    adjustment: int = 0  # Signed plan-level adjustment after any component caps.
    floor: int = -(1 << 31)
    ceiling: int = (1 << 31) - 1

    def __post_init__(self):
        _require(_exact(self.weight) and 0 <= self.weight <= 1 and self.floor <= self.ceiling
                 and all(type(i) is int for i in (self.adjustment, self.floor, self.ceiling)), "invalid objective")

    def apply(self, mean: int, tail: int):
        """Mix already truncated components and apply one post-score adjustment."""
        _require(type(mean) is int and type(tail) is int and tail <= mean, "invalid risk components")
        rounded = _round(mean + self.weight * (tail - mean))
        return rounded, min(self.ceiling, max(self.floor, rounded + self.adjustment))


class MissingReturn:
    """Offline inverse of a fixed objective with one variable observation.

    All returns have the same mass. Other plans and the tie order stay fixed.
    This cannot infer reachability, probability or new paid observations.
    """

    def __init__(self, known: Iterable[int]):
        values = tuple(known)
        _require(all(type(x) is int for x in values), "invalid known return")
        v = sorted(values)
        self._n = len(v) + 1
        q = self._n // 4
        self._sum = sum(v)
        self._full = 4 * sum(v[:q])
        self._left = v[q - 1] if q else None
        self._right = v[q] if v else None

    def components(self, y: int) -> tuple[int, int]:
        _require(type(y) is int, "invalid unknown return")
        a, b = self._left, self._right
        # Inserting below the full prefix displaces its largest item into
        # the fractional slot. The upper pivot limits that slot's value.
        full = self._full + (4 * min(0, y - a) if a is not None else 0)
        edge = y if b is None else min(b, y)
        if a is not None:
            edge = max(a, edge)
        tail = full + (self._n % 4) * edge
        return int(Q(self._sum + y, self._n)), int(Q(tail, self._n))

    def first(self, low: int, high: int, objective: Objective, target: int, *, win_ties: bool) -> int | None:
        """Smallest return ranking ahead in the inclusive box, or None.

        The exact rational objective is monotone. A floating implementation
        needs its own check, including the rounding of values near a half.
        """
        _require(all(type(v) is int for v in (low, high, target)) and low <= high
                 and type(win_ties) is bool and type(objective) is Objective, "invalid comparison")
        need = target if win_ties else target + 1
        if need <= objective.floor:
            return low
        if need > objective.ceiling:
            return None
        u = need - objective.adjustment
        p, d = objective.weight.numerator, objective.weight.denominator
        # For u <= 0 equality at u-1/2 rounds *below* u. Convert this to
        # one inclusive integer test: (d-p)*mean + p*tail >= threshold.
        threshold = ((2 * u - 1) * d + (u <= 0) + 1) // 2
        w = d - p
        n = self._n

        def ceil_div(x, denominator):
            return -(-x // denominator)

        def passed(y):
            mean, tail = self.components(y)
            return w * mean + p * tail >= threshold

        for left, right, slope, intercept in self._pieces(low, high):
            if not passed(right):
                continue
            if slope == 0:
                if not w:
                    return left
                tail = int(Q(intercept, n))
                mean = ceil_div(threshold - p * tail, w)
                # Signed division truncates towards zero, including at 0.
                required = n * mean - (n - 1 if mean <= 0 else 0)
                return max(left, required - self._sum)

            # Before component truncation the expression is affine. The
            # exact numerator can differ by at most d*(n-1) on either side.
            # Only this short interval can contain the first passing return.
            gap = n * threshold - (w * self._sum + p * intercept)
            error = d * (n - 1)
            step = w + p * slope
            left = max(left, ceil_div(gap - error, step))
            right = min(right, ceil_div(gap + error, step))
            while left < right:
                mid = (left + right) // 2
                if passed(mid):
                    right = mid
                else:
                    left = mid + 1
            return left
        return None

    def _pieces(self, low, high):
        """Intervals where the untruncated tail numerator is affine."""
        a, b = self._left, self._right
        r = self._n % 4
        if a is not None and low <= a:
            yield low, min(high, a), 4, self._full - (4 - r) * a
            low = a + 1
        if low <= high and r and (b is None or low <= b):
            end = high if b is None else min(high, b)
            yield low, end, r, self._full
            low = end + 1
        if low <= high:
            yield low, high, 0, self._full + r * b


@dataclass(frozen=True)
class WorldSet:
    # Scope identifies the state and rules, view the actor and visible history,
    # protocol the sampling stream, horizon, reply limits and decision settings.
    scope: Hashable
    view: Hashable
    protocol: Hashable
    worlds: tuple

    def __post_init__(self):
        _require(type(self.worlds) is tuple and self.worlds and len(set(self.worlds)) == len(self.worlds)
                 and all(x is not None and x != "" for x in (self.scope, self.view, self.protocol, *self.worlds)),
                 "unidentified or repeated worlds")


def _ordered(panel, pairs):
    rows = tuple(pairs)
    table = dict(rows)
    _require(len(rows) == len(table) and table.keys() == set(panel.worlds), "unmatched support")
    return tuple(table[k] for k in panel.worlds)


def _mass(values):
    """Exact probability mass of the lower quarter, symmetric at equal outcomes."""
    n = len(values)
    boundary = sorted(values)[(n - 1) // 4]
    full = 4 * sum(x < boundary for x in values)
    shared = Q(n - full, values.count(boundary))
    return tuple(Q(4 if x < boundary else shared if x == boundary else 0, n) for x in values)


def _dot(mass, values):
    return sum(p * x for p, x in zip(mass, values, strict=True))


def _round(v):
    return int(v + Q(1, 2) if v >= 0 else v - Q(1, 2))


@dataclass(frozen=True)
class Estimate:
    panel: WorldSet
    objective: Objective
    values: tuple[int, ...]
    mass: tuple[Q, ...]
    mean: Q
    tail: Q
    raw: Q
    rounded: int
    score: int

    @classmethod
    def evaluate(cls, panel: WorldSet, objective: Objective, observations: Iterable, *, recorded=None):
        """Require one integral, complete, joint return per declared world."""
        values = _ordered(panel, observations)
        m, t = integer_risk(values)
        mass = _mass(values)
        mean, tail = Q(sum(values), len(values)), _dot(mass, values)
        w = objective.weight
        rounded, score = objective.apply(m, t)
        if recorded is not None:
            _require(type(recorded) is int and recorded == score, "adapter score differs from exact audit")
        return cls(panel, objective, values, mass, mean, tail, mean + w * (tail - mean), rounded, score)


@dataclass(frozen=True)
class Difference:
    # First line holds old world weights fixed. The other lines are required
    # even if only one subordinate decision changed.
    fixed_mass: Q
    tail_change: Q
    preference: Q
    rounding: Q
    adjustment: int
    saturation: int
    total: int


def _aligned(old, new):
    a, b = old.panel, new.panel
    _require((a.scope, a.view, a.protocol) == (b.scope, b.view, b.protocol),
             "different decision, view or horizon")
    return _ordered(a, zip(b.worlds, new.values, strict=True))


def compare(old: Estimate, new: Estimate) -> Difference:
    """A plan comparison. A local intervention requires additional evidence below."""
    aligned = _aligned(old, new)
    w = old.objective.weight
    frozen_tail = _dot(old.mass, aligned)
    frozen = (1 - w) * (new.mean - old.mean) + w * (frozen_tail - old.tail)
    switch = w * (new.tail - frozen_tail)
    preference = (new.objective.weight - w) * (new.tail - new.mean)
    rounded = new.rounded - old.rounded
    rounding = rounded - (new.raw - old.raw)
    adjustment = new.objective.adjustment - old.objective.adjustment
    total = new.score - old.score
    saturation = total - rounded - adjustment
    _require(switch <= 0 and frozen + switch + preference + rounding + adjustment + saturation == total,
             "unreconciled comparison")
    return Difference(frozen, switch, preference, rounding, adjustment, saturation, total)


@dataclass(frozen=True)
class Fork:
    """An observed common prefix and the two complete suffix values at one information set."""
    prefix: Segment
    original: Q
    replacement: Q
    old_action: Hashable
    new_action: Hashable


def substitution(old: Estimate, new: Estimate, history: Iterable, node: Hashable,
                 forks: Iterable, *, unchanged_policy: bool) -> Difference:
    """Verify the splice. The adapter must certify other decision rules stayed fixed.

    History maps every world to its visible information key or None if bypassed.
    New actions elsewhere may differ as a response to a different state.
    """
    _require(unchanged_policy is True and node is not None and node != "", "unidentified policy change")
    difference = compare(old, new)
    reach = _ordered(old.panel, history)
    rows = tuple(forks)
    changed = dict(rows)
    ids = old.panel.worlds
    _require(rows and len(changed) == len(rows)
             and set(changed) == {k for k, h in zip(ids, reach) if h == node}, "partial intervention")
    actions = set()
    for world, x, y in zip(ids, old.values, _aligned(old, new), strict=True):
        if world not in changed:
            _require(x == y, "unrelated world changed")
            continue
        fork = changed[world]
        _require(fork.old_action is not None and fork.new_action is not None and
                 fork.old_action != fork.new_action and
                 fork.prefix.value(fork.original) == x and fork.prefix.value(fork.replacement) == y,
                 "unverified common prefix or suffix")
        actions.add((fork.old_action, fork.new_action))
    _require(len(actions) == 1, "anticipating hidden information")
    return difference

@dataclass(frozen=True)
class Best:
    score: int
    witnesses: tuple


def conditional_values(completions: Iterable) -> dict[tuple, Best]:
    """Best evaluated, feasible joint continuations under each observed prefix.

    Supply (semantic policy key, tuple of nested choices, Estimate) for the
    eligible plans on ONE complete comparison panel. A prefix can leave
    unrelated decisions free. A gap is a cost of imposing this restriction
    within that pool, not the causal effect of one move. Missing means
    unknown. The caller's tie rule is retained by reporting every maximizer.
    """
    first = None
    keys, scores, ties = set(), {}, {}
    for key, path, estimate in completions:
        _require(key is not None and key not in keys and type(path) is tuple, "ambiguous completion")
        keys.add(key)
        if first is None:
            first = estimate
        else:
            _aligned(first, estimate)
        for i in range(len(path) + 1):
            h = path[:i]
            value = estimate.score
            if h not in scores or value > scores[h]:
                scores[h] = value
                ties[h] = [key]
            elif value == scores[h]:
                ties[h].append(key)
    return {h: Best(value, tuple(ties[h])) for h, value in scores.items()}
