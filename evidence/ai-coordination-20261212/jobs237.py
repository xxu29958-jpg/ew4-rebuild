"""Small complete references for service pricing. Inputs are decimal seeds, not cases or solutions."""
from collections import Counter
from fractions import Fraction as F
from itertools import product
from pathlib import Path
from random import Random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.contingent import (Choice, Column, Hold, Preference, Problem, Restriction, Trace, WorldSet,
                                     net, solve)


def market(seed):
    g = Random(seed)
    n, m = g.randrange(8), g.randrange(8)
    rows = [[g.choice([0, 0, 1, 2, 2, 11, g.randrange(-7, 32), g.randrange(4), g.randrange(2**31)])
             for _ in range(m)] for _ in range(n+1)]
    if n and seed % 3 == 0:
        rows[n] = rows[g.randrange(n)].copy()
    if n and seed % 5 == 0:
        rows[g.randrange(n)] = [0]*m  # committed elsewhere
    return n, m, rows


def panel(seed):
    n, m, rows = market(seed)
    return " ".join(map(str, [n, m, *sum(rows, [])]))


def reference(rows):
    # Independently enumerate attainable job masks by worker prefix.
    states = {0: 0}
    for row in rows:
        nxt = states.copy()
        for m, v in states.items():
            for j, w in enumerate(row):
                bit = 1 << j
                if w > 0 and not m & bit:
                    nxt[m | bit] = max(nxt.get(m | bit, 0), v+w)
        states = nxt
    return states


def audit(seed, line, stats):
    n, m, rows = market(seed)
    v, gain, first, bids, redirects, scans, *vec = map(int, line.split())
    assert len(vec) == 3*m and scans == 2*m
    before = reference(rows[:-1])
    assert v == max(before.values()) and v + gain == max(reference(rows).values())
    for j in range(m):
        assert vec[j] == v - max(c for mask, c in before.items() if not (mask >> j & 1))
    for t in (1, 2):
        used = set()
        total = 0
        for j, i in enumerate(vec[t*m:t*m+m]):
            if i != -1:
                assert 0 <= i < n+t-1 and i not in used and rows[i][j] > 0
                used.add(i)
                total += rows[i][j]
        assert total == v + (t-1)*gain
    assert (first == -1 and not gain and vec[m:2*m] == vec[2*m:]) or (
        gain > 0 and 0 <= first < m and vec[2*m+first] == n)
    direct = max([0] + [w-(rows[vec[m+j]][j] if vec[m+j] >= 0 else 0)
                        for j, w in enumerate(rows[n])])
    assert direct <= gain
    stats.update(cases=1, gains=int(bool(gain)), lost_if_frozen=int(not direct and bool(gain)),
                 under_frozen=int(direct < gain), tied=int(sum(w-vec[j] == gain for j, w in enumerate(rows[n])) > 1),
                 bids=bids, redirects=redirects, scans=scans)


def risk(values, weights):
    # Exact replication. Bottom third and mean with equal weights.
    pool = sorted(x for x, p in zip(values, weights) for _ in range(3*p))
    return (F(sum(pool), len(pool)) + F(sum(pool[:sum(weights)]), sum(weights))) / 2


def history(seed, stats):
    g = Random(seed)
    ids = (0, 1, 2)
    seen = (0, 0, 1)
    weights = [g.randint(1, 3) for _ in ids]
    capacity, price = g.randint(1, 3), g.randint(0, 12)
    # Two workers and two single-use jobs. A job needs its one ex ante
    # certificate, even when only some branches would dispatch it.
    values = [[[g.randint(-16, 18) for j in range(2)] for i in range(2)] for w in ids]
    rights = [[[g.randrange(5) > 0 for j in range(2)] for i in range(2)] for w in ids]
    scope = WorldSet(seed, "buyer", "signal", ids)
    solved, oracle, by_atom = [], [], []
    bills = 0
    for hire in (0, 1):
        alternatives = []
        columns = []
        for w in ids:
            menus = {}
            traces = []
            for actions in product((-1, 0, 1), repeat=1+hire):
                jobs = [j for j in actions if j >= 0]
                if len(set(jobs)) != len(jobs) or any(
                        j >= 0 and not rights[w][i][j] for i, j in enumerate(actions)):
                    continue
                total = sum(values[w][i][j] for i, j in enumerate(actions) if j >= 0) - hire*price
                bills += 1
                menus[actions] = total
                traces.append(Trace((Choice("agency", seen[w], actions),), total,
                                    tuple(Hold(j, "permits", 1) for j in jobs)))
            columns.append(Column(w, weights[w], tuple(traces), True))
            alternatives.append(menus)
        optimum = None
        best = set()
        for a, b in product(alternatives[0], alternatives[2]):
            if a not in alternatives[1] or len(set(a+b) - {-1}) > capacity - hire:
                continue
            y = risk([alternatives[0][a], alternatives[1][a], alternatives[2][b]], weights)
            if optimum is None or y > optimum:
                optimum, best = y, set()
            if y == optimum:
                best.add((a, b))
        p = Problem(scope, hire, tuple(columns), (("permits", capacity-hire),), Preference(F(1, 2), F(1, 3)))
        act = solve(p, Restriction(), max_joins=None)
        assert act.opened.complete and act.opened.lower == optimum
        assert {tuple(x.action for x in sorted(js, key=lambda c: c.history))
                for js in act.opened.witnesses} == best
        cut = solve(p, Restriction(), max_joins=96)
        assert (cut.opened.lower is None or cut.opened.lower <= optimum) and cut.opened.upper >= optimum
        if cut.opened.complete:
            assert cut.opened.lower == optimum
        stats.update(joins=act.joins, cut_joins=cut.joins, unfinished=int(not cut.opened.complete))
        solved.append(act)
        oracle.append(optimum)
        by_atom.append([max(y for a, y in row.items() if len(set(a)-{-1}) <= capacity-hire)
                        for row in alternatives])
        assert risk(by_atom[-1], weights) >= optimum
    assert 0 < bills <= 30
    change = oracle[1] - oracle[0]
    assert net(solved[1], solved[0]) == (change, change)
    optimistic = risk(by_atom[1], weights) - risk(by_atom[0], weights)
    stats.update(histories=1, cells=bills, hire=int(change > 0), save=int(change < 0), tie=int(not change),
                 erroneous_hire=int(optimistic > 0 >= change), missed_hire=int(change > 0 >= optimistic))


def run(mode, seeds, results):
    c = Counter()
    if mode == "jobs":
        for s, row in zip(seeds, results, strict=True):
            audit(s, row, c)
    elif mode == "history":
        for s in seeds:
            history(s, c)
    else:
        raise ValueError(mode)
    return dict(c)


if __name__ == "__main__":
    import json
    group = sys.argv[1]
    keys = [int(i) for i in sys.stdin]
    if group == "emit":
        for seed in keys:
            print(panel(seed))
    elif group == "history":
        print(json.dumps(run(group, keys, ()), sort_keys=True))
    else:
        with open(sys.argv[2], encoding="ascii") as f:
            print(json.dumps(run(group, keys, f), sort_keys=True))
