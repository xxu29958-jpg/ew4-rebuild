"""Export deterministic comparisons. Supply the directory containing inputs.tsv and before/after logs."""
import csv
import hashlib
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
root, out = map(Path, sys.argv[1:])


def digest(x):
    return hashlib.sha256(x).hexdigest()


def steps(file):
    with file.open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def trace(file):
    result = {}
    batch = []
    for raw in file.read_bytes().splitlines():
        tag = raw.split(b"\t", 1)[0]
        if tag == b"peak":
            assert not batch
            continue
        batch.append(raw)
        if tag != b"end":
            continue
        rows = [line.decode().split("\t") for line in batch]
        key = rows[0][1]
        assert rows[0][0] == "begin" and key == rows[-1][1] and key not in result
        size = int(rows[0][5])
        parents = [r for r in rows if r[0] == "parents"]
        assert [int(p[1]) for p in parents] == list(range(len(parents)))
        for p in parents:
            ranks = [int(x.split("|")[1].split("@")[0]) for x in p[5].split(";") if x]
            assert sorted(ranks) == list(range(size))
            assert 0 < int(p[3]) <= int(p[4]) <= size
        admission, = [r for r in rows if r[0] == "admission"]
        final, = [r for r in rows if r[0] == "final"]
        assert admission[4].count("|") == int(admission[1]) and final[3].count("|") == int(final[1])
        result[key] = [rows[0][2], rows[0][4], size, rows[0][6], len(parents),
                       sum(r[0] == "first" for r in rows), sum(r[0] == "deep" for r in rows),
                       admission[1], final[1], rows[-1][2], digest(b"\n".join(batch))]
        batch = []
    assert not batch
    return result


with (root / "inputs.tsv").open(encoding="utf8") as f:
    inputs = {k: h for k, _, h, _ in csv.reader(f, delimiter="\t")}
assert len(inputs) == 61
with (out / "evolution69-decisions.tsv").open("x", encoding="utf8", newline="") as f:
    w = csv.writer(f, delimiter="\t", lineterminator="\n")
    w.writerow(("config case source seed actors size complete rounds first replies admitted final local_rng "
                "trace0 trace1 outcome unit source_tile command accepted score nodes ledger0 ledger1").split())
    for mode in ("on", "off"):
        a, b = [trace(root / phase / (mode + ".log")) for phase in ("before", "after")]
        assert a == b and a.keys() <= inputs.keys()
        left, right = [steps(root / phase / (mode + ".tsv")) for phase in ("before", "after")]
        assert list(inputs) == [x["key"] for x in left]
        for x, y in zip(left, right, strict=True):
            del x["ns"], y["ns"]
            assert x == y
            k = x["key"]
            run = a.get(k, ["-", 0, 0, 0, 0, 0, 0, 0, 0, "-", "-"])
            fields = [x[t] for t in "outcome unit src command ok total nodes".split()]
            hashes = [digest("\t".join(r.values()).encode()) for r in (x, y)]
            w.writerow([mode, k, inputs[k], *run, b[k][-1] if k in b else "-", *fields, *hashes])
