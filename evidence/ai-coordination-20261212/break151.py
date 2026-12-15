"""Verify that all the observed component differences reproduce saved scores."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import json
import sys


def rows(p):
    with p.open(encoding="utf8") as f:
        yield from csv.reader(f, delimiter="\t")


def decompose(q):
    values, leaders, finished = {}, defaultdict(dict), set()
    for t, key, *row in rows(q / "weights.tsv"):
        if t == "V":
            info, item, score, cost, *parts = row
            points = list(map(float, parts))
            assert len(points) == 14 and abs(sum(points) - int(score)) < 1e-7
            assert (key, int(item)) not in values
            values[key, int(item)] = (info, int(score), int(cost), points)
        elif t == "L":
            slot, sector, *entry = map(int, row)
            assert sector not in leaders[key, slot]
            leaders[key, slot][sector] = entry
        else:
            assert t == "F" and row == ["1"] and key not in finished
            finished.add(key)
    total = Counter()
    pairs = []
    visited = set()
    for key, *row in rows(q / "members.tsv"):
        i, j, uid, a, b, info, win, first1, first2, end1, end2 = map(int, row)
        assert a + b == 1
        p, x, c, u = values[key, i]
        p2, y, e, v = values[key, j]
        assert int(p) == int(p2) == info and (x, y) == (first1, first2)
        visited.update([(key, i), (key, j)])
        direction = 1 if a else -1
        parts = [direction * (left - right) for left, right in zip(u, v)]
        base, final = direction * (x - y), direction * (end1 - end2)
        allocations = [s for s, line in leaders[key, i].items() if line[1] != leaders[key, j][s][1]]
        assert len(allocations) == 1
        sector = allocations[0]
        facts = leaders[key, i if a else j][sector]
        total.update(pairs=1, positive=int(final > 0), negative=int(final < 0), tied=int(final == 0),
                     commander_changed=int(parts[0] != 0), large=int(abs(parts[0]) >= 60),
                     coalition_changed=int(parts[1] != 0), one_selected=int(win in (i, j)),
                     selected_with=int(win == (i if a else j)), different_first=int(base != final))
        pairs.append(dict(input=key, actor=uid, sector=sector, assigned=i if a else j, other=j if a else i,
                          actual=win, opening=base, score=final, switching=direction * (c-e),
                          parts=[round(w, 8) for w in parts], leader=facts[2], alignment=facts[3]))
    assert set(values) == visited and {k for k, i in values} == finished
    return dict(totals=total, measurements=len(visited), pairs=pairs)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with Path(sys.argv[2]).open("x", encoding="utf8", newline="\n") as file:
        json.dump(decompose(Path(sys.argv[1])), file, indent=2, sort_keys=True)
        file.write("\n")
