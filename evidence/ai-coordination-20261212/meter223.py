"""Paired timings with two half batches in reversed order. The program
price215.cpp reads each input and is independent of the billing probe.
Only non-ablated replayed records are in this sample.
"""

from pathlib import Path
import sys
import json
from statistics import median

root = Path(__file__).resolve().parent
sys.path.insert(0, str(root))
from verify223 import expand


def paired():
    for line in (root / "draws223.jsonl").read_text("utf8").splitlines():
        t = json.loads(line)
        if t["group"] == "omit" or t["counts"] is None:
            continue
        yield f"{t['group']}-{t['index']}", [t["base"], expand(t["base"], t["split"])]


def reduce(source, ref):
    for batch in (0, 1):

        def half(name, arm):
            path = source / f"{name}{batch}.txt"
            for s in path.read_text("utf8").splitlines():
                k, ns, cycles, peak, view, paid, draws, choice, *roots = s.split("\t")
                c, n, e, _ = ref[k][arm]
                assert [int(paid), int(draws), int(choice)] == [e[-1][4], n, next(r[0] for r in c if r[-1])]
                assert [list(map(int, x.split(","))) for x in roots] == [
                    [r[0], r[2], r[3], r[5], r[6]] for r in c
                ]
                yield k, view, [int(ns), int(cycles), int(peak)]

        for a, b in zip(half("before", 0), half("after", 1), strict=True):
            assert a[:2] == b[:2]
            yield [a[0], batch, *a[2], *b[2]]


def stats(rows, ref):
    assert sorted(ref) == sorted(r[0] for r in rows)
    assert all(len(r) == 8 and r[1] in (0, 1) and min(r[2:]) > 0 for r in rows)
    assert sum(r[1] for r in rows) * 2 == len(rows)
    for arm in (0, 1):
        ns, cycles, peak = zip(*(r[2 + 3 * arm : 5 + 3 * arm] for r in rows), strict=True)
        hi = sorted(ns)[(len(rows) * 95 + 99) // 100 - 1]
        print(
            arm, len(rows), median(ns) / 1e6, hi / 1e6, max(ns) / 1e6, median(cycles) / 1e6, max(peak) / 2**20
        )
    print("rows", sum(len(t[0][0]) for t in ref.values()))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    ref = dict(paired())
    filename = root / "times223.tsv"
    header = "key\tfirst\told_ns\told_cycles\told_peak_bytes\tnew_ns\tnew_cycles\tnew_peak_bytes"
    if sys.argv[1:]:
        items = list(reduce(Path(sys.argv[1]), ref))
        stats(items, ref)
        with filename.open("x", encoding="utf8", newline="\n") as f:
            print(header, file=f)
            for row in items:
                print(*row, sep="\t", file=f)
    else:
        top, *lines = filename.read_text("utf8").splitlines()
        assert header == top
        stats([[k, *map(int, data)] for k, *data in (line.split("\t") for line in lines)], ref)
