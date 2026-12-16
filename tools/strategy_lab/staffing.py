"""A finite joint reference for assignments too coupled for single-task prices.

Each bid is one already priced alternative of one worker. Distinct ways of
doing the same work use the same worker and job keys. A setup (a contract,
not a recurring payment) is charged once across all selected users. Amounts
are nonnegative, simultaneous claims on balances net of prior commitments.
Commit a named pair outside the problem. To require a job without freezing
its worker use required. An empty result is impossible only after closure.

This solver is for the current, authorized menu. For incomplete information
compile choices at the proper histories, e.g. with contingent. Neither a
partial result nor the optimizers of a one-stage model are legal-action
filters for a longer horizon.
"""
from dataclasses import dataclass
from typing import Hashable


@dataclass(frozen=True)
class Setup:
    key: Hashable
    fee: int
    use: tuple[int, ...]


@dataclass(frozen=True)
class Bid:
    key: Hashable
    worker: Hashable
    job: Hashable
    value: int  # incremental net value apart from setup fees
    use: tuple[int, ...]
    setups: tuple[Hashable, ...] = ()


@dataclass(frozen=True)
class Result:
    lower: int | None
    upper: int | None
    witnesses: tuple[tuple[Hashable, ...], ...]
    closed: bool
    expansions: int

    @property
    def status(self):
        if self.lower is None:
            return "infeasible" if self.closed else "unresolved"
        if self.closed:
            return "optimal"
        return "value" if self.upper == self.lower else "feasible"


def _check(ok):
    if not ok:
        raise ValueError("invalid assignment input")


def _key(k):
    _check(k is not None and k != "")
    try:
        hash(k)
    except TypeError as e:
        raise ValueError("unstable identity") from e


def allocate(bids, capacity, *, setups=(), required=(), limit=96):
    """Branch by worker. Each expansion tries one alternative or an idle.

    On interruption every unvisited sibling is covered by its parent's
    optimistic value. An upper bound equal to the incumbent proves the
    value, but may still hide ties. An unbounded run is exponential.
    """
    _check(limit is None or type(limit) is int and limit >= 0)

    def vector(a):
        _check(type(a) is tuple and len(a) == len(capacity) and all(type(v) is int and v >= 0 for v in a))

    _check(type(capacity) is tuple)
    vector(capacity)
    fees, groups, keys = {}, {}, set()
    for s in setups:
        _check(isinstance(s, Setup))
        _key(s.key)
        vector(s.use)
        _check(s.key not in fees and type(s.fee) is int and s.fee >= 0)
        fees[s.key] = s
    need = set()
    for j in required:
        _key(j)
        need.add(j)
    for b in bids:
        _check(isinstance(b, Bid))
        for name in (b.key, b.worker, b.job):
            _key(name)
        vector(b.use)
        _check(type(b.value) is int and type(b.setups) is tuple and b.key not in keys)
        for k in b.setups:
            _key(k)
            _check(k in fees)
        _check(len(set(b.setups)) == len(b.setups))
        keys.add(b.key)
        groups.setdefault(b.worker, []).append(b)

    menus = []
    for group in groups.values():
        menu = [*group, None]
        menu.sort(key=lambda b: -b.value if b is not None else 0)
        menus.append(menu)
    suffix = [0] * (len(menus)+1)
    for i in reversed(range(len(menus))):
        first = menus[i][0]
        suffix[i] = suffix[i+1] + (first.value if first else 0)
    if not need <= {b.job for group in groups.values() for b in group} or len(need) > len(menus):
        return Result(None, None, (), True, 0)

    # No call stack depth limit. An index in the current menu lets us
    # bound *all* its untried entries by the first remaining one.
    best = pending = None
    solutions = []
    spent = 0
    stack = [(0, 0, (), frozenset(), frozenset(), capacity, 0)]
    while stack:
        i, p, chosen, used, paid, funds, net = stack.pop()
        if len(need-used) > len(menus)-i:
            continue
        if i == len(menus):
            if best is None or net > best:
                best, solutions = net, []
            if net == best:
                solutions.append(chosen)
            continue
        if p == len(menus[i]):
            continue
        b = menus[i][p]
        upper = net + (b.value if b else 0) + suffix[i+1]
        if best is not None and upper < best:
            continue
        if spent == limit:
            pending = upper if pending is None else max(pending, upper)
            continue
        stack.append((i, p+1, chosen, used, paid, funds, net))
        spent += 1
        if b is None:
            stack.append((i+1, 0, chosen, used, paid, funds, net))
        elif b.job not in used:
            cost = list(b.use)
            result = net + b.value
            for k in b.setups:
                if k not in paid:
                    result -= fees[k].fee
                    for j, x in enumerate(fees[k].use):
                        cost[j] += x
            after = tuple(x-y for x, y in zip(funds, cost))
            if all(x >= 0 for x in after):
                stack.append((i+1, 0, (*chosen, b.key), used | {b.job}, paid.union(b.setups), after, result))

    closed = pending is None or best is not None and pending < best
    return Result(best, best if closed else pending, tuple(solutions), closed, spent)
