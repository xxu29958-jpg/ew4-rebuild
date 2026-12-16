"""Add jointly budgeted assignment on the main command stream of relay_matching."""
from collections import Counter
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/"tools"))
from strategy_lab.staffing import allocate, Bid


def parse(path):
    for line in Path(path).read_text("ascii").splitlines():
        yield line.split()


def extract(log, seeds):
    for row in parse(log):
        if row[0] == "I":
            print(int(next(seeds)))
        elif row[:2] == ["D", "0"]:
            print(*row[2:-1])
    assert next(seeds, None) is None


def recover(log, panels):
    stats = Counter()
    reference, removals = {}, {}
    for row in parse(log):
        if row[0] == "I":
            root = int(row[1])
        if row[0] == "R":
            reference[root, int(row[1])] = int(row[2]), int(row[6])
        if row[0] == "Q":
            t, van, _, increase, before, delta = map(int, row[1:7])
            removals[root, t, van] = before, delta, increase
    for raw in parse(panels):
        root, t, side, cash, dock, *data = map(int, raw)
        expected, best = reference.pop((root, t))
        assert side == expected and len(data) % 5 == 0
        stats.update(records=1)
        bids = []
        for i in range(0, len(data), 5):
            van, job, cost, load, fare = data[i:i+5]
            bids.append(Bid((van, job), van, job, fare-cost, (cost, load)))

        def solve(table, target):
            response = allocate(table, (cash, dock))
            stats.update(markets=1, arithmetic=response.expansions, complete=int(response.closed))
            assert response.lower <= target <= response.upper
            if response.lower == response.upper:
                stats.update(priced=1)
            if not response.closed:
                stats.update(offline=1)
                response = allocate(table, (cash, dock), limit=None)
                stats.update(offline_arithmetic=response.expansions)
            assert response.lower == response.upper == target
            for items in response.witnesses:
                chosen = [b for b in table if b.key in items]
                assert len(set(b.job for b in chosen)) == len(set(b.worker for b in chosen)) == len(items)
                assert sum(b.value for b in chosen) == target
                assert sum(b.use[0] for b in chosen) <= cash and sum(b.use[1] for b in chosen) <= dock
            return response.lower

        full = solve(bids, best)
        for k in range(3):
            if (root, t, k) not in removals:
                continue
            left, delta, unpriced = removals.pop((root, t, k))
            partial = solve([b for b in bids if b.worker != k], left)
            assert full-partial == delta
            stats.update(pairs=1, repaired=int(unpriced != delta), spurious=int(not delta and unpriced > 0))
    assert not reference and not removals
    return dict(stats)


if __name__ == "__main__":
    if sys.argv[1] == "emit":
        extract(sys.argv[2], iter(sys.stdin))
    elif sys.argv[1] == "audit":
        import json
        print(json.dumps(recover(*sys.argv[2:]), sort_keys=True))
    else:
        raise ValueError("emit or audit")
