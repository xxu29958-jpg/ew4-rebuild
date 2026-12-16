"""Small, exact comparisons on a COMMON uncertain settlement law.

Each atom has the totals of two already executable policies. The caller
provides all admissible paired atoms and exact moment equalities. Neither
the masses nor the policy may depend on an observation not yet made.
Fixed-size integer samples and divisible probability are different models.
No simulation, fitting or optimization inside hidden states occurs here.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from itertools import combinations
from math import lcm
from typing import Hashable

from .contingent import Preference
from .identification import _number, _reduce


@dataclass(frozen=True)
class Atom:
    key: Hashable
    first: int | Q
    second: int | Q

    def __post_init__(self):
        if self.key is None or self.key == "":
            raise ValueError("missing common atom")
        try:
            hash(self.key)
        except TypeError as e:
            raise ValueError("unhashable atom") from e
        _number(self.first)
        _number(self.second)


@dataclass(frozen=True)
class Witness:
    value: int | Q
    mass: tuple[tuple[Hashable, Q], ...]  # Positive entries only.


@dataclass(frozen=True)
class Comparison:
    exhausted: bool
    complete_support: bool
    checks: int
    evaluations: int
    smallest: Witness | None
    largest: Witness | None

    @property
    def status(self):
        if not self.exhausted or not self.complete_support:
            return "unresolved"
        if self.smallest is None:
            return "incompatible"
        lo, hi = self.smallest.value, self.largest.value
        if lo == hi:
            return "identified"
        if lo > 0 or hi < 0:
            return "strict preference"
        return "ambiguous"

    @property
    def bounds(self):
        if self.status not in ("incompatible", "unresolved"):
            return self.smallest.value, self.largest.value
        return None


def _cuts(atoms, pref):
    # For max U(A)-U(B), partition the feasible masses by a quantile
    # of B. U(B) is affine on each cell, U(A) is convex. A vertex has
    # at most ONE additional independent tight prefix: if both bind,
    # mass on the tie group is zero. Reverse A,B for the minimum.
    if pref.weight and pref.alpha < 1:
        done = set()
        for values in ([a.first for a in atoms], [a.second for a in atoms]):
            for threshold in sorted(set(values))[:-1]:
                mask = tuple(Q(v <= threshold) for v in values)
                if mask not in done:
                    done.add(mask)
                    yield mask + (Q(pref.alpha),)


_BILL = object()


def _bases(rows, n):
    k = len(rows)
    for subset in combinations(range(n), k):
        yield _BILL
        square = _reduce(([row[j] for j in subset]+[row[-1]] for row in rows), k)
        if not square or len(square) != k or min(row[-1] for row in square) < 0:
            yield None
            continue
        q = [Q(0)] * n
        for j, row in zip(subset, square):
            q[j] = row[-1]
        yield tuple(q)


def _vertices(rows, atoms, pref):
    n = len(atoms)
    any_base = False
    for q in _bases(rows, n):
        any_base |= q is not None and q is not _BILL
        yield q
    if any_base and len(rows) < n:
        for cut in _cuts(atoms, pref):
            sliced = _reduce([*rows, cut], n)
            if sliced and len(sliced) > len(rows):
                yield from _bases(sliced, n)


def _integer(rows, n, size):
    # Weak compositions without materializing a range proportional to size.
    q = [0] * (n-1) + [size]
    while True:
        yield _BILL
        ok = all(sum(c*k for c, k in zip(row[:-1], q)) == size*row[-1] for row in rows)
        yield tuple(Q(v, size) for v in q) if ok else None
        j = next(i for i in reversed(range(n)) if q[i])
        if j == 0:
            break
        rest = q[j]
        q[j] = 0
        q[j-1] += 1
        q[-1] = rest - 1


def compare(atoms, moments=(), *, preference=Preference(), complete_support, budget, size=None):
    """Return sharp endpoints only after exhaustive, closed verification.

    A moment is (coefficients_by_atom, rhs), with omitted coefficients
    equal to zero. Budget counts attempted bases (including singular
    ones) or integer mass tables, not covers, arithmetic or simulations.
    Duplicate feasible laws are scored only once. Partial witnesses refer
    solely to the supplied rows. Uncovered support never gives a verdict.
    """
    atoms = tuple(atoms)
    n = len(atoms)
    if not n or not all(isinstance(t, Atom) for t in atoms) or len({t.key for t in atoms}) != n:
        raise ValueError("expected nonempty distinct common atoms")
    if (type(complete_support) is not bool or type(budget) is not int or budget < 0
            or not isinstance(preference, Preference)):
        raise ValueError("bad scope, budget or objective")
    if size is not None and (type(size) is not int or size <= 0):
        raise ValueError("integer mass size required")
    if size is None and preference.integer is not None:
        raise ValueError("rounding requires direct integer-table verification")
    labels = {t.key for t in atoms}
    rows = [(Q(1),) * (n+1)]
    for factors, target in moments:
        if not hasattr(factors, "get") or not set(factors) <= labels:
            raise ValueError("unsupported moment")
        rows.append(tuple(_number(factors.get(t.key, 0)) for t in atoms) + (_number(target),))
    rows = _reduce(rows, n)
    if not rows:
        return Comparison(True, complete_support, 0, 0, None, None)
    cases = _vertices(rows, atoms, preference) if size is None else _integer(rows, n, size)
    small = large = None
    checked = 0
    seen = set()
    for q in cases:
        if q is _BILL:
            if checked == budget:
                return Comparison(False, complete_support, checked, len(seen), small, large)
            checked += 1
            continue
        if q is None or q in seen:
            continue
        seen.add(q)
        scale = lcm(*(p.denominator for p in q))
        support = tuple((a, p) for a, p in zip(atoms, q) if p)
        counts = tuple(int(p*scale) for a, p in support)
        diff = (preference.score(tuple(a.first for a, _ in support), counts)
                - preference.score(tuple(a.second for a, _ in support), counts))
        entry = Witness(diff, tuple((a.key, p) for a, p in support))
        if small is None or diff < small.value:
            small = entry
        if large is None or diff > large.value:
            large = entry
    return Comparison(True, complete_support, checked, len(seen), small, large)
