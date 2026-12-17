"""Offline channel value, shared receipts, exact partial identification."""
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from strategy_lab.reports import Evidence, assess  # noqa: E402
if not __debug__:
    raise RuntimeError("assertions required")

def check(e, before, after, **kwargs):
    return assess(e, before, after, complete=(True, True), **kwargs)


def oracle(e, row, x, native):
    # Quarter weights are made explicit rather than optimizing a threshold.
    atoms = sorted(v for w, i in zip(e.weights, row) for v in (x[i],)*(4*w))
    q = len(atoms)//4
    a, b = Q(sum(atoms), len(atoms)), Q(sum(atoms[:q]), q)
    if native:
        score = Q(int(a)+int(b), 2)
        return int(score + (Q(1, 2) if score >= 0 else -Q(1, 2)))
    return (a+b)/2


def brute(e, old, new, native=False):
    def score(rows, x):
        return max(oracle(e, row, x, native) for row in rows)
    v = [score(new, x)-score(old, x) for x in product(*(range(u, v+1) for u, v in e.bounds))]
    return min(v), max(v)


def verify():
    e = Evidence((1, 1, 1, 1), ((3, 3), (0, 2), (6, 6), (0, 0), (12, 12)))
    old = [(0,)*4, (1, 2, 2, 2)]
    new = old+[(1, 3, 4, 4)]
    exact = check(e, old, new, boxes=5)
    assert exact.sharp and (exact.lower, exact.upper) == (0, Q(1, 8))
    assert exact.greatest.completion[1] == 1
    fixed = check(e, old, new, rounded=True, boxes=5)
    assert fixed.sharp and fixed.lower == fixed.upper == 0
    partial = check(e, old, new)
    assert not partial.sharp and partial.upper >= exact.upper
    # Individual pair extremes need not be compatible for a whole menu.
    tighter = check(e, old, new, cells=20000)
    assert tighter.upper == Q(1, 4) > exact.upper
    x = Evidence((2, 3), ((-10**90, 10**92), (2, 3)))
    cube = [(0, 1)]
    equal = check(x, cube, cube+cube)
    assert equal.sharp and equal.lower == equal.upper == 0
    two = check(x, cube, [(1, 0)], cells=1000)
    assert two.sharp and two.lower < 0 < two.upper
    assert check(x, [], []).status == "both_infeasible"
    assert check(x, [], cube).status == "before_infeasible"
    assert check(x, cube, []).status == "after_infeasible"
    assert assess(x, [], cube, complete=(False, True)).status == "uncovered"
    # Privately refinable reports do not force their users to improve.
    game = Evidence((1, 1), ((4, 4), (9, 9), (-5, -5)))
    keep = [(0, 0)]
    optional = keep+[(1, 1), (2, 2)]
    assert check(game, keep, optional).lower == 5
    assert check(game, keep, [optional[-1]]).upper == -9
    for call in (lambda: Evidence((True,), ((0, 1),)),
                 lambda: Evidence((1,), ((0, -1),)),
                 lambda: check(x, [(0, 5)], cube),
                 lambda: check(x, [(1,)], cube),
                 lambda: check(x, cube, cube, boxes=0),
                 lambda: check(x, cube, cube, cells=True)):
        try:
            call()
        except ValueError:
            continue
        raise AssertionError("invalid input accepted")

    rng = random.Random(674831)
    for i in range(140):
        n = rng.randrange(1, 6)
        m = rng.randrange(1, 5)
        bounds = tuple((a, a+rng.randrange(3)) for a in rng.choices(range(-7, 8), k=m))
        e = Evidence(tuple(rng.choices(range(1, 5), k=n)), bounds)
        rows = [tuple(rng.choices(range(m), k=n)) for _ in range(4)]
        single = check(e, rows[:1], rows[1:2], cells=50000)
        assert single.sharp and (single.lower, single.upper) == brute(e, rows[:1], rows[1:2])
        native = bool(i%2)
        actual = check(e, rows[:2], rows[1:], rounded=native, boxes=200, cells=30000)
        assert actual.sharp and (actual.lower, actual.upper) == brute(e, rows[:2], rows[1:], native)
        for w in (actual.least, actual.greatest):
            assert w.gap == (oracle(e, rows[1+w.after], w.completion, native)
                             - oracle(e, rows[w.before], w.completion, native))
        bounded = check(e, rows[:2], rows[1:], rounded=native, boxes=3, cells=200)
        assert bounded.lower <= actual.lower <= bounded.least.gap <= bounded.greatest.gap <= actual.upper <= bounded.upper
        assert bounded.work.cells <= 200 and bounded.work.boxes <= 3


if __name__ == "__main__":
    verify()
    print("verified shared settlements, partial bounds, integer and exact report comparisons")
