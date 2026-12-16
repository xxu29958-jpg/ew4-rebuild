"""Price the loss of a common policy on an exact finite set of competing roots.

These roots are alternatives, not random outcomes. Each supplied Trace is
one *complete policy at a root*, with its already risk-adjusted scalar value,
all reached decoder slots (including explicit non-actions), and only those
ex ante commitments which must be shared over roots. Within-root legality
and their fees must already be verified by the adapter. A policy cannot
choose fees for a different envelope of contracts using this reduction.
"""
from dataclasses import dataclass, replace
from fractions import Fraction as Q

from .contingent import Column, Preference, Problem, Restriction, solve
from .continuation import WorldSet


@dataclass(frozen=True)
class Regret:
    lower: Q | None
    upper: Q | None
    status: str
    programs: tuple
    standalone: tuple
    joins: int
    evaluated: int


def minimax_regret(roots: tuple[Column, ...], *, max_joins: int | None, capacity: tuple = ()) -> Regret:
    """Minimize max_i(best_i - implemented_i) without awarding a flexibility bonus.

    Require certified closed, nonempty, individually feasible menus. For
    partial menus use value bounds from a separate audit; silently maximizing
    over the reported subset would change the benchmark. Interrupted joining
    returns certified bounds on the loss, not a claim about unvisited policies.
    """
    if type(roots) is not tuple or not roots or any(
            not isinstance(c, Column) or not c.closed or not c.traces for c in roots):
        raise ValueError("need complete nonempty menus")
    family = tuple(c.world for c in roots)
    scope = WorldSet("policy-values", "receivers", "worst-regret", family)
    maxima = tuple(max(t.total for t in c.traces) for c in roots)
    # The minimum of equally weighted numbers is their worst 1/n tail.
    # This encoding has no ex ante probability interpretation across roots.
    cols = tuple(Column(c.world, 1, tuple(replace(t, total=t.total-best) for t in c.traces), True)
                 for c, best in zip(roots, maxima))
    problem = Problem(scope, "common", cols, capacity, Preference(1, Q(1, len(cols))))
    for c in roots:
        for t in c.traces:
            balance = dict(capacity)
            for h in t.holds:
                balance[h.account] -= h.units
                if balance[h.account] < 0:
                    raise ValueError("unaffordable standalone reference")
    result = solve(problem, Restriction(), max_joins=max_joins)
    best = result.opened
    lower = -best.upper if best.upper is not None else None
    upper = -best.lower if best.lower is not None else None
    return Regret(lower, upper, best.status, best.witnesses, maxima, result.joins, result.evaluations)
