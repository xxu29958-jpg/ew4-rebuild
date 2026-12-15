"""A diagnostic bound for one ordered pass over unknown positive demands.

For known arity n every cap must leave at least three per future job, the
last cap spends from the entire residual, and an early finish refunds the
difference. Loss is maximum shortfall from the offline integer water level,
clipped per job. This does not predict search quality or model adaptive trees.
"""
from dataclasses import dataclass
from functools import lru_cache


def _validate(count, budget):
    if (type(count) is not int or type(budget) is not int or
            not 1 <= count <= 8 or not 3 * count <= budget <= 96):
        raise ValueError("outside verified one-pass domain")


def _required(bounds, remaining, budget, gap):
    # Solve q + sum(min(q, x) for x in bounds) + remaining <= budget.
    # The new job is long and all future jobs need just one node each.
    pool = budget - remaining
    active = len(bounds) + 1
    for small in sorted(bounds):
        if small * active > pool:
            break
        pool -= small
        active -= 1
    return max(3, pool // active - gap)


def _sufficient(count, budget, gap):
    # From the empty prefix, the decreasing path of exact completions at
    # the required capacities majorizes all paid prefixes. This shortcut
    # need not hold when starting from an arbitrary intermediate prefix.
    exact = []
    residual = budget
    for future in reversed(range(count)):
        cap = _required(exact, future, budget, gap)
        if cap > residual - 3 * future:
            return False
        exact.append(cap)
        residual -= cap
    return True


@lru_cache(maxsize=668, typed=True)
def _solve(count, budget):
    low, high = -1, budget
    while high - low > 1:
        gap = (low + high) // 2
        if _sufficient(count, budget, gap):
            high = gap
        else:
            low = gap
    return high


def minimax_gap(count: int, budget: int) -> int:
    """Exact worst-case gap for a deterministic, online, no-revisit pass."""
    _validate(count, budget)
    return _solve(count, budget)


@dataclass(frozen=True)
class PassResult:
    caps: tuple[int, ...]
    paid: tuple[int, ...]
    water_level: int
    gap: int
    finished: int


def simulate(demands, budget: int, *, policy="paid") -> PassResult:
    """Compare paid-only caps, certified incomplete lower bounds and equal shares.

    The simulator supplies one hidden demand only after the corresponding cap
    is fixed. The offline water level is computed after the entire pass.
    """
    work = tuple(demands)
    count = len(work)
    gap = minimax_gap(count, budget)
    if policy not in ("paid", "certified", "equal"):
        raise ValueError("unknown one-pass policy")
    if any(type(x) is not int or not 1 <= x <= budget + 1 for x in work):
        raise ValueError("expected positive integer demand at most budget + 1")
    bounds, caps, paid = [], [], []
    residual = budget
    for i in range(count):
        future = count - 1 - i
        if not future:
            cap = residual
        elif policy == "equal":
            cap = residual // (1 + future)
        else:
            cap = _required(bounds, future, budget, gap)
        if not 3 <= cap <= residual - 3 * future:
            raise ArithmeticError("invalid one-pass allocation")
        charge = min(work[i], cap)
        caps.append(cap)
        paid.append(charge)
        residual -= charge
        bounds.append(charge + int(policy == "certified" and work[i] > cap))
    lo, hi = 0, budget + 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if sum(min(mid, x) for x in work) <= budget:
            lo = mid
        else:
            hi = mid
    shortfall = max(max(0, min(lo, x) - p) for x, p in zip(work, paid))
    if policy != "equal" and shortfall > gap:
        raise ArithmeticError("one-pass guarantee violated")
    return PassResult(tuple(caps), tuple(paid), lo, shortfall, sum(x == p for x, p in zip(work, paid)))
