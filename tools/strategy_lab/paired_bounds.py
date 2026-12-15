"""Offline score differences on one predeclared panel, with paired constraints.

A row is a box intersected with a band on A-B. Rows have equal mass and can
be completed independently. If this relaxes further domain constraints, the
outer bounds remain safe but a witness may be inadmissible. An adaptive
response path is not a common panel. There is no selection or rollout here.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from heapq import heappop, heappush
from math import gcd
from typing import Hashable, Iterable

from .batches import integer_risk
from .continuation import Objective, WorldSet, _ordered, _require


@dataclass(frozen=True)
class PairBand:
    a_low: int
    a_high: int
    b_low: int
    b_high: int
    delta_low: int
    delta_high: int

    def __post_init__(self):
        fields = (self.a_low, self.a_high, self.b_low, self.b_high, self.delta_low, self.delta_high)
        _require(all(type(i) is int for i in fields), "expected integral paired observations")
        lo = max(self.delta_low, self.a_low - self.b_high)
        hi = min(self.delta_high, self.a_high - self.b_low)
        _require(self.a_low <= self.a_high and self.b_low <= self.b_high and lo <= hi, "infeasible band")

    def reverse(self):
        return PairBand(self.b_low, self.b_high, self.a_low, self.a_high, -self.delta_high, -self.delta_low)

    def _face(self):
        # A can increase or B decrease up to this difference. Both scores
        # are monotone even with signed truncation and nearest rounding.
        d = min(self.delta_high, self.a_high - self.b_low)
        return max(self.b_low, self.a_low - d), min(self.b_high, self.a_high - d), d


@dataclass(frozen=True)
class Completion:
    a: tuple[int, ...]
    b: tuple[int, ...]
    continuous: Q
    integer: int


@dataclass(frozen=True)
class Extreme:
    relaxed: Completion
    witness: Completion
    outer: int
    splits: int
    # Upper proof in oriented coordinates. For minimum, exchange A and B.
    thresholds: tuple[tuple[int, int], ...]

    @property
    def gap(self):
        return abs(self.witness.integer - self.outer)


@dataclass(frozen=True)
class PairedBounds:
    panel: WorldSet
    minimum: Extreme
    maximum: Extreme


def _quantized_gain(al, ah, bl, bh, diff, scale, nearest=False):
    """Max Q(a)-Q(b) with a-b <= diff. Return a maximizing b too.

    Q truncates toward zero, or rounds nearest with ties away from zero.
    Take a=min(ah,b+diff). On the plateau only its first b matters. On
    each sign interval either endpoint's quantizer is floor((z+c)/scale).
    Their difference is periodic, first peaking at the start or the very
    next increase in the numerator's quantized value.
    """
    first = max(bl, al - diff)
    if first > bh:
        raise ArithmeticError("empty scalar relaxation")

    def offset(z):
        if nearest:
            return (scale - int(z < 0)) // 2
        return scale - 1 if z < 0 else 0

    def q(z):
        return (z + offset(z)) // scale

    def candidate(b):
        return q(min(ah, b + diff)) - q(b), b

    last = min(bh, ah - diff)
    if first >= last:
        return candidate(first)
    ends = [first] + sorted({t for t in (0, -diff) if first < t <= last}) + [last + 1]
    best = candidate(first)
    for start, stop in zip(ends, ends[1:]):
        a = start + diff
        jump = start + scale - (a + offset(a)) % scale
        best = max(best, candidate(start))
        if jump < stop:
            best = max(best, candidate(jump))
    return best


def _totals(v):
    n = len(v)
    part, rem = divmod(n, 4)
    ordered = sorted(v)
    return sum(v), 4 * sum(ordered[:part]) + rem * ordered[part], ordered[(n - 1) // 4]


def _trunc(z, n):
    return z // n if z >= 0 else -((-z) // n)


def _shift(x, delta):
    return tuple(v + d for v, d in zip(x, delta, strict=True))


def _fill(lo, hi, total):
    left = total - sum(lo)
    point = list(lo)
    for i, (p, q) in enumerate(zip(lo, hi)):
        step = min(q - p, left)
        point[i] += step
        left -= step
        if not left:
            break
    return tuple(point)


def _cells(lo, hi, unit):
    # Raw lower-tail total is <= the sum and is a multiple of unit.
    # Negative mean, nonnegative mean with negative tail, nonnegative tail.
    ml, tl = lo[:2]
    mh, th = hi[:2]
    for a, b, l, h in ((ml, min(-1, mh), tl, min(-unit, th)),
                       (max(ml, 0), mh, tl, min(-unit, th)),
                       (max(ml, 0), mh, max(tl, 0), th)):
        if a <= b and l <= h:
            yield a, b, l, h


def _sign_cap(al, ah, bl, bh, n, tail_bound, weight):
    """Refine the component relaxation without assuming independent signs."""
    g = n if n <= 4 else gcd(n, 4)
    d = al[0] - bl[0]
    p, q = weight.numerator, weight.denominator

    def mix(s, t):
        return (q - p) * _trunc(s, n) + p * _trunc(t, n)

    bounds = []
    for la, ua, lt, ut in _cells(al, ah, g):
        for lb, ub, lv, uv in _cells(bl, bh, g):
            # T_A <= T_B + tail_bound. Means have an exact difference.
            vb = max(lv, lt - tail_bound)
            bot = max(lb, la - d, lt - d, vb)
            top = min(ub, ua - d)
            if bot > top:
                continue
            tv = min(uv, top // g * g)
            tu = min(ut, (top + d) // g * g, tv + tail_bound)
            if vb > tv or lt > tu:
                continue
            m, _ = _quantized_gain(bot + d, top + d, bot, top, d, n)
            t, _ = _quantized_gain(lt // g, tu // g, vb // g, tv // g, tail_bound // g, n // g)
            cap, _ = _quantized_gain(mix(bot + d, lt), mix(top + d, tu), mix(bot, vb), mix(top, tv),
                                     (q - p) * m + p * t, q, nearest=True)
            bounds.append(cap)
    return max(bounds)


def _floor_sum(count, modulus, step, start):
    """Sum floor((step*i + start) / modulus) for i=0,...,count-1."""
    result = 0
    while True:
        a, step = divmod(step, modulus)
        b, start = divmod(start, modulus)
        result += count * (count - 1) // 2 * a + count * b
        top = step * count + start
        if top < modulus:
            return result
        count, start = divmod(top, modulus)
        step, modulus = modulus, step


def _carry(low, high, step, start, modulus, extra):
    """Find a residue that carries when adding extra, or any point if none."""
    if not extra:
        return low
    start += step * low

    def occurs(length):
        return (_floor_sum(length, modulus, step, start + extra)
                > _floor_sum(length, modulus, step, start))

    size = min(high - low + 1, modulus // gcd(modulus, step))
    if not occurs(size):
        return low
    first = 1
    while first < size:
        mid = (first + size) // 2
        if occurs(mid):
            size = mid
        else:
            first = mid + 1
    return low + first - 1


def _parts(low, high, a, b):
    cuts = [low] + sorted({z for z in (a, b) if low < z <= high}) + [high + 1]
    return ((lo, stop - 1) for lo, stop in zip(cuts, cuts[1:]))


def _fixed_tail_sum(low, high, delta, n, ta, tb, weight):
    """Optimize over all B totals in an interval when truncated tails are fixed."""
    p, q = weight.numerator, weight.denominator
    slope = q - p
    if not slope or low == high:
        return low
    best = None
    for left, right in _parts(low, high, 0, -delta):
        # z is the truncated B mean. Write s+c_b = n*z+j.
        cb = n - 1 if left < 0 else 0
        ca = n - 1 if left + delta < 0 else 0
        change, rem = divmod(delta + ca - cb, n)
        for j, end, diff in ((0, n - rem - 1, change), (n - rem, n - 1, change + 1)):
            if j > end:
                continue
            lo = -((end - left - cb) // n)
            hi = (right + cb - j) // n
            if lo > hi:
                continue
            # On each sign interval the final rounded difference takes
            # at most two consecutive values, determined by one carry.
            u = slope * diff + p * ta
            v = p * tb
            for s, t in _parts(lo, hi, -(u // slope), -(v // slope)):
                a = u + (q - int(s * slope + u < 0)) // 2
                b = v + (q - int(s * slope + v < 0)) // 2
                z = _carry(s, t, slope, b, q, (a - b) % q)
                gain = (slope * z + a) // q - (slope * z + b) // q
                total = max(left, n * z + j - cb)
                if best is None or gain > best[0]:
                    best = gain, total
    return best[1]


def _preserve_tails(x, low, high, shift, weight):
    # Freeze just enough lowest coordinates on each side. The remaining
    # ones can move up or down without changing either tail, and realize
    # every integral total between the resulting lower and upper sums.
    n = len(x)
    size = (n + 3) // 4
    a = _shift(x, shift)
    left = sorted(range(n), key=lambda i: (a[i], high[i] - x[i]))[:size]
    right = sorted(range(n), key=lambda i: (x[i], high[i] - x[i]))[:size]
    fixed = set(left + right)
    u, v = a[left[-1]], x[right[-1]]
    lo = tuple(x[i] if i in fixed else max(low[i], u - shift[i], v) for i in range(n))
    hi = tuple(x[i] if i in fixed else high[i] for i in range(n))
    ta, tb = _trunc(_totals(a)[1], n), _trunc(_totals(x)[1], n)
    total = _fixed_tail_sum(sum(lo), sum(hi), sum(shift), n, ta, tb, weight)
    return _fill(lo, hi, total)


def _enclose(low, high, shift, tail_bound, weight, refine=False):
    """Bound components on a reduced box, then bound the final rounding."""
    n = len(low)
    al, ah = _totals(_shift(low, shift)), _totals(_shift(high, shift))
    bl, bh = _totals(low), _totals(high)
    mean, target = _quantized_gain(al[0], ah[0], bl[0], bh[0], sum(shift), n)
    g = gcd(n, 4)
    tail, _ = _quantized_gain(al[1] // g, ah[1] // g, bl[1] // g, bh[1] // g, tail_bound // g, n // g)
    p, q = weight.numerator, weight.denominator

    def mix(z):
        return (q - p) * _trunc(z[0], n) + p * _trunc(z[1], n)

    bound, _ = _quantized_gain(mix(al), mix(ah), mix(bl), mix(bh),
                               (q - p) * mean + p * tail, q, nearest=True)
    if refine:
        first = _trunc(al[1], n), _trunc(bl[1], n)
        if first == (_trunc(ah[1], n), _trunc(bh[1], n)):
            # By monotonicity both truncated tails are fixed on the entire
            # box. Every B sum in this interval has an integral completion.
            d = sum(shift)
            target = _fixed_tail_sum(bl[0], bh[0], d, n, *first, weight)
            obj = Objective(weight)
            exact = (obj.apply(_trunc(target + d, n), first[0])[0]
                     - obj.apply(_trunc(target, n), first[1])[0])
            return exact, target
        bound = min(bound, _sign_cap(al, ah, bl, bh, n, tail_bound, weight))
    return bound, target


def _endpoint(rows, obj, adjustment, split_limit, reverse):
    # Maximize oriented A-B. At a fixed lower-tail threshold t for A, the
    # same B=clip(t-d, low, high) optimizes against EVERY lower-tail weight
    # vector for B. Between consecutive t endpoints the remaining objective
    # is affine minus concave, so an endpoint attains the continuous maximum.
    low, high, shift = zip(*(r._face() for r in rows))
    n, weight = len(rows), obj.weight
    best = best_tail = None
    at_score = at_tail = None
    thresholds = []

    def observe(x, threshold=None):
        nonlocal best, at_score, best_tail, at_tail
        a = _shift(x, shift)
        ma, ta, _ = _totals(a)
        mb, tb, quantile = _totals(x)
        if threshold is not None:
            thresholds.append((threshold, quantile))
            if best_tail is None or ta - tb > best_tail:
                best_tail, at_tail = ta - tb, x
        score = (obj.apply(_trunc(ma, n), _trunc(ta, n))[0]
                 - obj.apply(_trunc(mb, n), _trunc(tb, n))[0])
        if best is None or score > best:
            best, at_score = score, x

    for t in sorted(set(_shift(low, shift)) | set(_shift(high, shift))):
        x = tuple(min(q, max(p, t - d)) for p, q, d in zip(low, high, shift))
        observe(x, t)

    # One continuous certificate suffices over all descendant boxes.
    # Expensive transition calls, candidate choices and sample counts are
    # external and never modified. Subdivision is optional arithmetic only.
    pending = []
    splits = 0

    def admit(lo, hi, parent=None):
        cap, target = _enclose(lo, hi, shift, best_tail, weight, split_limit > 0)
        if parent is not None:
            cap = min(cap, parent)
        if cap > best:
            observe(_fill(lo, hi, target))
        if cap > best:
            observe(lo)
        if cap > best:
            observe(hi)
        if parent is None and split_limit and cap > best:
            observe(_preserve_tails(at_tail, lo, hi, shift, weight))
            if cap > best and at_score != at_tail:
                observe(_preserve_tails(at_score, lo, hi, shift, weight))
        if cap > best:
            heappush(pending, (-cap, -splits, lo, hi))

    admit(low, high)
    while pending and -pending[0][0] > best and splits < split_limit:
        neg, _, lo, hi = heappop(pending)
        i = max(range(n), key=lambda k: hi[k] - lo[k])
        if lo[i] == hi[i]:
            raise ArithmeticError("a singleton has a positive gap")
        mid = (lo[i] + hi[i]) // 2
        splits += 1
        admit(lo, (*hi[:i], mid, *hi[i+1:]), -neg)
        admit((*lo[:i], mid + 1, *lo[i+1:]), hi, -neg)
    upper = max(best, -pending[0][0]) if pending else best

    def point(x):
        a, b = _shift(x, shift), x
        if reverse:
            a, b = b, a
        ma, ta, _ = _totals(a)
        mb, tb, _ = _totals(b)
        value = Q((1 - weight) * (ma - mb) + weight * (ta - tb), n)
        score = obj.apply(*integer_risk(a))[0] - obj.apply(*integer_risk(b))[0]
        return Completion(a, b, value + adjustment, score + adjustment)

    direction = -1 if reverse else 1
    return Extreme(point(at_tail), point(at_score), direction * upper + adjustment, splits, tuple(thresholds))


def paired_bounds(panel: WorldSet, columns: Iterable[tuple[Hashable, PairBand]], weight,
                  *, adjustment=0, split_limit=64) -> PairedBounds:
    """Extrema of A-B for the same labelled, equally weighted scenarios.

    The common weight must be an exact rational. Pass the difference of two
    fixed adjustments ONCE after rounding. No final saturation or floating
    point approximations here. For each integer endpoint, the witness is
    feasible, the outer bound is safe, and zero gap certifies optimality.
    split_limit bounds subdivisions per endpoint, never world rollouts.
    Zero selects just the arithmetic envelope shared with the C++ solver.
    A positive count enables sign partitions and fixed-tail refinements.
    """
    _require(isinstance(panel, WorldSet) and type(adjustment) is int, "missing panel or invalid adjustment")
    _require(type(split_limit) is int and split_limit >= 0, "invalid split limit")
    obj = Objective(weight)
    rows = _ordered(panel, columns)
    _require(all(isinstance(r, PairBand) for r in rows), "untyped bounds")
    left = _endpoint(tuple(r.reverse() for r in rows), obj, adjustment, split_limit, True)
    right = _endpoint(rows, obj, adjustment, split_limit, False)
    return PairedBounds(panel, left, right)
