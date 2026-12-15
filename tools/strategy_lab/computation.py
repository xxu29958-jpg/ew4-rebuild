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
    # Optional contractual reservation. Return unused credit after the read.
    reserve: int | None = None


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


def _prepare(panel, values, tasks, budget, allow_timeout):
    _require(isinstance(panel, WorldSet) and type(budget) is int and budget >= 0
             and type(allow_timeout) is bool, "invalid protocol")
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
        reserve = task.reserve
        _require(reserve is None or (type(reserve) is int and
                 all(x.ticks <= reserve for x in readings)), "invalid reservation")
        inputs.append((sum(indices[key] for key in need), readings, reserve))
        indices[task.key] = 1 << len(indices)
    return rows, tasks, inputs


def _options(inputs, support, credit, done, allow_timeout):
    for k, (need, readings, reserve) in enumerate(inputs):
        if done & (1 << k) or need & ~done:
            continue
        if reserve is not None and reserve > credit:
            continue
        if not allow_timeout and any(readings[i].ticks > credit for i in support):
            continue
        groups = {}
        for i in support:
            r = readings[i]
            event = (r.ticks, True, r.signal) if r.ticks <= credit else (credit, False, None)
            groups.setdefault(event, []).append(i)
        yield k, tuple((event, tuple(group)) for event, group in groups.items())


@dataclass(frozen=True)
class Certificate:
    first: Hashable | None
    peak_ticks: int
    required_ticks: int  # Includes a possible reservation in excess of spend.


@dataclass(frozen=True)
class WorstCase:
    # best_fixed and fixed_loss apply before buying any more information.
    best_fixed: Hashable
    fixed_loss: Q
    loss: Q
    first: Hashable | None
    proof: Certificate | None
    states: int


def audit_certainty(panel: WorldSet, values, tasks, budget: int, *,
                    allow_timeout=False, panel_choice=None) -> WorstCase:
    """Two separate questions on a small finite set of possible completions.

    'loss' minimizes the maximum remaining score loss under the hard cap.
    Equal losses prefer stopping, then task order. 'proof' independently
    minimizes the credit needed to establish the actual winner (including
    input order for ties) on every path at this cap. None means impossible.

    With free stopping any fixed action is allowed. Bind panel_choice for
    an actual adjudication rule. It returns a key for the last complete
    panel given a tuple of (task, spent, finished, visible_signal) records
    in purchase order. In this mode a proof must also select the winner.
    Use a pure rule with no access to hidden results. A declared reserve
    is mandatory even with timeouts enabled. Only actual spend is charged.
    """
    rows, tasks, probes = _prepare(panel, values, tasks, budget, allow_timeout)
    columns = tuple(zip(*(v for _, v in rows), strict=True))
    winners = [v.index(max(v)) for v in columns]
    losses = [tuple(max(v) - x for x in v) for v in columns]

    @lru_cache(None)
    def solve(support, credit, done, history):
        worst = tuple(map(max, zip(*(losses[i] for i in support), strict=True)))
        if panel_choice is None:
            fixed = worst.index(min(worst))
        else:
            selected = panel_choice(history)
            fixed = next((i for i, (key, _) in enumerate(rows) if key == selected), None)
            _require(fixed is not None, "unknown panel choice")
        if all(winners[i] == fixed for i in support):
            return fixed, worst[fixed], 0, None, Certificate(None, 0, 0)
        best, first, proof = worst[fixed], None, None
        if credit:
            for k, parts in _options(probes, support, credit, done, allow_timeout):
                task = tasks[k]
                children = []
                for event, ids in parts:
                    cost = event[0]
                    observations = history if panel_choice is None else history + ((task.key, *event),)
                    children.append((cost, solve(ids, credit - cost, done | (1 << k), observations)))
                residual = max(child[2] for _, child in children)
                if residual < best:
                    best, first = residual, tasks[k].key
                if all(child[4] is not None for _, child in children):
                    peak = max(cost + child[4].peak_ticks for cost, child in children)
                    required = max(task.reserve or 0, max(
                        cost + child[4].required_ticks for cost, child in children))
                    if proof is None or required < proof.required_ticks:
                        proof = Certificate(task.key, peak, required)
        return fixed, worst[fixed], best, first, proof

    try:
        fixed, stop, loss, first, proof = solve(tuple(range(len(columns))), budget, 0, ())
        return WorstCase(rows[fixed][0], Q(stop), Q(loss), first, proof, solve.cache_info().currsize)
    finally:
        solve.cache_clear()


def audit_computations(panel: WorldSet, masses, values, tasks, budget: int, *,
                       price=0, allow_timeout=False) -> Audit:
    """Compare adaptive planning to two local rules under the same hard cap.

    masses are (hypothesis, positive mass), values are (action, sequence of
    (hypothesis, utility)). Use integers or Fractions. Task prerequisites must
    precede the task. Without timeout, every still possible cost must fit. With
    timeout, a late result consumes the rest and only discloses lateness.
    Explicit task reservations must fit at start under either option.

    Select the highest net objective then lowest expected spend, with stop
    first and stable task order. 'tied' preserves *all* optimal first steps
    before tie breaking. Ratio picks positive one-step net gain per expected
    tick, stable on ties. Rolling two acts on a two-observation horizon and
    recalculates at each step. Neither rule sees unrevealed observations.
    """
    rows, tasks, inputs = _prepare(panel, values, tasks, budget, allow_timeout)
    _require(_exact(price) and price >= 0, "invalid price")
    weights = _ordered(panel, masses)
    _require(all(_exact(p) and p > 0 for p in weights), "bad mass")
    total = sum(weights)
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
            for k, parts in _options(inputs, support, credit, done, allow_timeout):
                key = tasks[k].key
                spent = sum(event[0] * sum(weights[i] for i in group) for event, group in parts)
                children = [(event[0], solve(group, credit - event[0], done | (1 << k)))
                            for event, group in parts]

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
