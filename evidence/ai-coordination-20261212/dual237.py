"""A second, reduced-cost proof. One maximizer need not reveal the right prices."""
from collections import Counter
from heapq import heappop, heappush
from pathlib import Path
import sys


def search(rows, m, best, owners):
    # Construct the *least* job dual by raising job prices to remove
    # workers' profitable deviations from their assignments. Avoid using
    # any removal price or offer from the algorithm under test.
    n = len(rows)
    held = {i: j for j, i in enumerate(owners) if i >= 0}
    prices = [0]*m
    rounds = 0
    for _ in range(m+1):
        raised = prices.copy()
        for i, row in enumerate(rows):
            j = held.get(i)
            u = row[j]-prices[j] if j is not None else 0
            for k, w in enumerate(row):
                raised[k] = max(raised[k], w-u)
        rounds += 1
        if raised == prices:
            break
        prices = raised
    utilities = [row[held[i]]-prices[held[i]] if i in held else 0 for i, row in enumerate(rows)]
    assert sum(prices)+sum(utilities) == best and all(u >= 0 for u in utilities)
    assert all(utilities[i]+prices[k] >= w for i, row in enumerate(rows) for k, w in enumerate(row))

    # Work explicitly on the bipartite residual network. Reverse every
    # arc and start at the unmatched jobs and the workers' idle exits.
    incoming = [[] for _ in range(n+m)]
    todo = []
    for j, i in enumerate(owners):
        if i < 0:
            heappush(todo, (0, n+j, -1))
        else:
            incoming[i].append((n+j, 0))
    for i, row in enumerate(rows):
        heappush(todo, (utilities[i], i, -1))
        for j, w in enumerate(row):
            if i != owners[j] and w > 0:
                incoming[n+j].append((i, utilities[i]+prices[j]-w))
    visited, parent = {}, {}
    scans = 0
    while todo:
        dist, node, pred = heappop(todo)
        if node in visited:
            continue
        visited[node] = dist
        parent[node] = pred
        for x, w in incoming[node]:
            scans += 1
            if x not in visited:
                heappush(todo, (dist+w, x, node))
    assert len(visited) == n+m
    return prices, [prices[j]+visited[n+j] for j in range(m)], parent, rounds, scans


def verify(cases, out):
    stats = Counter()
    for line, expected in zip(cases, out, strict=True):
        n, m, *raw = map(int, line.split())
        rows = [raw[i*m:i*m+m] for i in range(n+1)]
        best, gain, first, _, _, _, *cols = map(int, expected.split())
        owners = cols[m:2*m]
        low, losses, parent, rounds, scans = search(rows[:-1], m, best, owners)
        assert losses == cols[:m]
        def incr(p):
            return max([0]+[w-y for w, y in zip(rows[-1], p)])
        assert gain == incr(losses)
        stats.update(rows=1, dual_rounds=rounds, scans=scans, alternate_dual=int(low != losses),
                     false_gain=int(gain == 0 < incr(low)), inflated=int(gain < incr(low)))
        witness = owners.copy()
        if first >= 0:
            worker, k = n, n+first
            while k >= 0:
                assert k >= n
                witness[k-n] = worker
                worker = parent[k]
                if worker == -1:
                    break
                k = parent[worker]
        assert len(set(i for i in witness if i >= 0)) == sum(i >= 0 for i in witness)
        assert all(rows[i][j] > 0 for j, i in enumerate(witness) if i >= 0)
        assert sum(rows[i][j] for j, i in enumerate(witness) if i >= 0) == best+gain
        stats["alternate_witness"] += int(witness != cols[2*m:])
    return dict(stats)


if __name__ == "__main__":
    import json
    with Path(sys.argv[1]).open() as inp, Path(sys.argv[2]).open() as result:
        print(json.dumps(verify(inp, result), sort_keys=True))
