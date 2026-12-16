"""Validate actual orders and bounded continuations from the two isolated builds.
Inputs: local folder of paired captures and decisions218.jsonl. Stdout: public facts.
"""

import hashlib
import json
import collections
import sys
from pathlib import Path

if not __debug__:
    raise RuntimeError("assertions required")

out = Path(sys.argv[1])


def read(k, name):
    t = collections.defaultdict(list)
    for line in (out / (name + "-" + k + ".raw")).read_text("utf8").splitlines():
        e, q, *v = line.split("\t")
        assert k == q
        t[e].append(v)
    return t


pairs = {
    p.stem[7:]: (read(p.stem[7:], "before"), read(p.stem[7:], "after"))
    for p in sorted(out.glob("before-*.raw"))
}


def follow(n):
    streams = collections.defaultdict(lambda: collections.defaultdict(list))
    for line in (out / (n + "-responses.raw")).read_text("utf8").splitlines():
        tag, k, z, *rest = line.split("\t")
        assert z == "0"
        streams[k][tag].append(rest)
    return streams


x, y = map(follow, ["old", "new"])


def bykey(r):
    return r["group"] + "-" + str(r["index"])


def digest(x):
    return hashlib.sha256(json.dumps(x, separators=(",", ":")).encode()).hexdigest()


def binding(t):
    return min(v[5] for v in t["events"] if v[0] == 4 and v[1] == t["choice"] and v[2] < t["draws"] and v[6])


def validate(log, arm):
    (n,) = log["N"]
    assert int(n[4]) == arm["paid"] and int(n[5]) == arm["choice"]
    cand = [
        list(map(int, [r[1], r[4], r[5], r[12], r[6], r[7], r[8]]))
        for r in log["Q"]
        if r[2] == "1" and int(r[5])
    ]
    assert sorted(cand) == sorted(p[:1] + p[2:] for p in arm["candidates"])
    assert all(r[5] == "1" for r in log["A"])
    assert log["F"][0][1] == "advanced" and int(log["F"][0][5]) == len(log["A"]) and log["F"][0][6] == "0"
    return log["X"][0][1:16]


def agreement(old, new):
    assert old.keys() == new.keys()
    for tag in old:
        for u, v in zip(old[tag], new[tag], strict=True):
            # Only the number of national search nodes may differ.
            skip = {"F": 7, "N": 9}.get(tag)
            assert len(u) == len(v) and all(
                p == q or i == skip for i, (p, q) in enumerate(zip(u, v, strict=True))
            )
    (f,) = new["F"]
    assert f[1] == "player" and int(f[5]) == len(new["A"]) and int(f[6]) == len(new["N"])
    for log in (old, new):
        assert int(log["F"][0][7]) == sum(int(r[9]) for r in log["N"])
        assert all(0 <= int(r[9]) <= 96 for r in log["N"])


def frequency(a, index):
    return collections.Counter(r[index] for r in a)


cases = {bykey(r): r for r in map(json.loads, Path(sys.argv[2]).read_text("utf8").splitlines())}
assert pairs.keys() == x.keys() == y.keys()
assert set(pairs) == {k for k, r in cases.items() if binding(r["after"]) < binding(r["before"])} | {
    "play-90",
    "historical-18",
}
public = []
for k, (a, b) in pairs.items():
    rec = cases[k]
    first = validate(a, rec["before"])
    last = validate(b, rec["after"])
    assert a.keys() == b.keys() and all(a[tag] == b[tag] for tag in a if tag not in ("N", "Q", "X"))
    assert a["N"][0][:4] + a["N"][0][5:] == b["N"][0][:4] + b["N"][0][5:]
    assert a["X"][0][-2:] == b["X"][0][-2:]
    owner = b["I"][0][2]
    assert int(owner) == rec["seat"]
    u, z = x[k], y[k]
    agreement(u, z)
    replies = [
        list(map(int, row[1:6] + row[14:17])) for row in z["A"] if row[3] in ("3", "10") and row[9] == owner
    ]
    strikes = [list(map(int, row[1:4] + row[8:9] + row[14:17])) for row in b["A"] if row[1] in ("3", "10")]
    public.append(
        dict(
            key=k,
            version=int(b["I"][0][1]),
            country=b["I"][0][-1],
            turn=int(b["N"][0][2]),
            plan=b["N"][0][6],
            objective=list(map(int, b["N"][0][7:])),
            first=first,
            last=last,
            budget=[list(map(int, row[1:4])) for row in b["B"]],
            directives=[list(map(int, row[1:10])) for row in b["D"]],
            reserves=frequency(b["R"], 17),
            plan_steps=len(b["P"]),
            own=frequency(b["A"], 1),
            strikes=strikes,
            others=frequency(z["A"], 3),
            replies=replies,
            reciprocal=sorted(set(t[3] for t in strikes) & set(r[1] for r in replies)),
            decisions=len(z["N"]),
            cost=[int(row["F"][0][7]) for row in (u, z)],
            price_changes=sum(v[9] != w[9] for v, w in zip(u["N"], z["N"], strict=True)),
            at_player=list(map(int, z["F"][0][11:14])),
            commitments=b["X"][0][-1],
            rng=digest([t for t in b["Z"] if len(t) == 2] + [z["E"][0][-1:]]),
            commands=digest([b["A"], z["A"]]),
            states=digest([b["F"][0][-2], z["F"][0][-1]]),
        )
    )
print(json.dumps(public, ensure_ascii=False, separators=(",", ":")))
