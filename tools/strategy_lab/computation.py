"""Small finite-information benchmark, independent of either game's rule kernel.

Hypotheses describe uncertainty about the *already scored* utility of complete
actions. Average across hypotheses, do not reapply a risk functional to this
mixture. Tasks may be dependent but must be passive, one-shot observations.
Represent a fresh random draw by a fresh task in the joint law. Charge and
completion are observable. The state space can grow exponentially.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from functools import lru_cache
from typing import Hashable

from .continuation import WorldSet, _exact, _ordered, _require


@dataclass(frozen=True)
class Reading:
    ticks: int
    signal: Hashable

    def __post_init__(self):
        _require(type(self.ticks) is int and self.ticks > 0, "nonpositive or inexact cost")
        hash(self.signal)


@dataclass(frozen=True)
class Probe:
    key: Hashable
    panel: WorldSet
    readings: tuple[tuple[Hashable, Reading], ...]
    requires: tuple[Hashable, ...] = ()


@dataclass(frozen=True)
class Plan:
    first: Hashable | None  # None means stop.
    net: Q
    expected_ticks: Q
    peak_ticks: int


@dataclass(frozen=True)
class Quote:
    task: Hashable
    information: Q       # One observation then stop, before price.
    expected_ticks: Q    # Just this observation.
    optimal_net: Q       # Start here then plan adaptively, including all fees.


@dataclass(frozen=True)
class Audit:
    panel: WorldSet
    incumbent: Q
    perfect: Q
    quotes: tuple[Quote, ...]
    optimal: Plan
    ratio: Plan
    rolling_two: Plan
    tied: tuple[Hashable | None, ...]
    states: int

    @property
    def loss(self):
        """Expected regret of stopping, relative to full information for free."""
        return self.perfect - self.incumbent


def audit_computations(panel: WorldSet, masses, values, tasks, budget: int, *,
                       price=0, allow_timeout=False) -> Audit:
    """Compare adaptive planning to two local rules under the same hard cap.

    masses are (hypothesis, positive mass), values are (action, sequence of
    (hypothesis, utility)). Use integers or Fractions. Task prerequisites must
    precede the task. Without timeout, every still possible cost must fit. With
    timeout, a late result consumes the rest and only discloses lateness.

    Select the highest net objective then lowest expected spend, with stop
    first and stable task order. 'tied' preserves *all* optimal first steps
    before tie breaking. Ratio picks positive one-step net gain per expected
    tick, stable on ties. Rolling two acts on a two-observation horizon and
    recalculates at each step. Neither rule sees unrevealed observations.
    """
    _require(isinstance(panel, WorldSet) and type(budget) is int and budget >= 0
             and type(allow_timeout) is bool and _exact(price) and price >= 0, "invalid protocol")
    weights = _ordered(panel, masses)
    _require(all(_exact(p) and p > 0 for p in weights), "bad mass")
    total = sum(weights)
    rows = tuple((key, _ordered(panel, pairs)) for key, pairs in values)
    _require(rows and len({key for key, _ in rows}) == len(rows)
             and all(key is not None and all(_exact(x) for x in row) for key, row in rows),
             "missing, duplicate or inexact action")
    tasks = tuple(tasks)
    indices, inputs = {}, []
    for task in tasks:
        _require(isinstance(task, Probe) and task.panel == panel
                 and task.key is not None and task.key not in indices, "unmatched or duplicate task")
        need = task.requires
        _require(type(need) is tuple and len(set(need)) == len(need)
                 and all(key in indices for key in need), "invalid prerequisite")
        readings = _ordered(panel, task.readings)
        _require(all(isinstance(x, Reading) for x in readings), "missing reading")
        inputs.append((sum(indices[key] for key in need), readings))
        indices[task.key] = 1 << len(indices)

    # Keep unnormalized sums throughout: receipt groups are disjoint subsets
    # of a shared joint law. No independence or extra effective samples.
    ids = tuple(range(len(weights)))
    columns = tuple(tuple(weights[i] * x[i] for _, x in rows) for i in ids)

    @lru_cache(None)
    def stop_at(support):
        return max(map(sum, zip(*(columns[i] for i in support), strict=True)))

    def prefer(a, b):
        return (a.net, -a.expected_ticks) > (b.net, -b.expected_ticks)

    @lru_cache(None)
    def solve(support, credit, done):
        stop = Plan(None, stop_at(support), 0, 0)
        best = greedy = rolling = one = two = stop
        ties = [None]
        rate = 0
        quotes = []
        if credit:
            for k, (need, readings) in enumerate(inputs):
                bit = 1 << k
                if done & bit or need & ~done:
                    continue
                if not allow_timeout and any(readings[i].ticks > credit for i in support):
                    continue
                key = tasks[k].key
                groups = {}
                spent = 0
                for i in support:
                    r = readings[i]
                    event = (r.ticks, True, r.signal) if r.ticks <= credit else (credit, False, None)
                    groups.setdefault(event, []).append(i)
                    spent += weights[i] * event[0]
                children = [(event[0], solve(tuple(group), credit - event[0], done | bit))
                            for event, group in groups.items()]

                def follow(strategy):
                    branches = [(ticks, plans[strategy]) for ticks, plans in children]
                    return Plan(key, sum(p.net for _, p in branches) - price * spent,
                                spent + sum(p.expected_ticks for _, p in branches),
                                max(t + p.peak_ticks for t, p in branches))

                complete = follow("optimal")
                immediate = follow("stop")
                gross = immediate.net + price * spent - stop.net
                if not done:
                    quotes.append(Quote(key, Q(gross, total), Q(spent, total), Q(complete.net, total)))
                if complete.net > best.net:
                    ties.clear()
                if complete.net >= best.net:
                    ties.append(key)
                if prefer(complete, best):
                    best = complete
                if prefer(immediate, one):
                    one = immediate
                if immediate.net - stop.net > rate * spent:
                    rate = Q(immediate.net - stop.net, spent)
                    greedy = follow("ratio")
                horizon = follow("one")
                if prefer(horizon, two):
                    two = horizon
                    rolling = follow("rolling")
        return dict(optimal=best, ratio=greedy, rolling=rolling, one=one, stop=stop,
                    quotes=tuple(quotes), ties=tuple(ties))

    try:
        root = solve(ids, budget, 0)

        def mean(plan):
            return Plan(plan.first, Q(plan.net, total), Q(plan.expected_ticks, total), plan.peak_ticks)

        return Audit(panel, Q(root["stop"].net, total), Q(sum(map(max, columns)), total),
                     root["quotes"], mean(root["optimal"]), mean(root["ratio"]),
                     mean(root["rolling"]), root["ties"], solve.cache_info().currsize)
    finally:
        solve.cache_clear()
        stop_at.cache_clear()
