"""Exact clustered counterexamples and independent finite oracles."""
from fractions import Fraction as Q
from itertools import product
from math import comb
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from strategy_lab.monitoring import (  # noqa: E402
    Interval as I, compare, envelope, fresh, radius, regressions, reliability, share,
)

alpha = Q(1, 20)


def rejects(f):
    try:
        f()
    except ValueError:
        return
    raise AssertionError("invalid observation accepted")


def cases():
    fresh([1, 2], [3], [4])
    rejects(lambda: fresh([1], [2, 1]))
    rejects(lambda: fresh([], [1]))
    assert sum(share(alpha, i, 7)*7 for i in range(1, 101)) == alpha*Q(100, 101)
    reps = [sum(comb(10, k) for k in range(11) if abs(Q(k, 10)-Q(1, 2)) > radius(n, alpha))
            for n in (10, 100)]
    assert reps == [2, 352]
    roles = {"early": Q(2, 3), "late": Q(1, 3)}
    pair = lambda rows: compare([0], roles, rows, I(0, 1), alpha)
    q = pair([(0, "early", 1, None), (0, "late", None, 1)])
    assert q.change.empirical == I(Q(-1, 3), Q(2, 3))
    assert q.paired == q.neither == 0 and q.current_only == Q(2, 3)
    assert pair([]).change.empirical == I(-1, 1)
    assert compare([], roles, [], I(-1, 1), alpha).change.population == I(-2, 2)
    rejects(lambda: pair([(0, "late", 0, 0)]*2))
    rejects(lambda: pair([(0, "early", 2, 1)]))
    rejects(lambda: pair([(0, "alien", 1, 0)]))
    rejects(lambda: pair([(0, "late", True, 1)]))

    half = Q(1, 2)
    events = [(0, 0, half, half, 1), (0, 1, half, half, 1), (1, 0, half, half, 0)]
    def report(data):
        return reliability([0, 1], data, [0, half, 1], alpha)
    empty, mixed = report(events)
    assert empty.prediction is None and empty.outcome.population == I(0, 1)
    assert mixed.outcome.empirical == I(Q(2, 3), Q(2, 3)) and mixed.exposure == Q(3, 2)
    assert mixed.signed_error.empirical == I(Q(1, 6), Q(1, 6))
    # Coarse calibration can cancel perfectly despite a better decision
    # conditional on the visible group and action-dependent outcomes.
    _, balanced = report(events[1:])
    assert balanced.signed_error.empirical.absolute() == I(0, 0)
    assert balanced.brier.empirical == I(Q(1, 4), Q(1, 4))
    assert sum(y for *_, y in events[1:]) == 1  # always guess 1 scores 1/2
    assert all((k == 0) == y for k, _, _, _, y in events[1:])  # history scores 1
    # Only action 0 has ever been taken. Both worlds explain the
    # balanced receipts and give opposite optima after intervention.
    history = [y for *_, y in events[1:]]
    worlds = [((history[0], alt), (history[1], alt)) for alt in (0, 1)]
    assert all([r[0] for r in model] == history for model in worlds)
    assert [max(range(2), key=lambda j: sum(r[j] for r in model)) for model in worlds] == [0, 1]
    # Duplicating identical errors into a second role changes no interval.
    observed = [(0, 0, 1, 0), (1, 0, 0, 1)]
    cloned = [(k, j, a, b) for k, _, a, b in observed for j in range(2)]
    assert compare([0, 1], {0: 1}, observed, I(0, 1), alpha) == compare(
        [0, 1], {0: half, 1: half}, cloned, I(0, 1), alpha)
    # Endogenous bin shares can reverse gains within both bins.
    def served(high, a, b):
        return high*a+(1-high)*b
    assert served(Q(1, 10), Q(9, 10), Q(2, 10))-served(Q(9, 10), Q(8, 10), Q(1, 10)) == Q(-46, 100)
    # Pooling across a policy update can hide cumulative deterioration.
    curve = [Q(i, 100) for i in (70, 68, 66, 64)]
    assert max(a-b for a, b in zip(curve, curve[1:])) < Q(3, 100) < curve[0]-curve[-1]
    # Deeper extrapolation from a misspecified opponent. The second
    # action leads to a committed subproblem with no new root choice.
    gamma = Q(4, 5)
    committed = Q(3, 4)*(1-gamma)/(1-Q(3, 4)*gamma)
    wrong = 1-gamma + gamma*(1-gamma+gamma*committed)
    assert committed == Q(3, 8) < half < wrong == Q(3, 5)
    assert Q(3, 4)*(1-gamma + gamma*half) < half  # re-choice changes the continuation
    _, lost = report([events[0], (0, 1, half, half, None)])
    assert lost.signed_error.empirical.absolute() == I(0, half)
    assert lost.brier.empirical == balanced.brier.empirical
    _, last = report([(0, 0, 1, 1, 1)])
    assert last.outcome.empirical.low == 1 and last.brier.empirical.high == 0
    rejects(lambda: report(events+events))
    rejects(lambda: report(events+[(0, 3, half, half, None)]))
    rejects(lambda: report([(2, 0, 1, half, 0)]))
    rejects(lambda: report([(0, 0, 1, half, -1)]))
    rejects(lambda: report([(0, 0, 1, 0.5, 1)]))
    p = (I(Q(2, 5), Q(3, 5)),)*2
    # Label shift preserves both allowed coarse masses but breaks the
    # conditional effects assumed by a pure reweighting calculation.
    def effects(freq):
        a = 3*freq/(2+freq)
        b = 2*freq/(3-freq)
        return tuple(I(2*v-1, 2*v-1) for v in (a, b))
    e0, e1 = effects(Q(4, 5)), effects(Q(1, 5))
    assert envelope(e0, p, [0, 0], I(-1, 1)).change.low > 0
    assert envelope(e1, p, [0, 0], I(-1, 1)).change.high < 0
    assert envelope(e0, p, [None, None], I(-1, 1)).change == I(-1, 1)
    tv = [(i.low-j.low)/2 for i, j in zip(e0, e1)]
    assert envelope(e0, p, tv, I(-1, 1)).change.low <= Q(-3, 5)
    rejects(lambda: envelope(e0, [I(0, 0)]*2, [0, 0], I(-1, 1)))
    rejects(lambda: envelope(e0, p, [1], I(-1, 1)))
    # Static gain is reversed when a rival changes its own response.
    old = Q(6, 10)
    payoff = lambda x: Q(9, 10)*x + Q(2, 10)*(1-x)
    assert payoff(Q(8, 10)) > old > payoff(Q(1, 10))
    assert payoff(Q(8, 10))-payoff(Q(1, 10)) == Q(49, 100)
    # Fixed-stake restart mixture. A crossing is counted even after recovery.
    n = 10
    results = [regressions(range(n), enumerate(xs), half, alpha)
               for xs in product((-1, 1), repeat=n)]
    assert sum(s.end for s in results) == len(results)
    assert 0 < sum(s.first is not None for s in results) <= alpha*len(results)
    assert regressions(range(24), enumerate([1]*16+[-1]*8), half, alpha).first is not None
    rejects(lambda: regressions([0, 1], [(1, 0), (0, 0)], half, alpha))
    rejects(lambda: regressions([0], [], half, alpha))


def oracle(seed):
    rng = random.Random(seed)
    n = rng.randrange(2, 5)
    scale = 5
    def simplex(x):
        return [k for k in product(*(range(low, high+1) for low, high in x)) if sum(k) == scale]
    centre = [0]*n
    for _ in range(scale):
        centre[rng.randrange(n)] += 1
    box = [(rng.randrange(t+1), rng.randrange(t, scale+1)) for t in centre]
    masses = [I(Q(lo, scale), Q(hi, scale)) for lo, hi in box]
    bounds, points, variation = [], [], []
    for _ in range(n):
        a, b = sorted(rng.randrange(-5, 6) for _ in range(2))
        t = rng.randrange(6)
        bounds.append(I(Q(a, scale), Q(b, scale)))
        variation.append(Q(t, 2*scale) if t < 5 else None)
        points.append((max(-5, a-t), min(5, b+t)) if t < 5 else (-5, 5))
    result = envelope(bounds, masses, variation, I(-1, 1))
    weights = simplex(box)
    values = [sum(a*b for a, b in zip(p, v)) for p in weights for v in product(*points)]
    assert result.change == I(Q(min(values), scale**2), Q(max(values), scale**2))
    for side, w in enumerate((result.pessimistic, result.optimistic)):
        assert tuple(v*scale for v in w) in weights
        assert sum(v*point[side]/scale for v, point in zip(w, points)) == (result.change.low, result.change.high)[side]

    ev, paired = [], []
    for i in range(2):
        for j in range(2):
            p = Q(rng.randrange(5), 4)
            ev.append((i, j, Q(j+1, 3), p, rng.choice((0, 1, None))))
            paired.append((i, j, rng.choice((0, 1, None)), rng.choice((0, 1, None))))
    b, = reliability([0, 1], ev, [0, 1], alpha)
    samples = []
    choices = [(y,) if y is not None else (0, 1) for *_, y in ev]
    for ys in product(*choices):
        samples.append([sum(w*val(y, p) for y, (_, _, w, p, _) in zip(ys, ev))/2
                        for val in (lambda y, p: y, lambda y, p: y-p, lambda y, p: (y-p)**2)])
    for j, stat in enumerate((b.outcome, b.signed_error, b.brier)):
        col = [v[j] for v in samples]
        assert stat.empirical == I(min(col), max(col))
    q = compare([0, 1], {0: Q(1, 3), 1: Q(2, 3)}, paired, I(0, 1), alpha)
    def values_for(x):
        return (0, 1) if x is None else (x,)
    differences = [[(j+1)*(a-b) for a in values_for(u) for b in values_for(v)] for _, j, u, v in paired]
    sums = [Q(sum(y), 6) for y in product(*differences)]
    assert q.change.empirical == I(min(sums), max(sums))
    return len(values), len(samples), len(sums), result.change.low <= 0 <= result.change.high


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    cases()
    if sys.argv[1:] == ["--keys"]:
        seeds = [int(k) for k in sys.stdin]
    elif not sys.argv[1:]:
        seeds = list(range(23))
    else:
        raise ValueError("unknown argument")
    assert seeds and len(set(seeds)) == len(seeds)
    results = [oracle(seed) for seed in seeds]
    print(len(seeds), *(sum(v) for v in zip(*results)))
