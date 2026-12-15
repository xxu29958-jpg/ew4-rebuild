"""Compare a controlled order permutation within the same complete decisions."""
from collections import Counter, defaultdict
from pathlib import Path
from subprocess import check_output
import json
import sys

if not __debug__:
    raise RuntimeError("assertions required")


def query(exe, inputs, path):
    if not path.exists():
        request = "".join(" ".join(map(str, x))+"\n" for x in inputs)
        result = check_output([exe], input=request.encode(), timeout=120)
        path.open("xb").write(result)
    run = defaultdict(dict)
    for line in path.read_text().splitlines():
        row = line.split("\t")
        k = tuple(map(int, row[:7]))
        for i in (7, 8, 9, 10, 12, 13, 15, 16, 17, 18, 19, 20, 21):
            row[i] = int(row[i])
        for i in range(23, 28):
            row[i] = tuple(map(int, row[i].rstrip(',').split(','))) if row[i] else ()
        assert row[9] <= 96 and row[12] not in run[k]
        if row[13]:
            run[k][row[12]] = row
    assert list(run) == inputs
    return run


def fixed(a, b, keys):
    return all(a[i] == b[i] for i in keys)


def comparable(a, b, lo, hi):
    if not fixed(a, b, (7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 22)):
        return False
    for j in (23, 24, 25, 26, 27):
        items = list(a[j])
        if hi >= len(items):
            return False
        items[lo], items[hi] = items[hi], items[lo]
        if tuple(items) != b[j]:
            return False
    return True


def pairs(d, before, after):
    requests = [(a, b, age, 5, 1, -1, -1) for a in range(155, 321, 5)
                for b in (20, 50, 80, 110) for age in (0, 1, 2)]
    initial = query(before, requests, d/"1base.tsv")
    tests = []
    for k, plans in initial.items():
        if len(plans) != 2:
            continue
        r = plans[0]
        if r[11] != 'staged_shared_panel_ply4' or r[16] < 3:
            continue
        cost = r[25][:r[16]]
        # Hold screening and the two early samples fixed.
        at = next((i for i in range(2, len(cost)-1) if cost[i] != cost[-1]), None)
        if at is not None:
            tests.append(k[:5] + (at, len(cost)-1))
    alternate = query(before, tests, d/"1perm.tsv")
    admitted = {}
    for k, plans in alternate.items():
        ref = initial[k[:5]+(-1, -1)]
        if ref.keys() == plans.keys() and all(comparable(ref[i], r, *k[-2:]) for i, r in plans.items()):
            admitted[k] = (ref, plans)
    targets = [t for k in admitted for t in (k[:5]+(-1, -1), k)]
    checked = query(after, targets, d/"after.tsv")
    stats = Counter(screened=len(initial), swapped=len(alternate), kept=len(admitted))
    for k, (a, b) in admitted.items():
        c, e = checked[k[:5]+(-1, -1)], checked[k]
        stats["different_cost"] += a[0][20] != b[0][20]
        flip = a[0][10] != b[0][10]
        stats["different_choice"] += flip
        stats["strict_reversal"] += flip and a[1][21] not in (a[0][21], b[0][21])
        stats["changed_original_choice"] += a[0][10] != c[0][10]
        assert a.keys() == c.keys() == e.keys()
        for i in a:
            for old, new in ((a[i], c[i]), (b[i], e[i])):
                assert fixed(old, new, (7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 22, 23, 24, 26, 27))
                assert old[21]-new[21] == new[20]-old[20]
                assert set(new[25]) == {new[20]}
            assert comparable(c[i], e[i], *k[-2:])
            assert fixed(c[i], e[i], (10, 20, 21))
        stats["stable"] += 1
        stats["defend"] += c[0][10] == 0
        stats["advance"] += c[0][10] == 1
    return stats


def tree(d, before, after):
    # Generated tree, no swapping adaptive observations.
    cases = [(a, 80, 1, 6, 0, -1, -1) for a in (105, 160, 190, 205, 235, 270, 290, 320)]
    left = query(before, cases, d/"generated.tsv")
    right = query(after, cases, d/"new-generated.tsv")
    stats = Counter()
    for k, plans in left.items():
        new = right[k]
        assert plans.keys() == new.keys()
        stats["roots"] += 1
        stats["choice_changed"] += next(iter(plans.values()))[10] != next(iter(new.values()))[10]
        for i, r in plans.items():
            assert fixed(r, new[i], (7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 22, 23, 24, 26, 27))
            assert r[21]-new[i][21] == new[i][20]-r[20]
            stats["charged_plans"] += 1
            stats["varying_previously"] += len(set(r[25])) > 1
            stats["cost_changed"] += new[i][20] != r[20]
            assert not new[i][25] or set(new[i][25]) == {new[i][20]}
    return stats


if __name__ == "__main__":
    args = tuple(map(Path, sys.argv[1:]))
    print(json.dumps(dict(panels=pairs(*args), tree=tree(*args)), indent=2))
