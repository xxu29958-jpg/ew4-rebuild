"""Opportunity lost when options are withdrawn and scenario alignments are missing.

This is an offline, perfect-information comparator for complete returns.
Each column may be permuted independently and has the same positive mass in
each row. If one ordering is known, use oracle_gap on that ordering. A range
over unrestricted permutations may be an outer bound under further constraints,
but its witnesses then need not be feasible. No action or sample is generated.
"""
from collections import Counter
from dataclasses import dataclass
from fractions import Fraction
from itertools import accumulate
from math import ceil, floor

from .batches import integer_risk
from .continuation import Objective


@dataclass(frozen=True)
class Gap:
    continuous: Fraction
    integer: int


@dataclass(frozen=True)
class Alignment:
    """One common ordering for the two scores. Columns retain their identities."""
    kept: tuple[tuple[int, ...], ...]
    withdrawn: tuple[tuple[int, ...], ...]
    loss: Gap


@dataclass(frozen=True)
class Endpoint:
    """The integer extremum lies between witness.loss.integer and outer."""
    witness: Alignment
    outer: int
    transitions: int

    @property
    def exact(self):
        return self.outer == self.witness.loss.integer


@dataclass(frozen=True)
class Range:
    minimum: Alignment
    maximum: Alignment
    integer_min: Endpoint
    integer_max: Endpoint


def _inputs(kept, withdrawn, weight):
    obj = Objective(weight)
    left, right = (tuple(map(tuple, group)) for group in (kept, withdrawn))
    if not left or not right or not left[0]:
        raise ValueError("two nonempty groups of complete columns required")
    for col in left + right:
        if len(col) != len(left[0]) or any(type(x) is not int for x in col):
            raise ValueError("expected the same number of signed integer observations")
    return left, right, obj


def _loss(before, after, obj):
    def value(v):
        n = len(v)
        mean = Fraction(sum(v), n)
        end = sorted(v)
        tail = Fraction(sum(end[i // 4] for i in range(n)), n)
        # No clipping or proposal-specific post-score adjustment in this objective.
        return mean + obj.weight * (tail - mean), obj.apply(*integer_risk(v))[0]

    high, high_i = value(before)
    low, low_i = value(after)
    return Gap(high - low, high_i - low_i)


def oracle_gap(kept, withdrawn, weight):
    """Evaluate an actual alignment, never independently choosing two orderings."""
    left, right, obj = _inputs(kept, withdrawn, weight)
    return _loss(tuple(map(max, zip(*left, *right))), tuple(map(max, zip(*left))), obj)


@dataclass(frozen=True)
class _Band:
    # Cumulative counts for a group maximum. Steps cannot exceed mass.
    lower: tuple[int, ...]
    upper: tuple[int, ...]
    mass: tuple[int, ...]


def _band(group, levels, n):
    # Minimum group maximum by aligned ranks, maximum by the n largest
    # entries in the pool. Subtracting the other (m-1)*n occurrences
    # gives the cumulative count of that upper order statistic.
    pool = Counter(x for col in group for x in col)
    aligned = Counter(map(max, zip(*map(sorted, group))))
    mass = tuple(pool[x] for x in levels)
    skip = (len(group) - 1) * n
    lower = tuple(max(0, k - skip) for k in accumulate(mass))
    upper = tuple(accumulate(aligned[x] for x in levels))
    return _Band(lower, upper, mass)


def _increments(counts):
    used = 0
    for count in counts:
        yield count - used
        used = count


def _sorted(levels, counts):
    return tuple(u for u, size in zip(levels, _increments(counts)) for _ in range(size))


def _fill(group, levels, counts):
    """Give each row a distinct attaining cell, then sort each column's remainder."""
    caps = _sorted(levels, counts)
    columns = [[None] * len(caps) for _ in group]
    remaining = [Counter(col) for col in group]
    for r, cap in enumerate(caps):
        for col, bag in zip(columns, remaining):
            if bag[cap]:
                col[r] = cap
                bag[cap] -= 1
                break
        else:
            raise ArithmeticError("maximum has no attaining occurrence")
    for col, bag in zip(columns, remaining):
        free = (i for i, x in enumerate(col) if x is None)
        for i, x in zip(free, sorted(bag.elements()), strict=True):
            col[i] = x
    if tuple(map(max, zip(*columns))) != caps:
        raise ArithmeticError("invalid marginal witness")
    return tuple(map(tuple, columns))


def _join(a, b, n, maximum):
    return max(0, a + b - n) if maximum else min(a, b)


def _sums(value, count, n):
    return value * count, value * min(n, 4 * count)


def _score(obj, n, total, tail):
    return obj.apply(int(Fraction(total, n)), int(Fraction(tail, n)))[0]


def _pivots(a, b, levels, n, obj):
    # A lower prefix followed by an upper suffix has cumulative
    # counts equal to the horizontal level u projected onto the band.
    # See the proof in the accompanying coupling study.
    amin, amax = (_sorted(levels, h) for h in (a.upper, a.lower))
    bmin, bmax = (_sorted(levels, k) for k in (b.upper, b.lower))
    best_min = best_max = best_gap = None
    for u in range(n + 1):
        z = amin[:u] + amax[u:]
        low = _loss(tuple(map(max, zip(z, bmin))), z, obj)
        high = _loss(tuple(sorted(z + bmax)[n:]), z, obj)
        if best_min is None or low.integer < best_min[0]:
            best_min = low.integer, u
        if best_max is None or high.integer > best_max[0]:
            best_max = high.integer, u
        if best_gap is None or high.continuous > best_gap[0]:
            best_gap = high.continuous, u

    def counts(pair):
        score, pivot = pair
        return score, tuple(min(max(pivot, x), y) for x, y in zip(a.lower, a.upper))

    return counts(best_min), counts(best_max), counts(best_gap)


def _suffix(a, b, levels, n, mean, tail, maximum):
    """Extreme unprocessed deficits (from the highest level), indexed by count."""
    # A,C are ordered maxima. At a fixed count all continuations can be
    # combined with the current prefix. For each of the mean, tail and blend
    # consider the difference itself, not two independent endpoint scores.
    choose = max if maximum else min
    right = [{n: (0,) * 7}]
    for j in reversed(range(len(levels) - 1)):
        width = levels[j + 1] - levels[j]
        nxt = right[-1]
        layer = {}
        for x in range(a.lower[j], a.upper[j] + 1):
            lo = max(a.lower[j + 1], x)
            hi = min(a.upper[j + 1], x + a.mass[j + 1])
            g = _join(x, b[j], n, maximum)
            da, dt = _sums(width, x, n)
            dc, de = _sums(width, g, n)
            # The least and greatest feasible next counts can be
            # extended greedily for the two individual monotone scores.
            r, s = (nxt[hi], nxt[lo]) if maximum else (nxt[lo], nxt[hi])
            options = range(lo, hi + 1)
            dm, db = da - dc, dt - de
            layer[x] = (da + r[0], dt + r[1], dc + s[2], de + s[3],
                        dm + choose(nxt[k][4] for k in options),
                        db + choose(nxt[k][5] for k in options),
                        mean * dm + tail * db + choose(nxt[k][6] for k in options))
        right.append(layer)
    return right[::-1]


def _integer_extreme(a, b, levels, n, obj, maximum, initial, target, limit, crossing):
    """Bounded dynamic program on cumulative counts and integer deficits."""
    best, histogram = initial
    if best == target or a.lower == a.upper:
        return initial, best, 0
    if not limit:
        return initial, target, 0
    top = n * levels[-1]
    w = Fraction(obj.weight)
    q, t = w.denominator, w.numerator
    m = q - t
    # A difference between two rounded blends can gain q/q only
    # at opposing half-ties. At most (q-1)/q can be lost.
    error = (n - 1) * (q if maximum else q + m * crossing[0] + t * crossing[1])
    error += n * (2 * (q // 2) if maximum else q - 1)
    layers = _suffix(a, b, levels, n, m, t, maximum)

    def trunc(value):
        return value // n if value >= 0 else -((-value) // n)

    def possible(j, x, sa, st, sc, se):
        # Prefix deficits from levels < j, followed by a suffix from j.
        # Each bound is one-sided. None assumes independent attainability.
        a1, a2, c1, c2, dm, dt, mix = layers[j][x]
        change = m * (sa - sc) + t * (st - se) + mix
        if maximum:
            if (change + error) // (n * q) <= best:
                return False
        elif -((error - change) // (n * q)) >= best:
            return False
        am, at = trunc(top - sa - a1), trunc(top - st - a2)
        cm, ct = trunc(top - sc - c1), trunc(top - se - c2)
        if maximum:
            md = min(cm - am, (sa - sc + dm + n - 1) // n)
            td = min(ct - at, (st - se + dt + n - 1) // n)
            extra = int(q % 2 == 0 and m * am + t * at < 0 < m * cm + t * ct)
            return (m * md + t * td + q - 1 + extra) // q > best
        md = max(0, cm - am, (sa - sc + dm) // n - crossing[0])
        td = max(0, ct - at, (st - se + dt) // n - crossing[1])
        return (m * md + t * td) // q < best

    # Keep a single predecessor for each distinct state. A depth-first
    # traversal obtains feasible complete witnesses even on early stop.
    todo = [(0, 0, 0, 0, 0, 0, None)]
    seen = set()
    work = 0
    while todo:
        j, h, sa, st, sc, se, trace = todo.pop()
        lo = max(h, a.lower[j])
        hi = min(h + a.mass[j], a.upper[j])
        for x in range(lo, hi + 1):
            if work == limit:
                return (best, histogram), target, work
            work += 1
            g = _join(x, b[j], n, maximum)
            # Before the lower quarter fills its deficit is four times
            # the ordinary deficit. Once filled, its signed truncated
            # value is final, independent of every later observation.
            # Keep raw deficits for pruning the representative only.
            fa = trunc(n * levels[j] - st) if t and 4 * x >= n else None
            fc = trunc(n * levels[j] - se) if t and 4 * g >= n else None
            key = (j, x, sa if m or fa is None else None, fa,
                   sc if m or fc is None else None, fc)
            if key in seen:
                continue
            seen.add(key)
            if not possible(j, x, sa, st, sc, se):
                continue
            link = (trace, j, x - h) if x > h else trace
            if j + 1 < len(levels):
                width = levels[j + 1] - levels[j]
                da, dt = _sums(width, x, n)
                dc, de = _sums(width, g, n)
                todo.append((j + 1, x, sa + da, st + dt, sc + dc, se + de, link))
                continue
            score = _score(obj, n, top - sc, top - se) - _score(obj, n, top - sa, top - st)
            if (score > best if maximum else score < best):
                changes = [0] * len(levels)
                while link:
                    link, index, entries = link
                    changes[index] = entries
                best, histogram = score, tuple(accumulate(changes))
                if best == target:
                    return (best, histogram), best, work
    return (best, histogram), best, work


def oracle_range(kept, withdrawn, weight, *, transition_limit=50_000):
    """Exact continuous endpoints and bounded integer endpoints with witnesses.

    The weight is a Fraction or an integer in [0,1]. The integer calculation
    truncates mean and tail separately before mixing and rounding away at
    ties. The optional transition limit applies *per integer endpoint*, not
    to world queries. Zero requests analytic bounds and witnesses only.
    """
    left, right, obj = _inputs(kept, withdrawn, weight)
    if type(transition_limit) is not int or transition_limit < 0:
        raise ValueError("expected a nonnegative transition limit")
    levels = sorted({x for col in left + right for x in col})
    n = len(left[0])
    a, b = _band(left, levels, n), _band(right, levels, n)

    def witness(h, k, maximum):
        one = _fill(left, levels, h)
        other = _fill(right, levels, k)
        if maximum:
            other = tuple(col[::-1] for col in other)
        return Alignment(one, other, oracle_gap(one, other, weight))

    low = witness(a.lower, b.upper, False)
    best_min, best_max, (high_gap, high_h) = _pivots(a, b, levels, n, obj)
    high = witness(high_h, b.lower, True)
    if high.loss.continuous != high_gap:
        raise ArithmeticError("misaligned upper witness")

    # For ordered raw components y >= x the error of trunc(y)-trunc(x)
    # is at most (n-1)/n upward. The downward error doubles only across
    # zero. Rounding the two final rational blends has a separate cost.
    a_min = _sorted(levels, a.upper)
    a_max = _sorted(levels, a.lower)
    c_min = _sorted(levels, (min(x, y) for x, y in zip(a.upper, b.upper)))
    c_max = _sorted(levels, (max(0, x + y - n) for x, y in zip(a.lower, b.lower)))
    missing = Fraction(n - 1, n)
    den = Fraction(weight).denominator
    rounding = Fraction(2 * (den // 2), den)
    signs = (sum(a_min) < 0 < sum(c_max),
             sum(a_min[i // 4] for i in range(n)) < 0 < sum(c_max[i // 4] for i in range(n)))
    crossing = (1 - weight) * signs[0] + weight * signs[1]
    # Comparing any histogram with a suitable pivot loses at most
    # one unit per truncation, one more if it crosses zero, and
    # one for rounding a nonintegral blend. The two truncation
    # errors are combined by convex weights, not summed.
    slack = 1 + int(crossing > 0) + int(den > 1)
    floor_gap = max(0, best_min[0] - slack, _loss(c_min, a_max, obj).integer,
                    ceil(low.loss.continuous - missing * (1 + crossing) - Fraction(den - 1, den)))
    ceiling_gap = min(best_max[0] + slack, _loss(c_max, a_min, obj).integer,
                      floor(high.loss.continuous + missing + rounding))

    def integer(k, maximum, first, target):
        (score, h), outer, spent = _integer_extreme(a, k, levels, n, obj, maximum, first,
                                                   target, transition_limit, signs)
        choice = witness(h, k, maximum)
        if choice.loss.integer != score or not floor_gap <= score <= ceiling_gap:
            raise ArithmeticError("invalid integer witness or bound")
        return Endpoint(choice, outer, spent)

    return Range(low, high, integer(b.upper, False, best_min, floor_gap),
                 integer(b.lower, True, best_max, ceiling_gap))
