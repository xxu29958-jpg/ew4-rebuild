"""Read the released measurements independently of the game and the C++ scheduler.
Default mode checks the public digests. --records checks a fresh paired extraction.
"""

import csv
import json
import math
import statistics
import sys
import hashlib
from collections import Counter
from pathlib import Path

if not __debug__:
    raise RuntimeError("assertions required")


def vector(items):
    # Components are reconstruction, reaction, continuation.
    return (len(items) - 1, sum(x & 1 != 0 for x in items), sum(x & 2 != 0 for x in items))


def under(a, b):
    return all(x <= y for x, y in zip(a, b, strict=True))


def audit(r):
    key = r["keys"]
    assert all(isinstance(x, int) and x >= 0 for x in key)
    assert sorted(set(key)) == list(range(max(key) + 1))
    assert all(0 <= v[0] < len(key) for v in [*r["offers"], *r["runs"], *r["paid"], r["before"], r["after"]])
    assert all(0 <= x < 7 and 0 <= y < len(key) for x, y in r["requests"])
    before = r["before"]
    raw = [i for stage, i in r["requests"] if stage <= 3]
    ordinary = [i for stage, i in r["requests"] if stage < 3]
    pilot = [i for stage, i in r["requests"] if stage == 0]
    assert len(pilot) == 1 and len(raw) <= 33 and pilot == raw[:1]
    guards = {key[i] for stage, i in r["requests"] if stage == 3}
    extra = {key[i] for stage, i in r["requests"] if stage >= 4}
    paid = {key[i]: mask for i, mask, _ in r["paid"]}
    assert len(paid) == len(r["paid"]) <= 33 and all(0 <= x <= 3 for x in paid.values())
    assert set(paid) == extra | {key[i] for i in raw}
    assert key[pilot[0]] == key[r["paid"][0][0]]
    assert all(s in (0, 1) for _, _, s in r["paid"])
    duplicate_tail = sum(int(m == 3 and same) for _, m, same in r["paid"])
    first, full = r["held"]
    assert first >= sum(h for *_, h in r["offers"]) and full == duplicate_tail
    assert len(r["outside"]) <= min(first, full)
    assert not r["invalid"] or (len(r["outside"]) and not r["runs"])
    cost = [paid[key[i]] for i in raw]
    strict = [paid[key[i]] for i in set(raw)]
    used = list(paid.values())
    spent = extra - {key[i] for i in ordinary}
    shared = guards & spent
    # One credit requires at least two distinct ordinary identities
    # with the complete outcome, including both future components.
    multiplicity = Counter(key[i] for i in set(ordinary))
    saved = sum(n - 1 for k, n in multiplicity.items() if paid[k] == 3)
    left = max(0, saved - len(spent))
    if left:
        assert len(paid) + left <= len(set(raw))
    charged = {key[i] for i in ordinary} | extra
    # Stable sorted history, without any bounded structure or early evictions.
    order = {}
    for i, rank, shallow, sig, hit in sorted(r["offers"], key=lambda z: (-z[1], -z[2], z[3])):
        assert hit in (0, 1)
        if key[i] not in charged:
            order.setdefault(key[i], i)
    shortlist = list(order.items())[:left] if not r["invalid"] else []
    expected = [i for k, i in shortlist if k not in guards]
    assert expected == [z[0] for z in r["runs"]]
    assert not set(key[i] for i in expected) & set(paid)
    got = before
    for i, rank, mask in r["runs"]:
        assert mask in range(4)
        used.append(mask)
        if rank > got[1]:
            got = [i, rank]
    assert got == r["after"]
    # Make no withdrawals from nested reuse. Even a class with a shared
    # suffix is charged as if each of its stages had been paid.
    base = vector(list(paid.values()))
    active = vector(used)
    assert under(active, vector(cost))
    tight = under(active, vector(strict))
    if not tight:
        assert not expected and active == base
    assert (r["result"][0] != r["result"][1]) == ("difference" in r)
    if "difference" in r:
        old, new = r["difference"]
        assert old["command"] != new["command"] and got != before and new["ok"] == "1"
        assert all(str(x["ok"]) == ("-1" if x["command"] == "-" else "1") for x in [old, new])
    t = Counter(
        choices=1,
        screen=len(r["offers"]),
        hits=sum(x[4] for x in r["offers"]),
        original=len(cost),
        classes=len(paid),
        old_aux=len(r["outside"]),
        guard_overlap=len(shared),
        old_strict_gap=not tight,
        allowance=left,
        pure_hit=len(shortlist) - len(expected),
        new=len(expected),
        active=bool(expected),
        improved=got != before,
        commands="difference" in r,
        changed_menu=r["invalid"],
        shared_tail=full,
    )
    for name, values in (("request", vector(cost)), ("price", active)):
        for j, v in enumerate(values):
            t[name + str(j)] = v
    return t


def check(path):
    total = Counter()
    buckets = {}
    bucket = None
    headers = {}
    roots = set()
    for line in path.read_text("utf8").splitlines():
        r = json.loads(line)
        if "sample" in r:
            tag = r["sample"]
            assert tag not in buckets
            bucket = buckets[tag] = Counter()
            headers[tag] = r
        else:
            assert bucket is not None
            assert all(len(sha) == 64 for sha in (r["original"], *r["result"]))
            roots.add(r["original"])
            bucket.update(audit(r))
    for k, t in buckets.items():
        n = headers[k]
        assert n["eligible"] == t["choices"] + n["outside"] and n["actual"]["top"] <= 96
        assert n["actual"]["changes"] == t["commands"]
        total.update(t)
    return dict(public_inputs=headers, events=dict(total), observed_prefixes=len(roots))


def timing(path):
    with path.open("r", encoding="utf8") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    assert len({(int(x["case"]), int(x["block"]), int(x["rep"])) for x in rows}) == len(rows)
    cases = sorted({int(x["case"]) for x in rows})
    assert len(rows) == len(cases) * 20
    assert all(0 <= int(x["block"]) < 4 and 0 <= int(x["rep"]) < 5 for x in rows)

    def mid(seq):
        return statistics.median(list(seq))

    def p95(seq):
        a = sorted(seq)
        return a[math.ceil(0.95 * len(a)) - 1]

    def points(a):
        return [round(mid(a) / 1e6, 3), round(p95(a) / 1e6, 3)]

    groups = {}
    for tag, selector in [
        ("all", lambda r: True),
        ("active", lambda r: r["changed_cost"] == "1"),
        ("other", lambda r: r["changed_cost"] == "0"),
    ]:
        pool = [r for r in rows if selector(r)]
        med = []
        info = {}
        for name, blocks in [("before", ("0", "3")), ("after", ("1", "2"))]:
            sub = [r for r in pool if r["block"] in blocks]
            ns = [int(x["ns"]) for x in sub]
            ids = sorted({x["case"] for x in sub})
            stats = {i: mid(int(x["ns"]) for x in sub if x["case"] == i) for i in ids}
            assert len(sub) == len(stats) * 10
            med.append(stats)
            info[name] = dict(
                ms=points(ns),
                Mcycles=points([int(x["cycles"]) for x in sub]),
                MiB=round(max(int(x["working"]) for x in sub) / 2**20, 3),
            )
        rel = [med[1][i] / v for i, v in med[0].items()]
        info.update(cases=len(rel), ratio=[round(mid(rel), 4), round(p95(rel), 4)])
        groups[tag] = info
    return groups


def receipts(data):
    groups = data["contracts"]
    assert sum(z["cases"] for z in groups.values()) == data["mutants"]["rows"] == 16796
    assert data["closed"]["cases"] == 8192
    assert all(z["count"] > 0 for z in data["mutants"]["results"].values())
    for g in [*data["relay"], data["supplement"]]:
        assert g["shared"] <= g["before"] <= g["budget"]
        assert 0 <= g["different_receipts"] <= g["reused_tails"] <= g["additional"]
        assert g["after"] - g["shared"] == 3 * g["additional"] - 2 * g["reused_tails"]
        assert g["after"] <= g["budget"]
        assert g["gains"] + g["losses"] <= g["switches"] <= g["active"] <= g["shifts"] - g["short"]
    for k, (x, y) in data["pairs"].items():
        assert x["round"] == y["round"] and x["player"] == y["player"]
        assert x["national"] == y["national"] and x["nodes"] == y["nodes"]
        assert max(x["max_nodes"], y["max_nodes"]) <= 96
        assert (x["end"] == y["end"]) == (k in ("c", "d"))
        if k in ("c", "d"):
            assert not x["different_orders"] and x["accepted"] == y["accepted"]
        if k == "b":
            assert len(x["different_orders"]) == 1 and x["different_orders"][0][0] == 1
        forecast = data["forecasts"][k]
        (ref,) = [x[1:] for x in forecast if x[0] == "refcheck"]
        (trial,) = [x[1:] for x in forecast if x[0] == "newcheck"]
        assert trial[0] > ref[0]
    # Focused regressions. A projected future may be feasible or fail in
    # the handover state. Keep both outcomes in fixtures, never in ranking.
    registry = {}
    for row in data["individual"]:
        token = (row["case"], row["arm"], row["id"], row["to"])
        assert token not in registry
        registry[token] = row["status"]
    orders = {}
    for z in data["joint"]:
        k = z["case"], z["arm"]
        s = orders.setdefault(k, {}).setdefault(z["sequence"], [])
        s.append(z["id"])
        assert z["status"] == registry[k + (z["id"], z["to"])]
        assert z["visible"] and z["current"] != z["side"]
        if z["status"] == 0:
            assert z["arrival"] == z["id"] and z["after_host"] == z["side"]
    for arm in (0, 1):
        for name, expected in [("a", 2), ("b", 6)]:
            assert len(set(map(tuple, orders[name, arm].values()))) == expected
    assert registry["b", 0, 186, 13098] == 7 and registry["b", 1, 186, 13098] == 0
    assert registry["a", 0, 130, 21771] == 0 and registry["a", 1, 130, 21771] == 6
    assert registry["a", 1, 131, 21554] == 7


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--records":
        print(json.dumps(check(Path(sys.argv[2])), sort_keys=True))
        return
    if len(sys.argv) != 1:
        raise ValueError("arguments")
    files = {
        "receipts227.json": "487d4f4f2f784bf720967c18bca2c646b8b7265a95ce2dff5564c7b8c127fc4b",
        "distribution227.txt": "e53a0dc30c06a193c92fb9882f7a98da904141aa66be6339e6364d44967a00be",
        "records227.jsonl": "0d40fba2b36a046ebb36ab37799b8800bac9dbba93c3f9a8117286940762dd8e",
        "timing227.tsv": "3806de9384f8be77d2a52c1292cad2071c514aaa57f303ed1b60e2d6cfe417d2",
    }
    path = Path(__file__).parent
    for f, h in files.items():
        assert hashlib.sha256((path / f).read_bytes().replace(b"\r\n", b"\n")).hexdigest() == h, f
    import runpy

    tables = json.loads((path / "receipts227.json").read_bytes())
    receipts(tables)
    extract = runpy.run_path(str(path / "losses227.py"))["extract"]
    check_public, _ = extract((path / "distribution227.txt").read_text("utf8").splitlines())
    assert check_public == tables["relay"][0]
    print(
        json.dumps(
            dict(**check(path / "records227.jsonl"), profile=timing(path / "timing227.tsv")), sort_keys=True
        )
    )


if __name__ == "__main__":
    main()
