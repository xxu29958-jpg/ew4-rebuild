"""Partial identification of one-time benefits with known attempt marginals.

All amounts at one common settlement date. This interface assumes exact
conditional marginals and unrestricted coupling given each scenario, with
nonnegative additive benefits and a signed background constant in the
scenario. Multiple opinions on the SAME event are not attempt marginals.
For shared constraints use common_mass on feasible settlement atoms.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from math import lcm
from typing import Hashable

from .contingent import Preference


def _check(ok, message):
    if not ok:
        raise ValueError(message)


def _key(k):
    _check(k is not None and k != "", "missing identity")
    try:
        hash(k)
    except TypeError as e:
        raise ValueError("unhashable identity") from e


@dataclass(frozen=True)
class Attempt:
    right: Hashable
    event: Hashable
    amount: int
    chance: Q

    def __post_init__(self):
        _key(self.right)
        _key(self.event)
        _check(type(self.amount) is int and self.amount >= 0, "nonnegative amount required")
        _check(type(self.chance) in (int, Q) and 0 <= self.chance <= 1, "exact probability required")


@dataclass(frozen=True)
class Scenario:
    key: Hashable
    mass: int
    cash: int
    attempts: tuple[Attempt, ...]

    def __post_init__(self):
        _key(self.key)
        _check(type(self.cash) is int and type(self.mass) is int and self.mass > 0, "invalid cash or mass")
        _check(type(self.attempts) is tuple and all(isinstance(a, Attempt) for a in self.attempts),
               "expected an immutable list of attempts")


@dataclass(frozen=True)
class Arc:
    event: Hashable
    start: Q
    length: Q
    amount: int


@dataclass(frozen=True)
class Law:
    # Increasing value, positive mass. For a single right, the half-open
    # arcs on a common circle reproduce the event marginals and the law.
    atoms: tuple[tuple[Q, Q], ...]
    arcs: tuple[Arc, ...] = ()

    def __post_init__(self):
        _check(bool(self.atoms) and all(type(v) in (Q, int) and type(p) in (Q, int) and p > 0
                                     for v, p in self.atoms), "invalid outcome law")
        _check(sum(p for _, p in self.atoms) == 1 and
               all(a[0] < b[0] for a, b in zip(self.atoms, self.atoms[1:])), "unnormalized or unordered law")

    @property
    def mean(self):
        return sum(v * p for v, p in self.atoms)

    def value(self, preference: Preference):
        n = lcm(*(Q(p).denominator for _, p in self.atoms))
        return preference.score(tuple(x for x, _ in self.atoms), tuple(int(p*n) for _, p in self.atoms))


@dataclass(frozen=True)
class Bounds:
    low: Law
    high: Law
    high_witnessed: bool

    def values(self, preference: Preference):
        return self.low.value(preference), self.high.value(preference)


def _law(pairs, arcs=()):
    mass = {}
    for v, p in pairs:
        if p:
            mass[v] = mass.get(v, Q()) + p
    return Law(tuple(sorted(mass.items())), tuple(arcs))


def _right(claims):
    rows = sorted(claims, key=lambda a: -a.amount)

    def settle(pack):
        arcs, paid = [], []
        used = cursor = Q()
        for a in rows:
            p = Q(a.chance)
            arcs.append(Arc(a.event, cursor if pack else Q(), p, a.amount))
            end = min(Q(1), used + p) if pack else max(used, p)
            paid.append((a.amount, end - used))
            used = end
            cursor = (cursor + p) % 1
        return _law(paid + [(0, 1-used)], arcs)
    return Bounds(settle(False), settle(True), True)


def rights(scenario: Scenario):
    """Canonicalize only genuine duplicate reports of the same attempt."""
    by_event, groups = {}, {}
    for a in scenario.attempts:
        if a.event in by_event:
            _check(by_event[a.event] == a, "conflicting report or cross-right dependency")
            continue
        by_event[a.event] = a
        groups.setdefault(a.right, []).append(a)
    return {key: _right(group) for key, group in groups.items()}


def _sum(laws, cash, opposite=False):
    # Merge all quantile steps at once. Reversing one law is exact for
    # the upper utility of TWO random benefits, not for three or more.
    changes = {}
    value = cash
    for i, law in enumerate(laws):
        items = law.atoms[::-1] if opposite and i == 1 else law.atoms
        previous, edge = items[0]
        value += previous
        for current, p in items[1:]:
            changes[edge] = changes.get(edge, 0) + current - previous
            previous, edge = current, edge + p
    start = Q()
    support = []
    for end, delta in sorted(changes.items()):
        support.append((value, end-start))
        value += delta
        start = end
    return _law(support+[(value, 1-start)])


def joint_bounds(scenarios):
    """Mix before measuring the lower tail. No overlap credit is added.

    Lower law attained by nesting and comonotone coupling of rights.
    Upper law attained for at most two uncertain upper marginals per
    scenario. Otherwise use an optimistic conditional-mean relaxation
    of the upper side only. high_witnessed=False means no certificate of
    attainability, not proof of a strict gap.
    """
    items = tuple(scenarios)
    _check(items and all(isinstance(t, Scenario) for t in items)
           and len({t.key for t in items}) == len(items), "missing or repeated scenario")
    total = sum(t.mass for t in items)
    low, high = [], []
    exact = True
    for t in items:
        row = tuple(rights(t).values())
        lower = _sum((z.low for z in row), t.cash)
        unknown = [z.high for z in row if len(z.high.atoms)>1]
        base = t.cash + sum(z.high.mean for z in row if len(z.high.atoms)==1)
        if len(unknown)>2:
            exact = False
            upper = _law([(base + sum(y.mean for y in unknown), Q(1))])
        else:
            upper = _sum(unknown, base, True)
        outer = Q(t.mass, total)
        low.extend((v, outer*p) for v, p in lower.atoms)
        high.extend((v, outer*p) for v, p in upper.atoms)
    return Bounds(_law(low), _law(high), exact)
