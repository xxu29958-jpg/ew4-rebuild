"""Constrained assignment regression and independent exhaustive small cases."""
from itertools import combinations
from pathlib import Path
from random import Random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from strategy_lab.staffing import Bid, Setup, allocate


def check(table, cap, fixed=(), required=()):
    # Reference by subsets; no worker-prefix search, ordering or pruning.
    opt, winners = None, set()
    for n in range(len(table)+1):
        for group in combinations(table, n):
            if len({b.worker for b in group}) < n:
                continue
            jobs = {b.job for b in group}
            if len(jobs) < n or not set(required) <= jobs:
                continue
            bills = [s for s in fixed if any(s.key in b.setups for b in group)]
            if any(sum(b.use[i] for b in (*group, *bills)) > x for i, x in enumerate(cap)):
                continue
            net = sum(b.value for b in group) - sum(s.fee for s in bills)
            if opt is None or net > opt:
                opt, winners = net, set()
            if net == opt:
                winners.add(frozenset(b.key for b in group))
    result = []
    for limit in (None, 96, len(table)):
        a = allocate(table, cap, setups=fixed, required=required, limit=limit)
        if a.closed:
            assert a.lower == opt and {frozenset(s) for s in a.witnesses} == winners
            assert len(a.witnesses) == len(winners)
        else:
            assert limit is not None and a.upper is not None and (opt is None or opt <= a.upper)
            if a.lower is not None:
                assert a.lower <= opt
        assert limit is None or a.expansions <= limit
        result.append(a)
    return result


def examples():
    a, b = Bid("a", 1, "first", 10, (2,)), Bid("b", 2, "second", 9, (2,))
    base = (a, b)
    assert check(base, (2,))[0].lower == 10 and check((b,), (2,))[0].lower == 9
    for price, gain in ((0, 7), (2, 0)):
        assert check((*base, Bid("c", 3, "first", 8, (price,))), (2,))[0].lower-10 == gain
    hiring = [Bid(i, i, j, v, (h,)) for i, (j, v, h) in enumerate(((1, 8, 3), (1, 5, 2), (2, 5, 2)))]
    assert check(hiring, (4,))[0].lower == 10
    setup = (Setup("open", 5, (1,)),)
    joint = (Bid(1, 1, 1, 4, (0,), ("open",)), Bid(2, 2, 2, 4, (0,), ("open",)))
    assert check(joint[:1], (1,), setup)[0].lower == 0 and check(joint, (1,), setup)[0].lower == 3
    jobs = [Bid(1, "p", 1, 1, ()), Bid(2, "p", 2, 10, ())]
    assert check(jobs, (), (), (1,))[0].lower == 1
    assert check(jobs, (), (), (1, 2))[0].status == "infeasible"
    assert check(jobs + [Bid(3, "q", 1, 1, ())], (), (), (1,))[0].lower == 11
    assert allocate(jobs, (), limit=0).status == "unresolved"
    assert check([Bid("z", 1, "m", -3, ())], (), (), ("m",))[0].lower == -3
    ties = [Bid(1, 1, 1, 1, ()), Bid(2, 1, 1, 1, ())]
    assert allocate(ties, (), limit=1).status == "value"
    assert len(allocate(ties, ()).witnesses) == 2
    for invalid in ([a, a], [Bid(1, 1, 1, 2, (-1,))], [Bid(1, 1, 1, 2, (1,), ("unknown",))]):
        try:
            allocate(invalid, (1,))
        except ValueError:
            continue
        raise AssertionError("accepted invalid input")


def exercise(seeds):
    from collections import Counter
    stats = Counter()
    for seed in seeds:
        g = Random(seed)
        capacity = tuple(g.randrange(10) for _ in range(2))
        fees = [Setup(i, g.randrange(5), (g.randrange(3), 0)) for i in range(2)]
        bids = [Bid(i, g.randrange(5), g.randrange(4), g.randrange(-3, 12), (g.randrange(5), g.randrange(3)),
                    tuple(t for t in range(2) if not g.randrange(3))) for i in range(g.randrange(12))]
        need = tuple(j for j in range(4) if not g.randrange(5))
        full, partial, short = check(bids, capacity, fees, need)
        stats.update(roots=1, impossible=int(full.lower is None), ties=int(len(full.witnesses) > 1),
                     full=full.expansions, limited=partial.expansions, cut=int(not partial.closed),
                     short_cut=int(not short.closed))
    return dict(stats)


if __name__ == "__main__":
    import json
    examples()
    keys = map(int, sys.stdin) if sys.argv[1:] == ["--keys"] else range(100)
    print(json.dumps(exercise(keys), sort_keys=True))
