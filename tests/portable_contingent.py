"""Counterexamples for joint prescriptions, incomplete evidence and root risk."""
from dataclasses import replace
from fractions import Fraction as Q
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.contingent import (Choice, Column, Hold, Preference, Problem, Restriction, Trace,
                                     grid_bound, net, solve)
from strategy_lab.continuation import Objective, Segment, WorldSet


def check(ok):
    if not ok:
        raise AssertionError("joint prescription invariant")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid input accepted")


def problem(matrix, signals, risk=Preference(), first="defer"):
    scope = WorldSet("initial", "public", "fixed", tuple(range(len(matrix))))
    return Problem(scope, first, tuple(
        Column(i, 1, tuple(Trace((Choice("agent", h, k),), x) for k, x in enumerate(row)), True)
        for i, (h, row) in enumerate(zip(signals, matrix, strict=True))), objective=risk)


def exact(p, r=Restriction()):
    q = solve(p, r, max_joins=None)
    if p.objective.integer is None:
        dual = solve(p, r, max_joins=None, thresholds=True)
        check((q.opened, q.restricted) == (dual.opened, dual.restricted))
    return q


def agency():
    match = ((6, -4), (-4, 6))
    risk = Preference(Q(4, 5), Q(1, 2))
    blind = exact(problem(match, (0, 0), risk, "advance"))
    capped = Restriction((("agent", (0, 1)),))
    observed = exact(problem(((5, -5), (-5, 5)), (0, 1), risk), capped)
    check(blind.opened.lower == -3 and len(blind.opened.witnesses) == 2)
    check(observed.marginal == (9, 9) and net(observed, blind) == (8, 8))
    reject(lambda: net(observed, observed))
    reject(lambda: net(observed, exact(problem(match, (0, 0), first="other"))))
    # Consuming an option can be optimal. The autonomous reaction to a
    # visible commitment belongs to the root with that commitment.
    commit = exact(problem(((7,), (7,)), (0, 0), risk, "commit"))
    check(net(commit, observed) == (2, 2))
    # Aliases carry no premium. They do keep their own instruction identities.
    clones = exact(problem(((3,)*20,), (0,)), Restriction(
        forbidden=frozenset(Choice("agent", 0, k) for k in range(1, 20))))
    check(len(clones.opened.witnesses) == 20 and clones.marginal == (0, 0))
    # Two complementary signals. Either one alone leaves an unbiased bit.
    parity = tuple((6, 0) if a == b else (0, 6) for a in (0, 1) for b in (0, 1))
    scores = [exact(problem(parity, signals, Preference(0))).opened.lower for signals in
              ((0, 0, 0, 0), (0, 0, 1, 1), (0, 1, 0, 1), (0, 1, 2, 3))]
    check(scores == [3, 3, 3, 6])
    # Only the dispatcher observes the destination. The carrier can
    # condition on an actual message, never on the dispatcher's signal.
    def channel(sent):
        scope = WorldSet("start", "owner", "protocol", (0, 1))
        return Problem(scope, "choose", tuple(Column(s, 1, tuple(
            Trace((Choice("desk", s, "send" if sent else "silent"),
                   Choice("carrier", s if sent else "none", act)), int(act == s))
            for act in (0, 1)), True) for s in (0, 1)), objective=Preference(0))
    check(exact(channel(False)).opened.lower == Q(1, 2) and exact(channel(True)).opened.lower == 1)


def resources():
    scope = WorldSet("market", "owner", "two slots", ("north", "south"))
    def routes(world, slot, receipt):
        return Column(world, 1, (
            Trace((Choice("carrier", slot, "idle"),), 0),
            Trace((Choice("carrier", slot, "serve"),), 10, (Hold(receipt, "van", 1),))), True)
    p = Problem(scope, "open", (routes("north", 0, "A"), routes("south", 1, "B")),
                (("van", 1),), Preference(0))
    # Two different contracts cannot reserve the same slot in advance.
    bound = Restriction((("carrier", (0, 1)),))
    a = exact(p, bound)
    check(a.marginal == (5, 5) and len(a.opened.witnesses) == 2 and a.restricted.lower == 0)
    # Both paths refer to a single prepaid service.
    b = exact(replace(p, columns=(p.columns[0], routes("south", 1, "A"))), bound)
    check(b.opened.lower == 10 and b.marginal == (0, 0))
    no_idle = Restriction(bound.classes, frozenset((Choice("carrier", 1, "idle"),)))
    c = exact(p, no_idle)
    check(c.restricted.status == "infeasible" and c.marginal is None)
    reject(lambda: Hold("A", "van", -1))
    reject(lambda: replace(p, capacity=()))
    reject(lambda: replace(p, columns=p.columns[::-1]))
    reject(lambda: Restriction((("agent", (1, 1)),)).aliases())
    reject(lambda: Trace((Choice("A", 0, 1), Choice("A", 0, 2)), 1))
    reject(lambda: Column(0, 1, (Trace((), 5), Trace((Choice("A", 0, 2),), 3))))
    reject(lambda: Column(0, 1, (Trace((), 5), Trace((), 7))))


def uncertainty():
    # Comparing just the best known free and locked policies overstates
    # the value of the option. A legal but unexamined action is worth 10.
    p = problem(((5, 1, 10),), (0,))
    r = Restriction(forbidden=frozenset((Choice("agent", 0, 0),)))
    q = solve(p, r, max_joins=2)
    check(q.marginal == (0, 9) and q.opened.lower - q.restricted.lower == 4)
    check(exact(p, r).marginal == (0, 0))
    row = p.columns[0]
    incomplete = replace(row, traces=row.traces[:2], closed=False)
    q = exact(replace(p, columns=(incomplete,)), r)
    check(q.marginal == (0, None) and q.opened.status == "feasible")
    cheap = replace(incomplete, unseen=-1)
    check(exact(replace(p, columns=(cheap,)), r).marginal == (4, 4))
    check(solve(p, r, max_joins=0).opened.status == "unresolved")
    check(exact(replace(p, columns=(replace(row, traces=()),))).opened.status == "infeasible")
    check(exact(replace(p, columns=(replace(incomplete, traces=()),))).opened.status == "unresolved")
    check(exact(replace(p, columns=(replace(row, traces=row.traces*3),))).duplicates == 6)
    check(solve(problem(((7, 7),), (0,)), r, max_joins=1).opened.status == "value")
    # Exactly one new atom may be needed. Demanding that both use their
    # new path would incorrectly bound the optimum by 5.
    two = problem(((10, 0), (0, 10)), (0, 1), Preference(0))
    partial = replace(two, columns=tuple(replace(c, traces=c.traces[:1], closed=False, unseen=c.traces[1].total)
                                          for c in two.columns))
    check(exact(partial).opened.upper == exact(two).opened.lower == 10)


def valuation():
    r = Preference(Q(4, 5))
    # In the high branch a local tail comparison prefers a safe 10.
    # At the root the entire bad quarter comes from the other branch.
    check(r.score((10, 10), (1, 1)) > r.score((6, 20), (1, 1)))
    p = problem(((0,), (0,), (10, 6), (10, 20)), ("low", "low", "high", "high"), r)
    cut = Restriction(forbidden=frozenset((Choice("agent", "high", 1),)))
    check(exact(p, cut).marginal == (Q(3, 10),)*2)
    check(Preference(1, Q(1, 2)).score((0, 1, 1), (1, 1, 1)) == Q(1, 3))
    money = Segment(-1, Q(1, 2)).then(Segment(6, Q(1, 3)))
    check(money.value(12) == 4)
    p = problem(((0, 0), (1, 0)), (0, 0), Preference(Q(1, 2), Q(1, 2)))
    check(exact(p).opened.lower == Q(1, 4))
    rounded = replace(p, objective=replace(p.objective, integer=Objective(Q(1, 2))))
    check(len(exact(rounded).opened.witnesses) == 2)
    reject(lambda: solve(rounded, cut, max_joins=None, thresholds=True))
    grid = grid_bound(((0, 2),), (1, 1), p.objective, (0, 2))
    check(grid.lower == Q(1, 2) and grid.upper == 1)
    reject(lambda: grid_bound(((0, 2),), (1, 1), p.objective, (0, 1)))


if __name__ == "__main__":
    agency()
    resources()
    uncertainty()
    valuation()
    print("OK joint prescriptions, authorized signals, coverage, reservations, risk and integer ties")
