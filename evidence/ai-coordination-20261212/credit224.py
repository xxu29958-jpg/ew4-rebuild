"""Verify the zero-credit witnesses against the stored 223 prefix.
With no arguments use only public receipts. Private reduction takes
capture224, turn223, turn224 and a new output path. No save paths emitted.
"""

from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
import json
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from record223 import read, fields, part
from verify223 import ledger, expand
from strategy_lab.batches import compare_reuse, integer_risk


def lines(filename):
    return list(map(json.loads, (here / filename).read_text("utf8").splitlines()))


def fingerprint(data):
    return sha256(json.dumps(data, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def base(row):
    return expand(row["base"], row["split"])


def key(row):
    return row["group"] + "-" + str(row["index"])


def status(row):
    t = base(row)
    if not t[3][-1][-1]:
        return "partial" if len(t[3]) > len(row["base"][3]) else "prior_failure"
    if t[1] == 64:
        return "horizon"
    k = sum(e[0] == 4 and e[2] == 0 and e[9] < 0 for e in t[2])
    r = 96 - t[2][-1][4]
    return "opening" if r == k else "insufficient" if r < k else "constant"


def diff(a, b):
    # Store only the changed tail of the billing stream.
    common = 0
    while common < len(a[2]) and common < len(b[2]) and a[2][common] == b[2][common]:
        common += 1
    changes = [r for p, r in zip(a[0], b[0], strict=True) if p != r]
    if not changes and a == b:
        return None
    return [changes, b[1], common, b[2][common:], b[3][len(a[3]) - 1 :]]


def restored(a, d):
    if d is None:
        return a
    changes, n, common, events, tail = d
    roots = {r[0]: r for r in a[0]}
    for r in changes:
        assert r[0] in roots
        roots[r[0]] = r
    return [list(roots.values()), n, a[2][:common] + events, a[3][:-1] + tail]


def commands(earlier, latest, k, plans):
    old = earlier / f"after-{k}.raw"
    if not old.exists():
        old = latest / f"before-{k}.raw"
    arms = []
    for path, plan in zip([old, latest / f"after-{k}.raw"], plans, strict=True):
        turn = defaultdict(list)
        for line in path.read_text("utf8").splitlines():
            tag, s, *v = line.split("\t")
            assert s == k
            turn[tag].append(v)
        (country,) = turn["N"]
        assert [int(x) for x in country[4:6]] == [plan[2][-1][4], next(r[0] for r in plan[0] if r[-1])]
        country[4] = ""
        v = [r for r in turn.pop("Q") if int(r[2])]
        rows = {int(r[1]): r for r in v}
        _, support = ledger(k, plan, True, resolves_at_limit=bool(arms))
        for i, _, *st in plan[0]:
            r = rows.pop(i)
            assert [int(r[j]) for j in (4, 5, 12, 6, 7, 8)] == st
            assert tuple(map(int, r[9:11])) == integer_risk(support.values[i])
        assert not rows
        arms.append(dict(turn))
    a, b = arms
    assert a == b
    z = [p for p in b["Z"] if len(p) == 2]
    return dict(
        paired=list(map(fingerprint, arms)),
        turn=b["I"][0][3],
        seat=b["I"][0][2],
        country=b["I"][0][-1],
        end=b["F"][0],
        steps=len(z),
        rng=fingerprint(z),
        directive=[list(map(int, p[1:4])) for p in b.get("D", ())],
        assigned=[list(map(int, p[11:13] + p[18:21])) for p in b.get("R", ())],
        issued=[list(map(int, [p[0], p[20], p[18], p[19], p[21]])) for p in b.get("P", ()) if p[20] != "-1"],
        actual=[list(map(int, p)) for p in b.get("A", ())],
    )


def reduce(folder, earlier, latest):
    prev = {key(r): r for r in lines("draws223.jsonl")}
    for tag in ("roots", "omit", "play", "historical"):
        reference = read(folder / (tag + "-ref.raw"))
        actual = read(folder / (tag + "-new.raw"))
        assert reference.keys() == actual.keys()
        for index, v in actual.items():
            k = tag + "-" + index
            a = base(prev[k])
            b, c = fields(v), fields(reference[index])
            assert part(v, "EFFECT") == part(reference[index], "EFFECT")
            z = [[name, *map(int, values)] for name, *values in part(reference[index], "ZERO")]
            record = dict(
                key=k,
                prior=fingerprint(a),
                active=diff(a, b),
                control=diff(b, c),
                zero=z,
                support=[list(map(int, r[:4])) for r in part(v, "EFFECT")],
            )
            assert b == restored(a, record["active"]) and c == restored(b, record["control"])
            if (latest / f"after-{k}.raw").exists():
                record["turns"] = commands(earlier, latest, k, [a, b])
            yield record


def check_turn(t, stats):
    assert t["paired"][0] == t["paired"][1]
    f = t["end"]
    assert f[1] == "advanced" and int(f[5]) == len(t["actual"]) and f[6] == "0"
    for row in t["assigned"]:
        assert row[:2] == [1, 1] and row[2:] in t["directive"]
    for a, b in zip(t["issued"], t["actual"], strict=True):
        assert a[0] + 1 == b[0] and a[1:] == b[1:5] and b[5] == 1
    stats.update(
        turns=1,
        directives=len(t["directive"]),
        reserves=len(t["assigned"]),
        actions=len(t["actual"]),
        rng=t["steps"],
        strikes=sum(q[1] in (3, 10) for q in t["actual"]),
    )


def verify(records):
    prev = {key(r): r for r in lines("draws223.jsonl")}
    paired = set()
    stats = defaultdict(Counter)
    common = Counter()
    active = {}
    for r in records:
        k = r["key"]
        row = prev[k]
        assert k not in paired
        paired.add(k)
        a = base(row)
        assert fingerprint(a) == r["prior"]
        b = restored(a, r["active"])
        c = restored(b, r["control"])
        active[k] = b
        left, x = ledger(k, a, True)
        right, y = ledger(k, b, True, resolves_at_limit=True)
        control, z = ledger(k, c, False)
        change = compare_reuse(left, right)
        contrast = compare_reuse(right, control)
        assert change.preserved and not change.changed_choice and change.saved == 0
        assert contrast.preserved and not contrast.changed_choice and contrast.saved == 0
        assert y.values == z.values and b[3] == c[3] and b[1] == c[1]
        assert {i: v for i, *v in r["support"]} == {i: [len(v)] * 3 for i, v in y.values.items()}
        assert all(p[:2] + p[4:] == q[:2] + q[4:] for p, q in zip(b[0], c[0], strict=True))
        assert all(p[3] <= q[3] for p, q in zip(a[0], b[0], strict=True))
        kind = status(row)
        if kind not in ("partial", "opening"):
            # The later reservation can move a local ceiling by one.
            # Nothing else about an already successful row may change.
            assert a[:2] == b[:2] and a[3] == b[3]
            for p, q in zip(a[2], b[2], strict=True):
                assert p[:5] + p[6:] == q[:5] + q[6:] and 0 <= q[5] - p[5] <= 1
        money = b[2][-1][4] - a[2][-1][4]
        saved = c[2][-1][4] - b[2][-1][4]
        assert min(money, saved) >= 0 and 0 <= b[1] - a[1] <= 1
        got = b[1] > a[1]
        assert not got or b[2][-1][4] == 96
        out = stats[row["group"]]
        out.update(
            inputs=1,
            more=got,
            fees=money,
            failed_extra=0 if got else money,
            saved=saved,
            gained_votes=len(y.eligible) if got else 0,
            changed_score=sum(p[6] != q[6] for p, q in zip(a[0], b[0])),
        )
        out[kind] += 1
        lookup = {(e[2], e[1]): e for e in c[2] if e[0] == 4}
        nonempty = False
        for t, d, i, cur, cut, count in r["zero"]:
            assert cur == 96 and t in ("R", "C", "F") and cut in (0, 1)
            e = lookup[d, i]
            assert e[4] == 96 and e[9] == -1
            if cut:
                assert not e[8] and not c[3][-1][-1]
            out[t + str(cut)] += 1
            if t == "R" and not cut and count:
                nonempty = True
                out["nonempty"] += 1
        assert (got or nonempty or k == "roots-8") == ("turns" in r)
        if "turns" in r:
            check_turn(r["turns"], common)
    for k, r in prev.items():
        if k not in paired:
            assert status(r) not in ("partial", "opening")
            active[k] = base(r)
    for row in lines("original221.jsonl"):
        paired_roots = []
        for tag, arm in zip(("omit", "roots"), row["arms"], strict=True):
            k = tag + "-" + str(row["index"])
            before = {p[0]: p for p in arm["roots"] if p[2] and not p[3]}
            votes = {
                before[i][-1]: (active[k][1] if phase == 3 else 0)
                for i, _, _, _, phase, *_ in active[k][0]
                if i in before
            }
            assert len(votes) == len(before)
            paired_roots.append(votes)
        x, y = paired_roots
        assert x.keys() == y.keys()
        common.update(
            ordinary=len(x),
            lost=sum(max(0, x[i] - y[i]) for i in x),
            reverse=sum(max(0, y[i] - x[i]) for i in x),
        )
    return {g: dict(s) for g, s in stats.items()} | dict(common=dict(common))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    if len(sys.argv) == 5:
        rows = list(reduce(*map(Path, sys.argv[1:4])))
        print(verify(rows))
        with Path(sys.argv[4]).open("x", encoding="utf8", newline="\n") as f:
            for item in rows:
                f.write(json.dumps(item, separators=(",", ":")) + "\n")
    elif len(sys.argv) == 1:
        print(verify(lines("credit224.jsonl")))
    else:
        raise ValueError("expected 0 or 4 arguments")
