"""Publish a decision-local projection of paired observation traces.
Run with the private proof directory and a fresh output folder.
No checkpoints, feature names, game seeds or original split IDs are exported.
"""

from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import json
import sys

if not __debug__:
    raise RuntimeError("assertions required")
root, dest = map(Path, sys.argv[1:])
names = ["wait", "build", "check", "native", "roots"]


def digest(data):
    return hashlib.sha256(json.dumps(data, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def observed(group, version):
    file = root / (group + version)
    tsv = file.with_suffix(".tsv")
    log = file.with_suffix(".log")
    seal = file.with_suffix(".ok").read_text().split()
    assert [hashlib.sha256(p.read_bytes()).hexdigest() for p in (tsv, log)] == seal[2:]
    data = list(csv.DictReader(tsv.read_text("utf8").splitlines(), delimiter="\t"))
    events = defaultdict(list)
    for line in log.read_text("utf8").splitlines():
        label, *cols = line.split("\t")
        if label != "peak":
            events[label].append(cols)
    records = {row.pop("key"): row for row in data}
    assert len(records) == len(data)
    for row in data:
        del row["ns"]
    return seal[0], events, records


def project(a, b):
    def find(choices, seq=b):
        return [z for z in seq if z[0] in choices.split()]

    def get(tag, seq=b):
        (z,) = find(tag, seq)
        return z

    # Compare old stream literally including all shallow hits, every parent,
    # all finalist identities, random states and the prior selection.
    prefix = [v for v in a if v[0] not in ("winner", "ready")]
    assert prefix == [v for v in b if v[0] not in ("winner", "ready", "additional")]
    assert get("random")[1] == get("prior")[1] and get("winner", a)[1:] == get("ready", a)[1:]
    changed = find("changed")
    if changed:
        assert not find("ready additional") and changed[0][1:] == get("winner", a)[1:]
    else:
        assert get("ready") == get("ready", a)
    identities, classes = {}, {}

    def item(row):
        ident, proof = row[-2:]
        k = classes.setdefault(proof, len(classes))
        u, c = identities.setdefault(ident, (len(identities), k))
        assert c == k
        return u

    def rated(z):
        return [item(z), int(z[2])]

    def mask(z):
        return int(z[6]) + 2 * int(z[7])

    pool = find("first hit", b[: b.index(get("bred"))])
    sig = {k: i for i, k in enumerate(sorted({int(z[1]) for z in pool}))}
    offers = []
    for z in pool:
        assert not mask(z)
        offers.append([*rated(z), int(z[3]), sig[int(z[1])], int(z[0] == "hit")])
    first = find("base mid ordinary protected refill defer fold")
    flags = dict(base=0, mid=1, ordinary=2, protected=3, refill=4, defer=5, fold=6)
    requests = [[flags[z[0]], item(z)] for z in first if not mask(z)]
    answer = {z[-1]: z for z in find("paid")}
    assert len(answer) == len(find("paid"))
    calls = find("fresh same startdeep")
    assert len(calls) == len(answer) == len({z[-1] for z in calls})
    for z in calls:
        assert answer[z[-1]][2:10] == z[2:10]
    paid = [[item(z), mask(z), int(z[0] == "same")] for z in calls]
    # Claim no inter-class savings here. Charge the previous class-overlap
    # check independently, with its own saved shallow and suffix components.
    prior = get("prior")
    assert list(map(int, get("proof")[1:])) == [len(paid), len(requests)]
    outside = [mask(z) for z in find("outside")]
    before = get("winner", a)
    winner = get("winner")
    additional = find("additional")
    expected = before
    for z in additional:
        if int(z[2]) > int(expected[2]):
            expected = z
    assert winner[1:] == expected[1:]
    # A replaced action table is an invalidation, even if gene IDs collide.
    runs = [[*rated(z), mask(z)] for z in additional]
    old, new = rated(before), rated(winner)
    return dict(
        keys=[v[1] for v in identities.values()],
        offers=offers,
        requests=requests,
        paid=paid,
        held=list(map(int, prior[2:])),
        outside=outside,
        invalid=bool(changed),
        before=old,
        after=new,
        runs=runs,
        original=digest(prefix),
    )


def rows():
    for tag in names:
        h, a, x = observed(tag, "a0")
        g, b, y = observed(tag, "a2")
        assert h == g and set(x) == set(y)
        skip = a.pop("skip", [])
        assert skip == b.pop("skip", []) and set(a) == set(b) <= set(x)
        assert all(z[1:5] == ["0", "0", "1", "29"] for z in skip)
        assert not set(x) & {r[0] for r in skip}
        stats = Counter()
        stats["accepted_before"] = stats["accepted_after"] = 0
        stats["nodes"] = stats["reviews"] = stats["top"] = stats["changes"] = 0
        others = []
        examples = []
        for key in x:
            u, v = x[key], y[key]
            assert all(
                u[k] == v[k]
                for k in (
                    "nodes",
                    "round",
                    "seat",
                    "reviews",
                    "pre_rng",
                    "rng",
                    "built",
                    "via",
                    "target",
                    "mission",
                )
            )
            assert u["built"] == "1"
            if u["reviews"] == "0":
                assert u["rng"] == u["pre_rng"]
            assert 0 <= int(u["nodes"]) <= 96
            stats["nodes"] += int(u["nodes"])
            stats["reviews"] += int(u["reviews"])
            stats["top"] = max(stats["top"], int(u["nodes"]))
            for z, stage in ((u, "before"), (v, "after")):
                assert z["ok"] == ("-1" if z["command"] == "-" else "1")
                stats["accepted_" + stage] += int(z["ok"] == "1")
            switched = u["command"] != v["command"]
            assert switched or u == v
            if key not in a:
                assert not switched
                others.append(digest(v))
                continue
            row = project(a[key], b[key])
            assert not switched or row["before"] != row["after"]
            if switched:
                stats["changes"] += 1
                fields = (
                    "unit src stop dst command ok hp opp opp_hp self other claimed target s1 s2 total".split()
                )
                row["difference"] = [{k: r[k] for k in fields} for r in (u, v)]
            row["result"] = [digest(u), digest(v)]
            examples.append(row)
        yield dict(
            sample=tag,
            eligible=len(x),
            skipped=len(skip),
            outside=len(others),
            results=digest(sorted(others)),
            actual=dict(stats),
        )
        yield from sorted(examples, key=lambda z: z["original"])


records = list(rows())
with (dest / "records227.jsonl").open("x", encoding="utf8", newline="\n") as f:
    for r in records:
        f.write(json.dumps(r, separators=(",", ":")) + "\n")
print(len(records))
