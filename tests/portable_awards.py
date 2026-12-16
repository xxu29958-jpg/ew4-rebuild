"""Repeated evidence, mutually exclusive settlements and common risk."""
from fractions import Fraction as Q
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.awards import Attempt, Scenario, joint_bounds, rights
from strategy_lab.common_mass import Atom, compare
from strategy_lab.contingent import Preference
from strategy_lab.continuation import Objective


def check(ok):
    if not ok:
        raise AssertionError("one settlement, one conditional law")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid input accepted")


half = Q(1, 2)
utility = Preference(half, half)


def delivery(*plans, cash=0):
    return Scenario("one day", 1, cash, plans)


# Two routes can deliver ONE parcel. The second report about a route is
# neither a new trial nor a new parcel. Two distinct letters are different.
x, y, z = [Attempt("A", carrier, 10, half) for carrier in range(3)]
w = Attempt("B", 2, 10, half)
check(joint_bounds([delivery(x, x)]).values(utility) == (Q(5, 2),)*2)
check(joint_bounds([delivery(x, y)]).values(utility) == (Q(5, 2), 10))
check(joint_bounds([delivery(x, w)]).values(utility) == (5, 10))
check(joint_bounds([delivery(cash=-7)]).values(utility) == (-7, -7))
reject(lambda: rights(delivery(z, w)))
reject(lambda: rights(delivery(x, Attempt("A", 0, 9, half))))
reject(lambda: joint_bounds([delivery(x), delivery(y)]))
reject(lambda: Attempt("A", 0, -10, half))
reject(lambda: Attempt("A", 0, 10, .5))
urgent = Attempt("A", "fast", 8, Q(3, 4))
late = Attempt("A", "slow", 3, Q(3, 4))
bounds = rights(delivery(late, urgent))["A"]
check(bounds.low.mean == 6 and bounds.high.mean == Q(27, 4))
check(bounds.high.arcs[-1].start == Q(3, 4) and bounds.high.arcs[-1].length == Q(3, 4))
# A market closure changes the cash and may disable both routes.
mixed = joint_bounds([delivery(x, y), Scenario("closed", 1, -4, ())])
check(mixed.values(utility) == (Q(-7, 4), Q(-1, 2)))
check(mixed.values(Preference(half, half, Objective(half))) == (-2, -1))

# Three orders of two each cannot produce the deterministic mean three.
triple = joint_bounds([delivery(*(Attempt(k, k, 2, half) for k in range(3)))])
check(not triple.high_witnessed and triple.values(utility) == (Q(3, 2), 3))
atoms = [Atom(i, 2*i.bit_count(), 0) for i in range(8)]
moments = [({i: 1 for i in range(8) if i & (1 << j)}, half) for j in range(3)]


def run(points, equations=(), pref=utility, limit=1000, full=True, size=None):
    return compare(points, equations, preference=pref, complete_support=full, budget=limit, size=size)


actual = run(atoms, moments)
check(actual.bounds == (Q(3, 2), Q(5, 2)))
check(run(atoms, moments, size=2).bounds == actual.bounds)
check(run(atoms, moments, limit=1).status == "unresolved")
# Correlations forced by a common permit or by mutual exclusion.
together = [Atom(0, 0, 0), Atom(3, 10, 0)]
either = [Atom(1, 10, 0), Atom(2, 10, 0)]
check(run(together, [({3: 1}, half)]).bounds == (Q(5, 2),)*2)
check(run(either, [({1: 1}, half)]).bounds == (10, 10))
check(run(together, [({3: 1}, half)], size=3).status == "incompatible")
check(run(together, [({3: 1}, half)], full=False).bounds is None)
check(run(together, [({3: 1}, 0), ({3: 1}, 1)]).status == "incompatible")
check(run(together, [({3: 1}, 2)]).status == "incompatible")
reject(lambda: run(together, [({1: 1}, 0)]))
reject(lambda: run(together, [({3: .5}, 0)]))
reject(lambda: run(together, [({3: 1}, .5)]))
reject(lambda: run([*together, *together]))
reject(lambda: run(together, size=0))
reject(lambda: run(together, pref=Preference(half, half, Objective(half))))

# The best relative score can occur strictly inside the original edge.
pairs = [Atom(0, 0, 0), Atom(1, 20, 10), Atom(2, 0, 10)]
fixed = [({2: 1}, half)]
tail = Preference(half)
best = run(pairs, fixed, tail)
check(best.bounds == (-5, Q(-5, 4)) and best.status == "strict preference")
check(dict(best.largest.mass) == {0: Q(1, 4), 1: Q(1, 4), 2: half})
check(run(pairs[::-1], fixed*2, tail).bounds == best.bounds)
check(run([Atom(a.key, a.second, a.first) for a in pairs], fixed, tail).bounds == (Q(5, 4), 5))
check(run(pairs, fixed, tail, size=6).bounds == (-5, Q(-5, 3)))
check(run(pairs, fixed, tail, limit=best.checks-1).bounds is None)
check(run(pairs, fixed, tail, limit=best.checks).bounds == best.bounds)
isolated = [Atom("only", 0, -8)]
check(run(isolated, size=10**30, limit=1).bounds == (8, 8))
check(run(isolated, limit=0).status == "unresolved")
# Whole-score rounding breaks translation invariance.
r = Preference(half, half, Objective(half))
check(run([Atom(0, 1, 0), Atom(1, 0, -1)], [({0: 1}, half)], r, size=2).bounds == (1, 1))
check(run([Atom(0, 4, 4), Atom(1, -2, -2)]).bounds == (0, 0))

# One prefix is insufficient when two different tails enter the subtrahend.
# Fixed first mass 2/3. The remaining simplex has two free dimensions.
def spectral(v, counts):
    sample = sorted(x for x, n in zip(v, counts) for _ in range(n))
    return (Q(sum(sample), 9) + sample[0] + Q(sum(sample[:2]), 2)) / 3


def gap(n1, n2):
    q = (6, n1, n2, 3-n1-n2)
    return spectral((0, 1, 19, 25), q) - spectral((9, 0, 2, 4), q)


corner = max(gap(i, j) for i in range(4) for j in range(4-i) if not i*j*(3-i-j))
check(gap(1, 1) > corner)
