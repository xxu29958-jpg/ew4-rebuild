"""Join two archived observations to the first-country action streams.
Run from the checkout root. Supply the report directory, new output directory,
10 capture, 11 capture from 218, root index, 221 run, 218 turns and 166 run.
Inputs remain local.
"""

if not __debug__:
    raise RuntimeError("assertions required")
from pathlib import Path
import sys
import json
import hashlib
from collections import defaultdict

here, dest, ctrl, full, inputs = map(Path, sys.argv[1:6])
sys.path.insert(0, str(here.resolve()))
from capture215 import part


def load(path):
    data = {}
    for line in path.read_text(encoding="utf8").splitlines():
        if line.startswith("BEG\t"):
            k = int(line.split("\t")[1])
            assert k not in data
            data[k] = []
        else:
            data[k].append(line)
    return data


left, right = map(load, [ctrl, full])
assert list(left) == list(right) == list(range(11))
source = [x.split(maxsplit=4) for x in inputs.read_text(encoding="utf8").splitlines()]


def rows(L):
    v = part(L, "R")
    c = {r[-1]: r for r in v}
    assert len(c) == len(v)
    return c


import csv

run, prior, base = map(Path, sys.argv[6:9])
mapped = {
    r["input"]: r
    for r in csv.DictReader((base / "96/trace.tsv").read_text("utf8").splitlines(), delimiter="\t")
}
assert set(mapped) == {s[1] for s in source}


def outcome(k, t):
    old = prior / f"after-roots-{k}.raw"
    path = run / f"turn/{k}-{t}.raw"
    if t == 11 and old.exists():
        return old
    return path


def turn(k, t):
    out = defaultdict(list)
    for line in outcome(k, t).read_text("utf8").splitlines():
        kind, name, step, *v = line.split("\t")
        assert name == f"roots-{k}"
        out[kind].append([int(step), *v])
    return dict(out)


def digest(z):
    return hashlib.sha256(json.dumps(z, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def export(i):
    x, y = left[i], right[i]
    assert list(rows(x)) == [k for k, r in rows(y).items() if r[3] == "0"]
    h, inf = source[i][1:3]
    assert part(x, "T")[0][:6] == part(y, "T")[0][:6] and part(x, "T")[0][1] == inf
    c = turn(i, 10)
    e = turn(i, 11)
    assert set(c) == set(e)
    assert not {k for k in c if c[k] != e[k]} - {"N", "Q"}
    counts = []
    for log, z in [(x, c), (y, e)]:
        r = part(log, "R")
        chosen = next(row for row in r if row[-2] == "1")
        (hn,) = z["N"]
        assert [hn[3], hn[4], hn[5]] == [inf, part(log, "T")[0][6], chosen[0]]
        assert z["X"][0][-1] == chosen[-1]
        assert [row[1:] for row in z["Q"]] == [
            [p[j] for j in [0, 2, 9, 4, 5, 6, 13, 14, 10, 11, 12, 7, 8, 1]] for p in r
        ]
        ready = mapped[h]
        assert z["I"][0][1:4] == [ready["version"], ready["seat"], ready["round"]] and z["I"][0][7] == h
        trace = [list(map(int, r)) for r in part(log, "E")]
        panels = [list(map(int, r)) for r in part(log, "P")]
        counts.append(
            dict(
                account=list(map(int, part(log, "T")[0][6:12])),
                roots=[[int(row[0]), row[1], *map(int, row[2:-1]), row[-1]] for row in r],
                trace=trace,
                panels=panels,
            )
        )
    assert c["N"][0][:4] + c["N"][0][5:] == e["N"][0][:4] + e["N"][0][5:]
    paths = []
    for t, z in [(10, c), (11, e)]:
        a = {key: v for key, v in z.items() if key not in ("N", "Q")}
        paths.append(digest(a))
    moves = c["A"]
    issued = [[r[0], *map(int, [r[20], r[18], r[19], r[21]])] for r in c["P"] if r[20] != "-1"]
    assert len(issued) == len(moves)
    return dict(
        index=i,
        input=h,
        ready=ready["ready"],
        version=int(ready["version"]),
        view=inf,
        country=c["I"][0][-1],
        seat=int(ready["seat"]),
        turn=int(ready["round"]),
        arms=counts,
        matched=paths,
        command=c["X"][0],
        orders=c["D"],
        reserves=c.get("R", []),
        issued=issued,
        moves=[list(map(int, row)) for row in moves],
        random_steps=len(c["Z"]),
        plans=len(c["P"]),
        planned=c["H"][0],
        settled=c["J"][0],
        finish=c["F"][0],
    )


records = [export(i) for i in left]
file = dest / "original221.jsonl"
body = "".join(json.dumps(r, separators=(",", ":")) + "\n" for r in records)
if file.exists():
    assert file.read_text("utf8") == body
else:
    with file.open("x", encoding="utf8", newline="\n") as f:
        f.write(body)
print(hashlib.sha256(body.encode()).hexdigest(), len(body))
