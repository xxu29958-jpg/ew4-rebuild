"""Build an anonymous, decision-local comparison from read-only study records.

Arguments: proof directory of #227, observation directory of #228, new JSON file.
The independent verifier needs only the output, not the private source files.
"""

from pathlib import Path
from collections import defaultdict, Counter
import sys
import hashlib
import json
import csv

if not __debug__:
    raise RuntimeError("assertions required")
proof, root, output = map(Path, sys.argv[1:])


def fields(f):
    return list(csv.DictReader(f.read_text("utf8").splitlines(), delimiter="\t"))


def digest(v):
    return hashlib.sha256(json.dumps(v, separators=(",", ":")).encode()).hexdigest()


def traces(f):
    d = defaultdict(lambda: defaultdict(list))
    for s in f.read_text("utf8").splitlines():
        k, t, *row = s.split("\t")
        d[k][t].append(row)
    return d


def codes(a):
    return tuple(map(int, a[9].rstrip(",").split(",")))


def value(a):
    return list(map(int, a[1:9]))


def action(t):
    return [
        int(t[k])
        for k in "seat unit command src dst opp_country opp_id self_loss other_loss splash claims cities ports".split()
    ]


def hand(k, mode):
    path = root / "world" / (k + "-" + mode)
    a = fields(path / "actual.tsv")
    (end,) = [
        r.split("\t") for r in (path / "actual.log").read_text("utf8").splitlines() if r.startswith("END\t")
    ]
    assert end[1] == "round_boundary" and int(end[5]) == 0
    moves = [action(t) for t in a if t["accepted"] == "1"]
    assert len(moves) == int(end[3]) == int(end[4]) and len(a) == int(end[2])
    assert not any(t["accepted"] == "0" for t in a)
    mine = [r for r in moves if r[0] == moves[0][0]]
    later = moves[len(mine) :]
    assert not any(t[0] == moves[0][0] for t in later)
    return dict(
        steps=len(a),
        accepted=len(moves),
        nodes=max(int(t["nodes"]) for t in a),
        national=sum(int(t["reviews"]) for t in a),
        own=mine,
        later=digest(later)[:20],
        later_attacks=sum(t[2] == 3 for t in later),
        against=[t for t in later if t[2] == 3 and t[5] == moves[0][0]],
        end=hashlib.sha256((path / "end.ew4save").read_bytes()).hexdigest()[:20],
    )


features = {}
actors = {}
initial = {}
for group in ("wait", "build", "check", "native", "roots"):
    initial.update((v["key"], v) for v in fields(proof / (group + "a2.tsv")))
    features.update((k, v) for k, v in traces(proof / (group + "a2.log")).items() if "start" in v)
for name in ("duet", "isolated"):
    data = traces(root / "trace" / f"{name}.log")
    for k, row in data.items():
        if "projection" in row:
            assert row["menu"] == features[k]["menu"] and row["first"] == features[k]["first"]
            actors[k] = row["projection"]
            features[k] = row
actual = {v["key"]: v for v in fields(root / "valid/projection.tsv")}
after = traces(root / "valid/projection.log")
pair = traces(root / "swap/union.log")
checkset = {v["key"]: v for v in fields(root / "reach/scope.tsv")}
assert set(checkset) == set(initial)
assert all(k in actors for k in set(features) if int(checkset[k]["count"]))
totals = Counter()
for row in checkset.values():
    for name in ("visible", "count", "iso", "plus", "minus", "gear"):
        totals[name] += int(row[name])
    if int(row["count"]):
        totals["affected"] += 1
report = dict(
    eligible=len(initial),
    tactics=len(features),
    seen=totals,
    projections=sum(int(checkset[k]["count"]) > 0 for k in features),
    cases=[],
)
used = set()
for k in sorted(actual):
    before, now = features[k], after[k]
    a, b = initial[k], actual[k]
    for item in ("start", "menu"):
        assert before[item] == now[item]
    for item in ("pre_rng", "rng", "nodes"):
        assert a[item] == b[item]
    control = {i: list(map(int, x)) for i, x in enumerate(actors.get(k, []))}
    changes = []
    for i, y in enumerate(now["projection"]):
        y = list(map(int, y))
        if not control:
            assert y[8] == y[9]
            continue
        x = control[i]
        assert x[:8] + x[9:] == y[:8] + y[9:]
        if x[8] != x[9]:
            changes.append([x[0], x[4], x[6], x[7], x[8], x[9], y[8], x[12]])
    if control:
        assert len(control) == len(now["projection"])

    def row(f, t):
        return [value(f["winner"][0]), t["command"], t["ok"], int(t["unit"])]

    data = dict(
        changes=changes,
        menu=[[len(f["menu"]), digest(f["menu"])[:20]] for f in (before, now)],
        result=[row(before, a), row(now, b)],
        first=before["first"] == now["first"],
        paid=before["paid"] == now["paid"],
        search_rng=before["random"] == now["random"],
        settled_rng=a["end_rng"] == b["end_rng"],
        plan=a["plan_sha"] == b["plan_sha"],
        end=a["end_sha"] == b["end_sha"],
    )
    if k in pair and "valuation" in pair[k]:
        used.add(k)
        assert all(c[0] == 2 for c in changes)
        trials = pair[k]["valuation"]
        keys = [codes(t) for t in trials[::2]]
        assert keys == list(
            dict.fromkeys(codes(t) for g in (before, now) for t in g["paid"] + g["winner"] + g["mid"])
        )
        values = []
        for i, x in enumerate(keys):
            p, q = trials[2 * i : 2 * i + 2]
            assert codes(p) == codes(q) == x
            values.append([value(p), value(q)])
        for index, f in enumerate((before, now)):
            for t in f["paid"] + f["winner"]:
                assert values[keys.index(codes(t))][index] == value(t)
        left, right = ([codes(r) for r in g["first"]] for g in (before, now))
        prefix = next(
            (i for i, (a1, a2) in enumerate(zip(left, right)) if a1 != a2), min(len(left), len(right))
        )
        data.update(
            observed=[hand(k, "prior"), hand(k, "phase")],
            scored=values,
            orders=keys,
            prefix=prefix,
            seen_first=[[codes(g["winner"][0]) in side for g in (before, now)] for side in (left, right)],
            selected=[keys.index(codes(g["winner"][0])) for g in (before, now)],
            paid_list=[[keys.index(codes(t)) for t in g["paid"]] for g in (before, now)],
            trial_replies=[[int(n) for n in r] for r in pair[k]["second"]],
        )
        trial = hand(k, "frozen")
        assert trial == data["observed"][1]
        for name in ("actual.tsv", "end.ew4save"):
            assert (root / "world" / (k + "-phase") / name).read_bytes() == (
                root / "world" / (k + "-frozen") / name
            ).read_bytes()
        data["routes"] = [
            [int(v["to"]), int(v["actual"]), int(v["override"]), v["path"]]
            for v in fields(root / "reach/open.tsv")
            if v["key"].startswith(k + "-") and v["departed"] == "-1" and v["limited"] == "0"
        ]
    path = root / "feedback" / k
    if path.is_dir():
        profiles = {}
        for line in (path / "actual.log").read_text("utf8").splitlines():
            if line.startswith("OBSERVED\t"):
                _, i, side, uid, *r = line.split("\t")
                profiles[int(i), int(uid)] = list(map(int, r))
        data["own_end"] = []
        for role, uid, *_ in changes:
            if role == 2:
                continue
            settled = profiles.get((1, uid))
            moves = [
                action(t)
                for t in fields(path / "actual.tsv")
                if t["accepted"] == "1" and int(t["unit"]) == uid
            ]
            data["own_end"].append([uid, profiles[0, uid], settled, moves])
    report["cases"].append(data)
assert used == {k for k in actual if actual[k]["command"] != initial[k]["command"]}
report["held"] = [list(map(int, list(v.values())[1:])) for v in fields(root / "world/held.tsv")]
report["paired"] = [s.split("\t") for s in (root / "reach/paired.tsv").read_text().splitlines()]
report["vacancies"] = [
    [int(v[k]) for k in ("id", "from", "to", "actual", "forecast", "departed", "unit", "limited")]
    + [v["path"]]
    for v in fields(root / "reach/result.tsv")
    if v["key"] == "w1-340_trial"
]
with output.open("x", encoding="utf8", newline="\n") as f:
    json.dump(report, f, separators=(",", ":"))
    f.write("\n")
