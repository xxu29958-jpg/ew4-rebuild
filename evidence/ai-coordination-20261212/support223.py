"""Join the 11 U opportunities by the full published commitment, not by rank."""

import json
import sys
from pathlib import Path
from collections import Counter

root = Path(__file__).resolve().parent
sys.path.insert(0, str(root))
from verify223 import expand, verify


def account(receipts, prior):
    live = {(r["group"], r["index"]): r for r in receipts if r["group"] in ("roots", "omit")}
    summary = Counter()
    for src in prior:
        ix = src["index"]
        maps = []
        counts = []
        for tag, arm in zip(("omit", "roots"), src["arms"], strict=True):
            t = live.pop((tag, ix))
            verify(t)
            old = t["base"]
            new = expand(old, t["split"])
            assert old[1] == arm["account"][4] and old[2] == arm["trace"] and old[3] == arm["panels"]
            ids = {r[0]: r for r in arm["roots"] if r[2]}
            costs = {}
            for a, b in zip(old[0], new[0], strict=True):
                i = a[0]
                m = ids.pop(i)
                assert [m[j] for j in (4, 5, 7, 6, 13, 14)] == a[2:]
                if m[3]:
                    continue
                assert m[-1] not in costs
                costs[m[-1]] = (i, a[3], b[3], a[4] == 3)
            assert not ids
            maps.append(costs)
            counts.append((old[1], new[1], old[2][-1][4], new[2][-1][4]))
        x, y = maps
        assert x.keys() == y.keys()
        changes = []
        for name, (i, a, b, left) in x.items():
            j, c, d, right = y[name]
            assert a <= b and c <= d and left == right
            summary.update(
                items=1,
                ordinary_extra=b - a,
                enabled_extra=d - c,
                old_gap=max(0, a - c),
                new_gap=max(0, b - d),
                new_affected=b > d,
                reverse=max(0, d - b),
                common=min(max(0, a - c), max(0, b - d)),
            )
            if a != c or b != d:
                changes.append((i, j, a - c, b - d))
        print(ix, src["country"], src["turn"], counts, changes)
    assert not live
    return dict(summary)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")

    def read(fname):
        return map(json.loads, (root / fname).read_text("utf8").splitlines())

    print(account(read("draws223.jsonl"), read("original221.jsonl")))
