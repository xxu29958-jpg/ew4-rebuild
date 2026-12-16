"""Audit fresh suffixes at the real handoff and through the next player stop.
No arguments: check public receipts. Local reduction: give the folders with turns
218, 221 and 223, and a new destination for the receipts. Do not copy saves.
"""

from collections import Counter, defaultdict
from pathlib import Path
from hashlib import sha256
import json
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from verify223 import expand, ledger
from strategy_lab.batches import integer_risk


def digest(x):
    return sha256(json.dumps(x, separators=(",", ":")).encode()).hexdigest()


def ints(x):
    return list(map(int, x))


def public():
    for line in (here / "draws223.jsonl").read_text("utf8").splitlines():
        row = json.loads(line)
        if row["group"] == "omit":
            continue
        k = row["group"] + "-" + str(row["index"])
        a = row["base"]
        b = expand(a, row["split"])

        def check(data):
            c = next(r[0] for r in data[0] if r[-1])
            low = min(e[7] for e in data[2] if e[0] == 4 and e[1] == c and e[2] < data[1] and e[8])
            return c, low

        first, before = check(a)
        last, after = check(b)
        if first != last or before > after or k in ("roots-0", "roots-8", "roots-10"):
            yield k, (a, b)


def capture(earlier, omitted, latest):
    def log(k, new):
        path = latest / ("after-" + k + ".raw")
        if not new:
            path = earlier / ("after-" + k + ".raw")
            if not path.exists():
                path = (
                    omitted / "turn" / (k.split("-")[1] + "-11.raw")
                    if k.startswith("roots-")
                    else latest / ("before-" + k + ".raw")
                )
        trial = defaultdict(list)
        for line in path.read_text("utf8").splitlines():
            tag, name, *fields = line.split("\t")
            assert k == name
            trial[tag].append(fields)
        return trial

    runs = defaultdict(lambda: defaultdict(list))
    for line in (latest / "owner-unchanged.raw").read_text("utf8").splitlines():
        tag, key, slot, *fields = line.split("\t")
        runs[key, int(slot)][tag].append(fields)
    geo = defaultdict(list)
    for line in (latest / "sites223.tsv").read_text("utf8").splitlines():
        key, *v = line.split("\t")
        geo[key].append(ints(v))

    def own(t):
        (i,) = t["I"]
        (f,) = t["F"]
        (n,) = t["N"]
        (x,) = t["X"]
        rng = [z for z in t["Z"] if len(z) == 2]
        rows = [ints(r[1:14]) for r in t["Q"] if int(r[2])]
        # Z normalizes tab separators, F hashes the unmodified words.
        # Compare each format across arms, never one against the other.
        assert len(f) == 10 and int(rng[-1][0]) + 1 == int(f[0])
        return dict(
            information=digest(t["I"]),
            version=int(i[1]),
            seat=int(i[2]),
            round=int(i[3]),
            country=i[-1],
            n=n[4:],
            x=x[1:],
            risk=rows,
            orders=[ints(p) for p in t["D"]],
            settled=[ints(p) for p in t["Z"] if len(p) != 2],
            assignments=t["R"],
            reserve_end=t["Y"],
            funds=[ints(p) for p in t["B"]],
            local=[ints(p) for p in t["L"]],
            issued=[ints([p[0], p[20], p[18], p[19], p[21]]) for p in t["P"] if p[20] != "-1"],
            held=[p[3:10] + p[15:17] for p in t["P"] if p[20] == "-1"],
            moves=[ints(p) for p in t["A"]],
            rng=[len(rng), digest(rng)],
            end=f[1:],
        )

    for k, _ in public():
        t, w = log(k, False), log(k, True)
        assert t.keys() == w.keys() and t["I"] == w["I"]
        assert all(t[j] == w[j] for j in t if j not in ("N", "Q", "X", "Z", "D", "H", "J", "P", "A", "F"))
        assert t["N"][0][:4] == w["N"][0][:4]
        a, b = own(t), own(w)
        different = {j: v for j, v in b.items() if v != a[j]}
        paired = [digest(a), digest(b)]
        e = dict(key=k, original=a, changes=different, sites=geo[k], paired=paired)
        if (k, 0) in runs:
            x, y = runs.pop((k, 0)), runs.pop((k, 1))
            for p in ("A", "N", "B"):
                assert x[p] == y[p]
            for p in ("I", "E", "F"):
                assert x[p][0][-1] == y[p][0][-1] or p == "F"
            assert x["F"][0][:-1] == y["F"][0][:-1]

            def same(v):
                return [[ints(p) for p in v["A"]], [ints(p) for p in v["N"]]]

            e["next"] = dict(
                shared=same(y),
                paired=[digest(same(x)), digest(same(y))],
                initial=ints(y["I"][0][1:5]),
                final=ints(y["E"][0][1:5]),
                end=y["F"][0][1:-1],
                states=[x["F"][0][-1], y["F"][0][-1]],
                random=[v["E"][0][-1] for v in (x, y)],
            )
        yield e
    assert not runs


def arm(t, plan, k, new, sites):
    run, support = ledger(k, plan, new)
    assert ints(t["n"][:2]) == [sum(run.decision.spent), run.decision.winner.key]
    expected = {r[0]: r[2:] for r in plan[0]}
    assert len(t["risk"]) == len(expected)
    for i, ok, _, cost, visits, horizon, total, winner, mean, tail, _, stage, _ in t["risk"]:
        assert ok and expected.pop(i) == [cost, visits, stage, horizon, total, winner]
        assert integer_risk(support.values[i]) == (mean, tail)
    assert not expected
    assert t["end"][0] == "advanced" and ints(t["end"][4:6]) == [len(t["moves"]), 0]
    for p, m in zip(t["issued"], t["moves"], strict=True):
        assert p[0] + 1 == m[0] and p[1:] == m[1:5] and m[5] == 1
        if m[1] == 4 and m[7] == 0:
            assert m[3] in sites and sites[m[3]][-1] == 1
    first, last = t["funds"]
    for f in [first, last]:
        budgets = {s: [g, i] for tick, s, g, i in t["local"] if tick == f[0]}
        assert all(min(b) >= 0 for b in budgets.values())
        for i in range(2):
            assert sum(r[i] for r in budgets.values()) == f[4 + i] <= f[1 + i]
            assert first[1 + i] - last[1 + i] == first[4 + i] - last[4 + i]
    for row in t["assignments"]:
        assert ints(row[11:13]) == [1, 1]
        assert row[1] == row[18] and [int(row[18]), int(row[19]), int(row[20])] in [
            r[1:4] for r in t["orders"]
        ]


def validate(records):
    source = dict(public())
    stats = Counter()
    for rec in records:
        k = rec["key"]
        old, new = source.pop(k)
        x = rec["original"]
        y = x | rec["changes"]
        assert [digest(x), digest(y)] == rec["paired"]
        assert rec["changes"].keys() <= {"n", "x", "risk", "orders", "settled", "issued", "moves", "end"}
        sites = {site: values for site, *values in rec["sites"]}
        for t, v, e in [(x, old, False), (y, new, True)]:
            arm(t, v, k, e, sites)
        changed = x["n"][1] != y["n"][1]
        assert changed == (x["end"] != y["end"]) == ("next" in rec) == (x["orders"] != y["orders"])
        assert x["end"][:-2] == y["end"][:-2]
        stats.update(
            cases=1,
            changed=changed,
            rng=x["rng"][0],
            directives=len(x["orders"]),
            assignments=len(x["assignments"]),
            actions=len(x["moves"]),
            different=x["moves"] != y["moves"],
            strikes=sum(m[1] in (3, 10) for m in x["moves"]),
            risk_rows=len(x["risk"]),
            forecast=x["x"][:15] != y["x"][:15],
            execution=x["x"][-2] != y["x"][-2],
            commitment=x["x"][-1] != y["x"][-1],
            oep_wait=sum(m[-2] == "oep_explicit_wait" for m in x["held"]),
            no_submit=len(x["held"]),
            held=len(x["held"]) - sum(m[0] == "production_or_macro" for m in x["held"]),
        )
        stats["v" + str(x["version"])] += 1
        if not changed:
            continue
        h = rec["next"]
        actions, orders = h["shared"]
        assert h["paired"] == [digest(h["shared"])] * 2
        assert h["random"][0] == h["random"][1] and h["states"][0] != h["states"][1]
        assert h["end"][0] == "player" and ints(h["end"][4:7]) == [
            len(actions),
            len(orders),
            sum(r[9] for r in orders),
        ]
        assert all(0 <= r[9] <= 96 for r in orders)
        strikes = [r for r in actions if r[3] in (3, 10)]
        back = [r for r in strikes if r[9] == x["seat"]]
        stats.update(
            other_actions=len(actions),
            other_reviews=len(orders),
            other_strikes=len(strikes),
            against_owner=len(back),
            owner_damage=sum(b[15] for b in back),
            peer_damage=sum(b[14] for b in back),
            board_changed=h["final"][-1] == 0,
            owner_directions_only=h["final"][1] == 1,
        )
    assert not source
    return stats


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    if sys.argv[1:]:
        dirs = list(map(Path, sys.argv[1:]))
        rows = list(capture(*dirs[:3]))
        print(validate(rows))
        with dirs[3].open("x", encoding="utf8", newline="\n") as f:
            for row in rows:
                f.write(json.dumps(row, separators=(",", ":")) + "\n")
    else:
        print(validate(map(json.loads, (here / "follow223.jsonl").read_text("utf8").splitlines())))
