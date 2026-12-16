"""Small hand-computable cases for authorized decoding and fixed messages."""
from dataclasses import replace
from fractions import Fraction as Q
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.channels import Delivery, Demand, audit, common_optimum, minimum_signals
from strategy_lab.contingent import Choice, Column, Hold, Preference, Problem, Trace
from strategy_lab.continuation import Objective, WorldSet


def check(ok):
    if not ok:
        raise AssertionError("handoff test failed")


def reject(function):
    try:
        function()
    except ValueError:
        return
    raise AssertionError("malformed handoff accepted")


def slot(h, a):
    return Choice("worker", h, a)


def world(rows, name="root", capacity=(), risk=Preference(Q(1, 2), Q(1, 2))):
    panel = WorldSet("depot", "team", "morning", tuple(row.world for row in rows))
    return Problem(panel, name, tuple(rows), capacity, risk)


def collapse(p, **options):
    seen = dict.fromkeys(c.slot for col in p.columns for t in col.traces for c in t.choices)
    channel = tuple(Delivery(k, h, "same") for k, h in seen)
    options.setdefault("max_joins", None)
    return audit(p, channel, **options)


def carry():
    # Irreversible cost 2, regardless of exercise. A common reservation
    # is needed once and alternatives use the same resource after learning.
    hold = Hold("truck", "vehicles", 1)
    choice = Choice("dispatch", "before", "reserve")
    pair = world((Column("use", 1, (Trace((choice,), 4-2, (hold,)),), True),
                  Column("idle", 1, (Trace((choice,), -2, (hold,)),), True)),
                 capacity=(("vehicles", 1),))
    order = (Choice("dispatch", "same", "reserve"),)
    fixed = collapse(pair, decoder=order, max_joins=0)
    check(fixed.deployed.lower == fixed.comparison.restricted.lower == -1)
    check(fixed.program_probes == 2 and fixed.comparison.joins == 0)
    none = collapse(replace(pair, capacity=(("vehicles", 0),)), decoder=order)
    check(none.deployed.status == none.comparison.opened.status == "infeasible")
    # Individually affordable options but no simultaneous reservation.
    other = replace(hold, contract="second")
    one = world((pair.columns[0],), "one", pair.capacity)
    two = world((Column("use", 1, (Trace((choice,), 1, (other,)),), True),), "two", pair.capacity)
    items = (collapse(one), collapse(two))
    check(common_optimum(items, max_attempts=None).status == "witness")
    check(common_optimum(items, max_attempts=1, shared=pair.capacity).status == "unknown")
    check(common_optimum(items, max_attempts=None, shared=pair.capacity).status == "incompatible")
    same = (collapse(one), collapse(replace(one, first="other")))
    check(common_optimum(same, max_attempts=None, shared=pair.capacity).reservations == frozenset({hold}))


def causal():
    # 2 equally probable signals. A fixed wait is optimal after compression.
    p = world(tuple(Column(i, 1, tuple(Trace((slot(i, a),), reward)
                                        for a, reward in enumerate(row)), True)
                    for i, row in enumerate(((8, -2, 2), (-2, 8, 2)))))
    v = collapse(p, decoder=(slot("same", 0),))
    check(v.representation == (6, 6) and v.comparison.restricted.lower == 2)
    check(v.deployed.lower == Q(1, 2) and v.implementation == (Q(3, 2),)*2)
    check(v.comparison.opened.lower > 4 > v.comparison.restricted.upper)
    # Explicit occurrence keys in a richer history; forgetful program
    # cannot alternate actions using an unobservable visit number.
    twice = world((Column(0, 1, (Trace((slot("a", 1), slot("b", 2)), 4),), True),))
    check(collapse(twice).comparison.restricted.status == "infeasible")
    hidden = replace(twice, columns=(replace(twice.columns[0], closed=False, unseen=0),))
    x = collapse(hidden, decoder=(slot("same", 2),))
    check(x.deployed.status == "unresolved" and x.deployed.upper == 0 and x.implementation is None)
    # Incomplete menu, exact deployed outcome and a possible unobserved tie.
    partial = world((Column(0, 1, (Trace((slot(0, 1),), 9),), False, 9),))
    r = collapse(partial, decoder=(slot("same", 1),))
    check(r.deployed.lower == 9 and r.comparison.restricted.status == "value")
    check(r.implementation == (0, 0))
    # Stronger ex ante information is optional. Reoptimizing the tail after
    # H is observed changes the preference and can reverse the ranking.
    risk = p.objective
    check(risk.score((0, 20, 2), (2, 1, 1)) == Q(11, 4) > risk.score((0, 10, 10), (2, 1, 1)))
    check(risk.score((20, 2), (1, 1)) == Q(13, 2) < risk.score((10, 10), (1, 1)))
    for total, expect in ((32, 20), (40, 22)):
        table = ((16, 0), (16, 56), (total, 16), (total, 72))
        state = world(tuple(Column(i, 1, tuple(Trace((slot(i//2, a),), val)
                                              for a, val in enumerate(row)), True)
                            for i, row in enumerate(table)), risk=Preference(Q(1, 2), Q(1, 4)))
        solution = collapse(state).comparison
        check(solution.opened.lower == 23 and solution.restricted.lower == expect)
    rounded = replace(p, objective=Preference(Q(1, 2), Q(1, 2), Objective(Q(1, 2), -1)))
    check(collapse(rounded, decoder=(slot("same", 0),)).deployed.lower == 0)
    reject(lambda: audit(p, (), max_joins=None))
    reject(lambda: collapse(p, decoder=()))
    reject(lambda: collapse(p, decoder=(slot("same", 1), slot("same", 1))))
    reject(lambda: collapse(p, max_joins=False))


def alternatives():
    # All pairwise intersections are nonempty; the triple is impossible.
    def one(key, actions):
        return collapse(world((Column(0, 1, tuple(Trace((slot(key, a),), 5) for a in actions), True),), key))
    roots = (one("rs", (0, 1)), one("st", (1, 2)), one("rt", (0, 2)))
    for i in range(3):
        check(common_optimum(roots[:i]+roots[i+1:], max_attempts=None).status == "witness")
    check(common_optimum(roots, max_attempts=None).status == "incompatible")
    check(common_optimum(roots, max_attempts=0).status == "unknown")
    reject(lambda: common_optimum(roots+roots[:1], max_attempts=None))
    # Equal physical history labels at different actors convey no information.
    p = world((Column(1, 1, (Trace((slot(1, 0), Choice("driver", 1, 1)), 6),), True),))
    check(collapse(p).comparison.restricted.lower == 6)


def signals():
    def cycle(n):
        return tuple(Demand((v+d) % n, "operator", v, d) for v in range(n) for d in (0, 1))
    triangle = cycle(3)
    answer = minimum_signals(triangle, max_trials=None)
    check(answer.lower == answer.upper == 3 and answer.edges == 3)
    check(minimum_signals(cycle(4), max_trials=0).upper == 2)
    check(minimum_signals(cycle(5), max_trials=0).status == "bounded")
    check(minimum_signals(cycle(5), max_trials=None).lower == 3)
    early = tuple(replace(d, delivered=False) for d in triangle[:2])
    check(minimum_signals(early, max_trials=None).collision == (0, 1))
    loop = (triangle[0], replace(triangle[1], sender=0))
    check(minimum_signals(loop, max_trials=None).status == "impossible")
    check(minimum_signals((triangle[0], triangle[0]), max_trials=0).upper == 1)
    reject(lambda: minimum_signals((), max_trials=0))
    reject(lambda: minimum_signals(triangle, max_trials=-1))


def regrets():
    from itertools import product
    from random import Random
    from strategy_lab.joint_regret import minimax_regret
    # An advantage of four in one plan and two in its rival. The
    # probabilities attached to the two roots have no bearing on regret.
    p = Column("p", 10, (Trace((slot(0, 0),), 6), Trace((slot(0, 1),), 2)), True)
    q = Column("q", 1, (Trace((slot(0, 0),), 1), Trace((slot(0, 1),), 3)), True)
    v = minimax_regret((p, q), max_joins=None)
    check(v.lower == v.upper == 2 and v.programs == (frozenset({slot(0, 0)}),))
    impossible = (replace(p, traces=p.traces[:1]), replace(q, traces=q.traces[1:]))
    check(minimax_regret(impossible, max_joins=None).status == "infeasible")
    reject(lambda: minimax_regret((replace(p, closed=False),), max_joins=None))
    h = Hold("a", "pool", 1)
    x = replace(p, traces=(replace(p.traces[0], holds=(h,)), p.traces[1]))
    y = replace(q, traces=(replace(q.traces[0], holds=(replace(h, contract="b"),)), q.traces[1]))
    check(minimax_regret((x,y), capacity=(("pool", 1),), max_joins=None).lower == 4)
    reject(lambda: minimax_regret((x,y), capacity=(("pool", 0),), max_joins=None))
    rng = Random(40943)
    for _ in range(192):
        tables, inputs = [], []
        for row in range(rng.randrange(1,5)):
            fields = rng.sample(range(4), rng.randrange(1,4))
            scores = {a: Q(rng.randint(-20,20), 3) for a in product(range(2),repeat=len(fields))
                      if not any(a) or rng.randrange(3)}
            tables.append((fields, scores))
            inputs.append(Column(row, rng.randrange(1,4),
                tuple(Trace(tuple(slot(k, v) for k, v in zip(fields, a)), s)
                      for a, s in scores.items()), True))
        brute = []
        for prog in product(range(2), repeat=4):
            gaps = []
            for fields, scores in tables:
                sig = tuple(prog[x] for x in fields)
                if sig not in scores:
                    break
                gaps.append(max(scores.values())-scores[sig])
            else:
                brute.append(max(gaps))
        full = minimax_regret(tuple(inputs), max_joins=None)
        check(full.lower == full.upper == min(brute))
        short = minimax_regret(tuple(inputs), max_joins=rng.randrange(17))
        check(short.lower <= full.lower and (short.upper is None or short.upper >= full.lower))


if __name__ == "__main__":
    carry()
    regrets()
    causal()
    alternatives()
    signals()
    print("Paid handoffs, common decoders and signal timing OK")
