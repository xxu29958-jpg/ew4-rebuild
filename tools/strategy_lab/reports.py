"""Offline value of a report when settlement identifiers recur in the evidence.

The adapter fixes a common world distribution and certifies the menu of
whole executable programs for each channel. A row contains ONE settlement
identifier per world. The controller, deadlines, authority, joint resources,
adversary response and all cash flows must already be resolved. Neither a
draw index nor an unreceived signal is an observation.

Coordinate i of a completion is the same integer in every occurrence of
identifier i. Fixed outcomes have singleton ranges. Otherwise the admissible
set is an integer box. Under additional constraints use only the outer
bounds, never the attainment witnesses. This module cannot request a new
outcome. It does not estimate how well the controller learns a completion.
"""
from collections import deque
from dataclasses import dataclass
from fractions import Fraction
from math import gcd


@dataclass(frozen=True)
class Evidence:
    weights: tuple[int, ...]
    bounds: tuple[tuple[int, int], ...]

    def __post_init__(self):
        if (type(self.weights) is not tuple or not self.weights or
                not all(type(w) is int and w > 0 for w in self.weights)):
            raise ValueError("positive integer masses required")
        if (type(self.bounds) is not tuple or not self.bounds or
                not all(type(pair) is tuple and len(pair) == 2 and all(type(v) is int for v in pair)
                        and pair[0] <= pair[1] for pair in self.bounds)):
            raise ValueError("invalid settlement intervals")


@dataclass(frozen=True)
class Witness:
    gap: Fraction
    completion: tuple[int, ...]
    before: int
    after: int


@dataclass(frozen=True)
class Work:
    boxes: int
    scores: int
    pairs: int
    # Upper charge for attempted DP updates, including unreachable states.
    cells: int
    # Max predecessor slots for one threshold, not process memory.
    max_slots: int


@dataclass(frozen=True)
class Result:
    status: str
    work: Work
    lower: Fraction | None = None
    upper: Fraction | None = None
    least: Witness | None = None
    greatest: Witness | None = None

    @property
    def sharp(self):
        return self.status == "sharp"


def _trunc(a, b):
    return a // b if a >= 0 else -((-a) // b)


def _score(counts, y, mass, rounded):
    mean = sum(w*v for w, v in zip(counts, y))
    left, tail = mass, 0
    for v, w in sorted((v, w) for v, w in zip(y, counts) if w):
        take = min(left, 4*w)
        tail += take*v
        left -= take
        if not left:
            break
    if not rounded:
        return mean + tail  # units of 1/(2*mass) throughout
    total = _trunc(mean, mass) + _trunc(tail, mass)
    return (total+1)//2 if total >= 0 else -((1-total)//2)


def _pair(m, n, low, high, mass, cuts, active):
    """Max exact score(m)-score(n) on ONE completion, with an attaining box point.

    The first tail is a maximum over thresholds, the negative second tail
    a maximum over integral lower-quarter allocations. At a fixed allocation,
    a coordinate's objective has slopes m-n-r+4m and m-n-r. The signs fix
    an endpoint or the clipped threshold. Hence the optimized value is affine
    between successive bounds and a threshold at a bound suffices.
    """
    best = None
    for k in cuts:
        dp = [0] + [None]*mass
        path = []
        for i in active:
            next_dp = [None]*(mass+1)
            trace = [None]*(mass+1)
            # For each x the transition j -> t adds a constant minus
            # (t-j)*x. A monotone queue gives the best j in [t-4n_i,t].
            choices = (low[i], high[i], max(low[i], min(high[i], k)))
            for x in dict.fromkeys(choices):
                base = (m[i]-n[i])*x - 4*m[i]*max(0, k-x)
                q = deque()
                for t, previous in enumerate(dp):
                    while q and q[0][0] < t-4*n[i]:
                        q.popleft()
                    if previous is not None:
                        v = previous+t*x
                        while q and q[-1][1] < v:
                            q.pop()
                        q.append((t, v))
                    if q:
                        candidate = q[0][1]+base-t*x
                        if next_dp[t] is None or candidate > next_dp[t]:
                            next_dp[t] = candidate
                            trace[t] = q[0][0], x
            path.append(trace)
            dp = next_dp
        value = k*mass+dp[mass]
        if best is None or value > best:
            best = value
            y = list(low)
            t = mass
            for i, step in zip(reversed(active), reversed(path)):
                t, y[i] = step[t]
            if t:
                raise ArithmeticError("tail not funded")
            witness = tuple(y)
    return best, witness


def _compile(rows, weights, ids):
    index = {}
    for k, row in enumerate(rows):
        if (type(row) is not tuple or len(row) != len(weights)
                or not all(type(i) is int and 0 <= i < ids for i in row)):
            raise ValueError("one valid outcome ID per world required")
        hist = [0]*ids
        for w, i in zip(weights, row):
            hist[i] += w
        # Equality here concerns the scoring law only. Keep an original
        # index as the witness. Never substitute a different instruction.
        index.setdefault(tuple(hist), k)
    return index


def assess(panel: Evidence, before, after, *, complete: tuple[bool, bool],
           rounded=False, boxes=1, cells=0, pair_limit=64) -> Result:
    """Bound max(after) minus max(before) over all common completions.

    Default score is half mean plus half mean of the worst quarter by
    mass. With rounded=True both components first truncate toward zero,
    then their average rounds nearest (ties away from zero). No saturation
    or plan-specific adjustments. Include contingent costs before scoring.

    Pass two singletons for the implemented-program difference. For menu
    values, completeness is a separate assertion for each menu. If either
    is missing, use a smaller *explicitly restricted* experiment or abstain.
    Extra box and DP budgets are for offline arithmetic, not simulator calls.
    cells bounds 3*K*N*(W+1) updates per ordered pair, with K bounds,
    N used IDs and reduced mass W. pair_limit caps ordered comparisons
    considered per direction for optional tightening at the root.
    """
    if (not isinstance(panel, Evidence) or type(complete) is not tuple or len(complete) != 2
            or any(type(v) is not bool for v in (*complete, rounded))
            or any(type(b) is not int or b < 0 for b in (boxes, cells, pair_limit)) or not boxes):
        raise ValueError("invalid evidence, mode or budget")
    factor = gcd(*panel.weights)
    weights = tuple(w//factor for w in panel.weights)
    mass = sum(weights)
    scale = 1 if rounded else 2*mass
    low, high = map(tuple, zip(*panel.bounds))
    a, b = [_compile(v, weights, len(low)) for v in (before, after)]
    none = Work(0, 0, 0, 0, 0)
    if not all(complete):
        return Result("uncovered", none)
    if not a or not b:
        why = "both" if not a and not b else "before" if not a else "after"
        return Result(why+"_infeasible", none)
    menu = tuple(dict.fromkeys((*a, *b)))
    relevant = tuple(i for i in range(len(low)) if any(h[i] for h in menu))
    used = scores = pairs = charged = slots = 0
    least = greatest = None

    def evaluate(y):
        nonlocal scores, least, greatest
        scores += len(menu)
        z = {h: _score(h, y, mass, rounded) for h in menu}
        i = max(a, key=z.get)
        j = max(b, key=z.get)
        value = z[j]-z[i]
        if least is None or value < least[0]:
            least = value, y, a[i], b[j]
        if greatest is None or value > greatest[0]:
            greatest = value, y, a[i], b[j]
        return z, z[i], z[j]

    def enclose(lo, hi):
        nonlocal used
        used += 1
        start = evaluate(lo)
        end = start if lo == hi else evaluate(hi)
        l, u = start[2]-end[1], end[2]-start[1]
        if a.keys() <= b.keys():
            l = max(0, l)
        if b.keys() <= a.keys():
            u = min(0, u)
        return l, u, start[0], end[0]

    lower, upper, at_low, at_high = enclose(low, high)
    if (cells and not rounded and lower < upper and len(a)*len(b) <= pair_limit
            and (least[0] > lower or greatest[0] < upper)):
        # Shared IDs must be valued identically in every row. Solve each
        # ordered pair separately. Only the outer bounds can be combined,
        # not the maximizing completions. Re-evaluate both complete menus
        # at each returned witness to get attainable inner bounds.
        def compare(m, n):
            nonlocal charged, slots, pairs
            if m == n:
                return 0
            fallback = at_high[m]-at_low[n]
            active = [i for i in relevant if m[i] or n[i]]
            cuts = sorted({v[i] for v in (low, high) for i in active})
            size = len(active)*(mass+1)
            charge = 3*len(cuts)*size
            if charge > cells-charged:
                return fallback
            charged += charge
            slots = max(slots, size)
            pairs += 1
            value, point = _pair(m, n, low, high, mass, cuts, active)
            z, _, _ = evaluate(point)
            if value != z[m]-z[n] or value > fallback:
                raise ArithmeticError("invalid pair certificate")
            return value
        # For every common completion the same difference is both
        # max_j min_i and min_i max_j of z[j]-z[i].
        upper = min(upper, max(min(compare(j, i) for i in a) for j in b))
        lower = max(lower, -max(min(compare(i, j) for j in b) for i in a))

    # Depth-first branch and bound on integer boxes. A split needs two
    # credits, so a budget stop never drops an uncovered sibling.
    pending = [(low, high, lower, upper)]
    outer_low, outer_high = greatest[0], least[0]
    while pending:
        lo, hi, l, u = pending.pop()
        if l >= least[0] and u <= greatest[0]:
            continue
        if used+2 > boxes:
            outer_low = min(outer_low, l)
            outer_high = max(outer_high, u)
            continue
        pivot = max(relevant, key=lambda i: hi[i]-lo[i])
        if lo[pivot] == hi[pivot]:
            raise ArithmeticError("undetermined fixed box")
        mid = (lo[pivot]+hi[pivot])//2
        for q, r in ((lo, hi[:pivot]+(mid,)+hi[pivot+1:]),
                     (lo[:pivot]+(mid+1,)+lo[pivot+1:], hi)):
            dl, du, _, _ = enclose(q, r)
            pending.append((q, r, max(l, dl), min(u, du)))
    outer_low = min(outer_low, least[0])
    outer_high = max(outer_high, greatest[0])
    if not (lower <= outer_low <= least[0] <= greatest[0] <= outer_high <= upper):
        raise ArithmeticError("inconsistent certificates")
    status = "sharp" if (outer_low, outer_high) == (least[0], greatest[0]) else "bounded"

    def witness(p):
        return Witness(Fraction(p[0], scale), *p[1:])

    cost = Work(used, scores, pairs, charged, slots)
    return Result(status, cost, Fraction(outer_low, scale), Fraction(outer_high, scale),
                  witness(least), witness(greatest))
