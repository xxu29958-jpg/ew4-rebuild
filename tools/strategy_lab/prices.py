"""Exact continuous prices for a fixed joint payoff law.

The adapter certifies the timing of the charge and the meaning of each
world. A price must not change feasibility, the signal, other choices, the
distribution or any payoff except for its ONE declared additive charge.
Rebuild the law when any of these conditions change. This is not the native
integer objective.
"""
from bisect import bisect_left, bisect_right
from dataclasses import dataclass
from fractions import Fraction as Q
from typing import Hashable

from .continuation import WorldSet


@dataclass(frozen=True)
class Exposure:
    world: Hashable
    mass: int
    gross: int
    pays: bool


@dataclass(frozen=True)
class Interval:
    """Closed nonnegative prices. A missing upper endpoint means infinity."""
    low: Q
    high: Q | None


@dataclass(frozen=True)
class _Line:
    start: Q
    value: Q
    rate: Q


class _Tail:
    def __init__(self, group):
        self.mass = [0]
        self.total = [0]
        self.outcomes = [0]
        for y, p in sorted(group):
            self.mass.append(self.mass[-1] + p)
            self.total.append(self.total[-1] + p*y)
            self.outcomes.append(y)

    def first(self, units):
        i = bisect_left(self.mass, units)
        return self.total[i] - (self.mass[i] - units)*self.outcomes[i]


def _envelope(rows, weight, alpha):
    n = sum(r.mass for r in rows)
    u = alpha*n
    mean = Q(sum(r.mass*r.gross for r in rows), n)
    charged, free = (_Tail((r.gross, r.mass) for r in rows if r.pays == tag)
                     for tag in (True, False))
    q = Q(charged.mass[-1], n)
    if not weight:
        return (_Line(Q(0), mean, q),)
    # s counts mass, not probability. Fill each group from the bottom.
    left = max(Q(0), u-free.mass[-1])
    right = min(u, charged.mass[-1])
    knots = {left, right, *charged.mass, *(u-p for p in free.mass)}
    result = []
    for s in sorted(k for k in knots if left <= k <= right):
        value = (1-weight)*mean + weight*(charged.first(s)+free.first(u-s))/u
        rate = (1-weight)*q + weight*s/u
        # The rates strictly increase. Remove lines that are never better
        # at a nonnegative price. Each can leave the stack only once.
        cross = Q(0)
        while result:
            prev = result[-1]
            cross = (value-prev.value)/(rate-prev.rate)
            if cross > prev.start:
                break
            result.pop()
        result.append(_Line(cross if result else Q(0), value, rate))
    return tuple(result)


@dataclass(frozen=True, init=False)
class PriceCurve:
    panel: WorldSet
    mass: tuple[int, ...]
    weight: Q
    alpha: Q
    _pieces: tuple[_Line, ...]

    def __init__(self, panel: WorldSet, events, *, weight=Q(1, 4), alpha=Q(1, 4)):
        if (not isinstance(panel, WorldSet) or type(weight) not in (int, Q) or
                type(alpha) not in (int, Q) or not 0 <= weight <= 1 or not 0 < alpha <= 1):
            raise ValueError("invalid panel or risk")
        rows = tuple(events)
        if any(not isinstance(r, Exposure) or type(r.mass) is not int or r.mass <= 0
               or type(r.gross) is not int or type(r.pays) is not bool for r in rows):
            raise ValueError("invalid exposure")
        masses = {r.world: r.mass for r in rows}
        if len(masses) != len(rows) or set(masses) != set(panel.worlds):
            raise ValueError("duplicate, missing or unknown world")
        object.__setattr__(self, "panel", panel)
        object.__setattr__(self, "mass", tuple(masses[i] for i in panel.worlds))
        object.__setattr__(self, "weight", Q(weight))
        object.__setattr__(self, "alpha", Q(alpha))
        object.__setattr__(self, "_pieces", _envelope(rows, Q(weight), Q(alpha)))

    def _line(self, price):
        index = bisect_right(self._pieces, price, key=lambda a: a.start)
        return self._pieces[index-1]

    def at(self, price):
        if type(price) not in (int, Q) or price < 0:
            raise ValueError("need a nonnegative exact price")
        line = self._line(price)
        return line.value-line.rate*price

    def affordable(self, baseline):
        """Return the entire range against a fixed, price-independent value."""
        if type(baseline) not in (int, Q):
            raise ValueError("need an exact baseline")
        if self.at(0) < baseline:
            return None
        limit = min(((p.value-baseline)/p.rate for p in self._pieces if p.rate), default=None)
        return Interval(Q(0), limit)

    def at_least(self, other):
        """All nonnegative prices where this policy ties or beats the other.

        A common exogenous world may trigger a different charge under each
        policy. No assumption that the difference of two curves is monotone.
        """
        if (not isinstance(other, PriceCurve) or self.panel != other.panel
                or self.mass != other.mass or self.weight != other.weight or self.alpha != other.alpha):
            raise ValueError("different support, actor, protocol or risk")
        starts = sorted({p.start for curve in (self, other) for p in curve._pieces})
        result = []
        for low, high in zip(starts, starts[1:] + [None], strict=True):
            a, b = self._line(low), other._line(low)
            intercept, rate = a.value-b.value, a.rate-b.rate
            if rate > 0:
                bound = intercept/rate
                high = bound if high is None else min(bound, high)
            elif rate < 0:
                low = max(low, intercept/rate)
            elif intercept < 0:
                continue
            if high is not None and low > high:
                continue
            if result and result[-1].high == low:
                result[-1] = Interval(result[-1].low, high)
            else:
                result.append(Interval(low, high))
        return tuple(result)
