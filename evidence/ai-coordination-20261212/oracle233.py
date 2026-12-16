"""Compare complete contingent policies with an independent full prescription enumerator.

Python 3.10+. With no arguments, use published development problems.
An optional split file contains one group label and one unsigned key per line.
A separate evaluator can look at withheld outcomes, never the search.
"""
from collections import Counter, defaultdict
from fractions import Fraction as Q
from itertools import product
from dataclasses import replace
from pathlib import Path
import json
import random
import sys
import time

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / 'tools'))
from strategy_lab.contingent import (Choice, Column, Hold, Preference, Problem, Restriction, Trace,
                                     grid_bound, net, solve)
from strategy_lab.continuation import Objective, WorldSet

if not __debug__:
    raise RuntimeError("enable assertions")


def full_value(values, mass, alpha, weight, rounded):
    # Independent expansion of integer probabilities. Integrate individual
    # atoms of the sorted response using a common finer probability lattice.
    population = sorted(v for n, v in zip(mass, values) for _ in range(n))
    unit = alpha.denominator
    k = alpha.numerator * len(population)
    mean = Q(sum(population), len(population))
    tail = Q(sum(population[i // unit] for i in range(k)), k)
    if not rounded:
        return (1-weight)*mean + weight*tail
    blended = (1-weight)*int(mean) + weight*int(tail)
    return min(19, max(-17, int(blended + (Q(1, 2) if blended >= 0 else -Q(1, 2))) - 1))


def make(seed):
    rng = random.Random(seed)
    m = rng.choice((2, 3, 4))
    mass = tuple(rng.randint(1, 3) for _ in range(m))
    alpha = rng.choice([Q(1, 4), Q(1, 3), Q(1, 2), Q(1)])
    weight = rng.choice([Q(0), Q(1, 4), Q(1, 2), Q(4, 5), Q(1)])
    mode, budget = rng.randrange(6), rng.randrange(4)
    # Observation, latent service requirement, autonomous counter response,
    # public report timing, deadline and first/last realised payoffs.
    scenarios = [tuple(rng.randrange(2) for _ in range(4)) +
                 (rng.randrange(1, 6), rng.randrange(-14, 15), rng.randrange(-14, 15))
                 for _ in range(m)]
    # Publication of the primary decision and allocation of local permissions.
    report = rng.randrange(2)
    return mass, alpha, weight, mode, budget, scenarios, report


def build(data, first, cap):
    mass, alpha, weight, mode, budget, scenarios, report = data
    scope = WorldSet("initial", "dispatcher", "settle after responses", tuple(range(len(mass))))
    billed = failed = 0
    columns = []
    # One root transition, two dispatcher transfers and four final replies
    # per atom at most. A failed transfer is billed and has no descendants.
    for i, (signal, need, move, public, due, early, late) in enumerate(scenarios):
        routes = []
        closed = False
        if billed < cap:
            billed += 1
            h = signal if first else 0
            for x in (0, 1):
                if billed == cap:
                    break
                billed += 1
                eta = first + x + (move ^ x)
                if eta > due:
                    failed += 1
                    continue
                view = (public if report else 0, x if mode % 2 else 0)
                for y in (0, 1):
                    if billed == cap:
                        break
                    billed += 1
                    if eta + y > due or (mode == 5 and y != need):
                        failed += 1
                        continue
                    total = early*(1-first) - 2*first + late*(1 if y == need else -1) + 3*x - 4*(x != move)
                    holds = ()
                    if x:
                        holds += (Hold(('x', h), 'capacity', 1),)
                    if y:
                        holds += (Hold(('y', view), 'capacity', 1),)
                    routes.append(Trace((Choice("dispatch", h, x), Choice("team", view, y)), total, holds))
                else:
                    continue
                break
            else:
                closed = True
        columns.append(Column(i, mass[i], tuple(routes), closed, None if closed else 31))
    assert 0 <= failed <= billed <= cap <= 96
    restriction = Restriction((("dispatch", (0, 1)),) if mode % 3 != 1 else (),
                              frozenset((Choice("team", (1, 1), 1), Choice("dispatch", 0, 1)))
                              if mode % 3 else frozenset())
    problem = Problem(scope, first, tuple(columns), (("capacity", budget),), Preference(weight, alpha))
    return problem, restriction, billed, failed


def enumerate_all(data, first, rounded):
    # Deliberately do not combine path lists. Bind even unvisited slots,
    # evaluate the full prescription, project to queried commands at the end.
    mass, alpha, weight, mode, budget, scenarios, report = data
    values = {}
    view_slots = tuple(product(range(2 if report else 1), range(2 if mode % 2 else 1)))
    for desk in product((0, 1), repeat=2 if first else 1):
        for actions in product((0, 1), repeat=len(view_slots)):
            answer = dict(zip(view_slots, actions))
            reached, totals = set(), []
            locked = True
            for signal, need, move, public, due, early, late in scenarios:
                h = first*signal
                x = desk[h]
                report_key = (public*report, x*(mode % 2))
                y = answer[report_key]
                added = (1 if move != x else 0)
                if due < first + x + added + y or mode == 5 and y != need:
                    break
                reached.add(("dispatch", h, x))
                reached.add(("team", report_key, y))
                if mode % 3 and ((x and not h) or (y and report_key == (1, 1))):
                    locked = False
                value = (-2 if first else early) + (late if y == need else -late) - 4*added + 3*x
                totals.append(value)
            else:
                if sum(c[2] for c in reached) > budget:
                    continue
                if mode % 3 != 1 and len({a for k, h, a in reached if k == "dispatch"}) > 1:
                    locked = False
                moves = frozenset(reached)
                if moves not in values:
                    values[moves] = full_value(totals, mass, alpha, weight, rounded), locked, tuple(totals)
    return values


def match(solution, truth, full):
    decisions = {frozenset((c.actor, c.history, c.action) for c in w) for w in solution.witnesses}
    assert len(decisions) == len(solution.witnesses) and decisions <= truth.keys()
    if decisions:
        assert all(truth[k][0] == solution.lower for k in decisions)
    else:
        assert solution.lower is None
    if not truth:
        assert solution.status == "infeasible" or not full and solution.status == "unresolved"
        return None
    best = max(v[0] for v in truth.values())
    assert solution.lower is None or solution.lower <= best
    assert solution.upper is None or solution.upper >= best
    if full or solution.complete:
        assert solution.status == "optimal" and solution.upper == solution.lower == best
        assert decisions == {k for k, v in truth.items() if v[0] == best}
    return best


def trial(seed, partial, stats):
    data = make(seed)
    cap = 1 + (seed // 3) % 55 if partial else 96
    bound = (seed // 53) % 33 if partial else None
    plans = []
    for a in (0, 1):
        p, r, paid, failed = build(data, a, cap)
        cap -= paid
        stats.update(paid=paid, failed=failed)
        plans.append((p, r))
    for rounded in (False, True):
        cases, optimum = [], []
        for p, r in plans:
            if rounded:
                obj = Objective(p.objective.weight, -1, -17, 19)
                p = replace(p, objective=replace(p.objective, integer=obj))
            t = time.perf_counter_ns()
            pure = solve(p, r, max_joins=bound)
            stats['integer_ns' if rounded else 'direct_ns'] += time.perf_counter_ns()-t
            stats.update(joins=pure.joins, policies=pure.completed, conflicts=pure.conflicts,
                         frontiers=pure.frontiers)
            stats["integer_ops" if rounded else "direct_ops"] += pure.evaluations
            if bound is not None:
                assert pure.joins <= bound
            if not rounded:
                t = time.perf_counter_ns()
                dual = solve(p, r, max_joins=bound, thresholds=True)
                stats['dual_ns'] += time.perf_counter_ns()-t
                assert (dual.opened, dual.restricted, dual.joins) == (pure.opened, pure.restricted, pure.joins)
                stats["dual_ops"] += dual.evaluations
            truth = enumerate_all(data, p.first, rounded)
            if truth and not rounded and not partial:
                grid = grid_bound([row[2] for row in truth.values()], p.mass, p.objective, (-40, -20, 0, 20, 40))
                best = max(row[0] for row in truth.values())
                assert grid.lower <= best <= grid.upper
                assert best - grid.lower <= p.objective.weight*(1-p.objective.alpha)*20
                stats.update(grid_ops=grid.evaluations, grid_loose=grid.lower < best,
                             grid_over=grid.upper > best)
            base = {k: v for k, v in truth.items() if v[1]}
            x = match(pure.opened, truth, not partial)
            y = match(pure.restricted, base, not partial)
            stats[pure.opened.status] += 1
            stats["integer" if rounded else "continuous"] += 1
            stats["ties"] += len(pure.opened.witnesses) > 1
            if pure.marginal is not None:
                lo, hi = pure.marginal
                assert lo <= x-y and (hi is None or x-y <= hi)
                stats.update(positive=lo > 0, zero=hi == 0, bounded=lo != hi)
                if not partial:
                    assert lo == hi == x-y
            else:
                assert not base or partial
                stats['no_witness'] += 1
            cases.append(pure)
            optimum.append(x)
        delta = net(*cases)
        if delta is not None:
            gain = optimum[0]-optimum[1]
            assert delta[0] <= gain <= delta[1]
            if not partial:
                assert delta == (gain, gain)
            stats.update(earlier=delta[0] > 0, later=delta[1] < 0, equal=delta == (0, 0))


if __name__ == "__main__":

    groups = defaultdict(Counter)
    if len(sys.argv) == 1:
        inputs = [(k, i) for i in range(1000, 1128) for k in ("exact", "interruption")]
    else:
        inputs = [line.split() for line in Path(sys.argv[1]).read_text().splitlines()
                  if line.startswith(("exact ", "interruption "))]
    assert inputs and len(inputs) == len(set(map(tuple, inputs)))
    for case, key in inputs:
        groups[case]["instances"] += 1
        trial(int(key), case == "interruption", groups[case])
    print(json.dumps(groups, sort_keys=True))
