"""Joint finite prescriptions compiled from paid, deterministic trajectories.

A column is an exogenous atom, *not* an observation. A slot is an actor
and its complete authorized information history (including past decisions).
Only a controlled actor may contribute a choice. Autonomous responses,
deadlines and within-world payments are part of the adapter's trajectory.
The adapter must record every queried slot, including a no-op, ensure the
same key iff histories are indistinguishable, and certify unique replay
under every completion of the unqueried slots. These facts cannot be
inferred from observed payoffs.

Cross-world restrictions here are conjunctions of nonnegative, identified
reservations, forbidden choices and equal-action requirements. A receipt in
two mutually exclusive worlds reserves a common contract once. Alternative
realized expenses are NOT ex ante reservations. Other couplings must be
compiled into explicit prior choices or verified outside this interface.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from typing import Hashable

from .continuation import Objective, WorldSet


def _need(ok, reason):
    if not ok:
        raise ValueError(reason)


def _number(x):
    return type(x) in (int, Q)


def _id(x):
    _need(x is not None and x != "", "missing identity")
    try:
        hash(x)
    except TypeError as e:
        raise ValueError("unhashable identity") from e


@dataclass(frozen=True)
class Choice:
    actor: Hashable
    history: Hashable
    action: Hashable

    def __post_init__(self):
        for field in (self.actor, self.history, self.action):
            _id(field)

    @property
    def slot(self):
        return self.actor, self.history


@dataclass(frozen=True)
class Hold:
    contract: Hashable
    account: Hashable
    units: int

    def __post_init__(self):
        _id(self.contract)
        _id(self.account)
        _need(type(self.units) is int and self.units > 0, "positive reservation required")


@dataclass(frozen=True)
class Trace:
    choices: tuple[Choice, ...]
    total: int | Q
    holds: tuple[Hold, ...] = ()

    def __post_init__(self):
        _need(type(self.choices) is tuple and all(isinstance(c, Choice) for c in self.choices)
              and type(self.holds) is tuple and all(isinstance(h, Hold) for h in self.holds)
              and _number(self.total), "invalid trajectory")
        _need(len({c.slot for c in self.choices}) == len(self.choices), "repeated decision within one history")
        _need(len({h.contract for h in self.holds}) == len(self.holds), "repeated reservation within one path")


@dataclass(frozen=True)
class Column:
    world: Hashable
    mass: int
    traces: tuple[Trace, ...]
    closed: bool = False
    # Bound on any unreported terminal total, including costs and delay.
    unseen: int | Q | None = None

    def __post_init__(self):
        _id(self.world)
        _need(type(self.mass) is int and self.mass > 0 and type(self.closed) is bool
              and type(self.traces) is tuple and all(isinstance(t, Trace) for t in self.traces)
              and (self.unseen is None or (not self.closed and _number(self.unseen))), "bad support")
        # Distinct deterministic paths for one atom must disagree on a
        # decision queried by both. e.g. omitting an explicit pass can make
        # a shorter receipt silently compatible with its replacement.
        prior = []
        for trace in dict.fromkeys(self.traces):
            here = {c.slot: c.action for c in trace.choices}
            for other in prior:
                _need(any(h in other and other[h] != a for h, a in here.items()), "ambiguous replay")
            prior.append(here)


@dataclass(frozen=True)
class Preference:
    weight: Q = Q(1, 4)
    alpha: Q = Q(1, 4)
    integer: Objective | None = None

    def __post_init__(self):
        _need(_number(self.weight) and _number(self.alpha) and 0 <= self.weight <= 1 and 0 < self.alpha <= 1,
              "need exact risk parameters")
        _need(self.integer is None or (isinstance(self.integer, Objective) and self.integer.weight == self.weight),
              "inconsistent integer objective")

    def score(self, values, mass):
        _support(values, mass)
        n = sum(mass)
        mean = Q(sum(v * m for v, m in zip(values, mass)), n)
        left = n * self.alpha.numerator
        tail = 0
        for v, m in sorted(zip(values, mass)):
            take = min(left, m * self.alpha.denominator)
            tail += v * take
            left -= take
            if not left:
                break
        tail = Q(tail, n * self.alpha.numerator)
        if self.integer is None:
            return mean + self.weight * (tail - mean)
        return self.integer.apply(int(mean), int(tail))[1]

    def at(self, values, mass, eta):
        """Linearized utility at a *common root* threshold."""
        _support(values, mass)
        _need(self.integer is None and _number(eta), "continuous utility required")
        linear = sum(m * v for v, m in zip(values, mass))
        short = sum(m * max(0, eta - v) for v, m in zip(values, mass))
        return ((1 - self.weight) * Q(linear, sum(mass))
                + self.weight * (eta - Q(short, sum(mass)) / self.alpha))


def _support(values, mass):
    _need(len(values) == len(mass) > 0 and all(_number(t) for t in values)
          and all(type(p) is int and p > 0 for p in mass), "unmatched joint support")


@dataclass(frozen=True)
class Problem:
    scope: WorldSet
    first: Hashable
    columns: tuple[Column, ...]
    capacity: tuple[tuple[Hashable, int], ...] = ()
    objective: Preference = Preference()

    def __post_init__(self):
        _id(self.first)
        _need(isinstance(self.scope, WorldSet) and type(self.columns) is tuple
              and all(isinstance(c, Column) for c in self.columns)
              and tuple(c.world for c in self.columns) == self.scope.worlds, "unaligned support")
        _need(isinstance(self.objective, Preference) and type(self.capacity) is tuple
              and all(type(row) is tuple and len(row) == 2 for row in self.capacity), "bad contract")
        for k, n in self.capacity:
            _id(k)
            _need(type(n) is int and n >= 0, "bad capacity")
        limits = dict(self.capacity)
        _need(len(limits) == len(self.capacity), "repeated capacity")
        bills = {}
        for c in self.columns:
            for t in c.traces:
                for h in t.holds:
                    _need(h.account in limits and bills.setdefault(h.contract, h) == h, "inconsistent contract")

    @property
    def mass(self):
        return tuple(c.mass for c in self.columns)


@dataclass(frozen=True)
class Restriction:
    # A class ties the actions of one actor across named information histories.
    # The action keys must mean the same thing at every member of the class.
    classes: tuple[tuple[Hashable, tuple], ...] = ()
    forbidden: frozenset[Choice] = frozenset()

    def aliases(self):
        _need(type(self.forbidden) is frozenset and all(isinstance(c, Choice) for c in self.forbidden)
              and type(self.classes) is tuple, "invalid restriction")
        out = {}
        for k, row in enumerate(self.classes):
            _need(type(row) is tuple and len(row) == 2 and type(row[1]) is tuple and row[1], "bad class")
            actor, histories = row
            _id(actor)
            for h in histories:
                _id(h)
                _need((actor, h) not in out, "ambiguous information class")
                out[actor, h] = k
        return out


@dataclass(frozen=True)
class Optima:
    # None at the lower endpoint means no witness. None at the upper
    # endpoint means unbounded/unknown unless infeasibility is certified.
    lower: Q | int | None
    upper: Q | int | None
    witnesses: tuple[frozenset[Choice], ...]
    complete: bool

    @property
    def status(self):
        if self.lower is None:
            return "infeasible" if self.complete else "unresolved"
        if self.complete:
            return "optimal"
        return "value" if self.lower == self.upper else "feasible"


@dataclass(frozen=True)
class Comparison:
    problem: Problem
    restriction: Restriction
    opened: Optima
    restricted: Optima
    joins: int
    completed: int
    conflicts: int
    frontiers: int
    duplicates: int
    evaluations: int

    @property
    def marginal(self):
        """Enclose V(open) - V(restricted) under the SAME first action.

        A positive lower bound needs an open witness and restricted coverage.
        A finite upper bound needs a restricted witness and open coverage.
        With no restricted witness we do not even assert the contrast exists.
        """
        p, r = self.opened, self.restricted
        if r.lower is None:
            return None
        if not self.restriction.forbidden and not self.restriction.classes:
            return 0, 0
        low = 0 if r.upper is None else max(0, p.lower - r.upper)
        return low, None if p.upper is None else p.upper - r.lower


class _Best:
    def __init__(self):
        self.best, self.unfinished, self.ceiling = None, False, None
        self.winners = []

    def admit(self, score, witness):
        if self.best is None or score > self.best:
            self.best, self.winners = score, []
        if score == self.best:
            self.winners.append(witness)

    def pending(self, bound):
        if not self.unfinished:
            self.ceiling = bound
        elif self.ceiling is not None:
            self.ceiling = None if bound is None else max(bound, self.ceiling)
        self.unfinished = True

    def result(self):
        lo, hi = self.best, self.ceiling
        closed = not self.unfinished or (lo is not None and hi is not None and hi < lo)
        upper = lo if closed else hi
        return Optima(lo, upper, tuple(self.winners), closed)


def solve(problem: Problem, restriction: Restriction, *, max_joins: int | None,
          thresholds: bool = False) -> Comparison:
    """Join paid histories without requesting transitions.

    max_joins limits attempted partial extensions, not rule actions. None
    explicitly requests exhaustive search. The threshold variant uses the
    continuous dual evaluated at the terminal knots of each pure policy.
    Outcomes with no observation are represented by an open column. An
    empty *closed* column instead certifies joint infeasibility.
    """
    _need(isinstance(problem, Problem) and isinstance(restriction, Restriction)
          and (max_joins is None or type(max_joins) is int and max_joins >= 0), "bad input or cap")
    risk, mass = problem.objective, problem.mass
    _need(type(thresholds) is bool and (not thresholds or risk.integer is None), "bad scoring method")
    alias = restriction.aliases()
    tables = [tuple(dict.fromkeys(c.traces)) for c in problem.columns]
    duplicates = sum(len(c.traces) - len(t) for c, t in zip(problem.columns, tables))
    order = sorted(range(len(tables)), key=lambda j: len(tables[j]))
    joins = completed = conflicts = frontiers = evaluations = 0
    opened, restricted = _Best(), _Best()

    def score(values):
        nonlocal evaluations
        if thresholds:
            knots = set(values)
            evaluations += len(knots)
            return max(risk.at(values, mass, eta) for eta in knots)
        evaluations += 1
        return risk.score(values, mass)

    def pending(value, eligible):
        nonlocal frontiers
        frontiers += 1
        opened.pending(value)
        if eligible:
            restricted.pending(value)

    def result():
        return Comparison(problem, restriction, opened.result(), restricted.result(), joins,
                          completed, conflicts, frontiers, duplicates, evaluations)

    if any(c.closed and not rows for c, rows in zip(problem.columns, tables)):
        return result()
    maxima = [max((t.total for t in rows), default=None) for rows in tables]
    unseen = {i: c.unseen for i, c in enumerate(problem.columns) if not c.closed}
    if unseen:
        if any(v is None for v in unseen.values()):
            pending(None, True)
        else:
            # At least one atom must use an unreported row. Requiring
            # ALL atoms to do so would fail to cover mixed completions.
            high = [max(v, unseen.get(i, v)) if v is not None else unseen[i] for i, v in enumerate(maxima)]
            for i, cap in unseen.items():
                pending(score(high[:i] + [cap] + high[i+1:]), True)
    if any(v is None for v in maxima):
        return result()

    def extend(t, decisions, used, remaining, labels):
        choices = decisions.copy()
        joint = None if labels is None else labels.copy()
        for c in t.choices:
            if choices.setdefault(c.slot, c.action) != c.action:
                return None
            if joint is not None:
                key = alias.get(c.slot)
                if c in restriction.forbidden or key is not None and joint.setdefault(key, c.action) != c.action:
                    joint = None
        balance = remaining.copy()
        for hold in t.holds:
            if hold.contract not in used:
                balance[hold.account] -= hold.units
                if balance[hold.account] < 0:
                    return None
        return choices, used.union(h.contract for h in t.holds), balance, joint

    # One stack frame per atom. Never discard sibling bounds when stopped.
    stack = [(0, {}, frozenset(), dict(problem.capacity), {}, maxima)]
    while stack:
        pos, decisions, used, remaining, labels, values = stack.pop()
        depth = len(stack)
        if depth == len(order):
            completed += 1
            value = score(values)
            witness = frozenset(Choice(*slot, action) for slot, action in decisions.items())
            opened.admit(value, witness)
            if labels is not None:
                restricted.admit(value, witness)
            continue
        atom = order[depth]
        rows = tables[atom]
        if pos == len(rows):
            continue
        if joins == max_joins:
            cap = values.copy()
            cap[atom] = max(t.total for t in rows[pos:])
            pending(score(cap), labels is not None)
            continue
        stack.append((pos + 1, decisions, used, remaining, labels, values))
        joins += 1
        t = rows[pos]
        state = extend(t, decisions, used, remaining, labels)
        if state is None:
            conflicts += 1
            continue
        after = values.copy()
        after[atom] = t.total
        stack.append((0, *state, after))
    return result()


@dataclass(frozen=True)
class Grid:
    lower: Q
    upper: Q
    profile: tuple[Q, ...]
    evaluations: int


def grid_bound(vectors, mass, risk: Preference, knots) -> Grid:
    """Bound the best continuous score of the **supplied** joint policies.

    Incomplete or illegal vectors cannot be repaired here. The knots must
    cover the support. Re-evaluating threshold utility is arithmetic, not a
    further sample. Optimizing a different threshold for each observation
    would instead alter the root preference.
    """
    _need(isinstance(risk, Preference) and risk.integer is None and type(knots) is tuple
          and knots and all(_number(t) for t in knots)
          and all(a < b for a, b in zip(knots, knots[1:])), "invalid grid")
    best = None
    n = 0
    for values in vectors:
        _support(values, mass)
        _need(knots[0] <= min(values) and max(values) <= knots[-1], "support beyond grid")
        line = tuple(risk.at(values, mass, eta) for eta in knots)
        best = line if best is None else tuple(map(max, line, best))
        n += len(knots)
    _need(best is not None, "no policy witness")
    lo = hi = max(best)
    for a, b, left, right in zip(best, best[1:], knots, knots[1:]):
        # Intersection of the two endpoint cones. A supremum over
        # policies need not be concave in the root threshold.
        hi = max(hi, (1-risk.alpha)*a + risk.alpha*b + risk.weight*(1-risk.alpha)*(right-left))
    return Grid(lo, hi, best, n)


def net(left: Comparison, right: Comparison):
    """Bounds for the total advantage of *different* first actions.

    The two menus can have different resources, information and responses.
    The ex ante same actor, exogenous atoms, response protocol, valuation
    time, objective and terminal units are essential. Neither marginal
    premium may be added again.
    """
    a, b = left.problem, right.problem
    _need(a.scope == b.scope and a.mass == b.mass and a.objective == b.objective
          and a.first != b.first, "unmatched or repeated first action")
    x, y = left.opened, right.opened
    if x.lower is None or y.lower is None:
        return None
    return (None if y.upper is None else x.lower - y.upper,
            None if x.upper is None else x.upper - y.lower)
