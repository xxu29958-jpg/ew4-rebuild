"""Verify the existing #95 data, without regenerating games or relying on private saves."""
from collections import Counter, defaultdict
import csv
from pathlib import Path

BASE = Path(__file__).resolve().parent


def rows(name):
    with (BASE / ("parents52-" + name + ".tsv")).open(encoding="utf-8", newline="") as src:
        return list(csv.DictReader(src, delimiter="\t"))


def pairs(items, fields):
    groups = defaultdict(dict)
    for r in items:
        key = tuple(r[k] for k in fields.split())
        assert r["arm"] not in groups[key]
        groups[key][r["arm"]] = r
    for pair in groups.values():
        assert set(pair) == {"0", "1"}
        yield pair["0"], pair["1"]


def distinct_paid(r):
    keys = r["paid"].split("|")
    assert keys.pop() == ""
    assert len(set(keys)) == len(keys) == int(r["deep"]) == int(r["unique"])
    return set(keys)


def summed(table, names):
    return tuple(sum(int(x[k]) for x in table) for k in names.split())


def main():
    assert __debug__, "Run Python without -O"
    tests = rows("tests")
    assert len(tests) == 80
    names = [{x["test"] for x in tests if x["build"] == v} for v in ("ON", "OFF")]
    assert names[0] == names[1] and len(names[1]) == 40 and "oep-tactics" in names[0]
    assert len(rows("regressions")) == 3
    assert rows("properties")[0]["cases"] == "22720"
    cuts = list(pairs(rows("cuts"), "key"))
    assert len(cuts) == len({x["sha256"] for x, _ in cuts}) == 88
    for a, b in cuts:
        for k in "sha256 off_row seat target sector mission anchor nodes reviews pre_rng rng".split():
            assert a[k] == b[k], (a["key"], k)
        for x in (a, b):
            assert x["plain"] == x["instrumented"] and x["pre_rng"] == x["rng"]
            assert x["ok"] in ("-1", "1") and int(x["nodes"]) <= 96
            assert (x["command"] == "-") == (x["ok"] == "-1")
    assert sum(a["command"] != b["command"] for a, b in cuts) == 7
    assert sum(a["end_rng"] != b["end_rng"] for a, b in cuts) == 3
    assert [sum(r["ok"] == "1" for r in v) for v in zip(*cuts)] == [71, 71]
    stats = defaultdict(Counter)
    dims = defaultdict(Counter)
    for a, b in pairs(rows("comparisons"), "group case"):
        group = a["group"]
        for k in "country source seed actors enemies surge order".split():
            assert a[k] == b[k]
        old, new = distinct_paid(a), distinct_paid(b)
        assert len(old - new) == int(b["lost"]) and len(new - old) == int(b["added"])
        for x in (a, b):
            cap = 7 if int(x["actors"]) > 3 else 10
            assert int(x["replays"]) + 1 == int(x["deep"]) <= cap
            assert int(x["ply1"]) + int(x["replays"]) <= 64
            assert max(int(x[k]) for k in ("ply2", "ply3")) <= int(x["deep"])
            assert int(x["cycles"]) in (0, 5)
        assert all(int(b[k]) == 0 for k in ("exact", "effective", "stale", "parents"))
        st = stats[group]
        st["cases"] += 1
        st["plans"] += any(a[k] != b[k] for k in ("kind", "src", "step", "dst"))
        st["gain"] += int(a["rank"]) < int(b["rank"])
        st["loss"] += int(a["rank"]) > int(b["rank"])
        st["mixed"] += int(a["effective"]) > 0
        st["stale"] += int(a["stale"]) > 0
        st["exact"] += int(a["exact"]) > 0
        st["before"] += int(a["deep"])
        st["after"] += int(b["deep"])
        st["cycles"] += int(b["cycles"])
        for name in ("elite", "half"):
            trace = b[name].split(",") if b[name] != "-" else []
            assert len(trace) == int(b["cycles"])
            for abc in trace:
                assert len(abc) == 3 and abc[0] <= abc[2], (group, a["case"], abc)
                dims[group][name] += abc[0] > abc[1]
    outcome = sum((stats[g] for g in ("31", "66", "116")), Counter())
    assert outcome == Counter(cases=1091, mixed=575, stale=588, exact=393, gain=57,
                              loss=53, plans=123, before=5410, after=5748, cycles=5145)
    assert sum((dims[g] for g in ("31", "66", "116")), Counter()) == Counter(elite=398, half=392)
    assert stats["board"]["cases"] == 96 and stats["cut"]["cases"] == 38
    gu = list(pairs(rows("seeds"), "round actors"))
    assert len(gu) == 64
    for a, b in gu:
        assert a["seeds"] == a["fields"] == b["seeds"] == b["fields"] == "1"
        assert all(a[k] == b[k] for k in "seed rank total src step dst kind selected".split())
    assert sum(int(x["selected"]) for x, _ in gu) == 17
    opener = defaultdict(list)
    for r in rows("openers"):
        opener[r["arm"], r["id"]].append(r)
    assert len(opener) == 31
    for key, items in opener.items():
        first = items[0]
        assert first["degraded"] == first["conditional"] == first["visible"] == "1"
        assert first["reachable"] == first["live"] == "0" and int(first["occupant"]) > 0
        assert first["ply1"] == items[-1]["prefix"]
        if key[0] == "1":
            actual = next(x for x in items if x["chosen"] == "1")
            assert actual["source"] == actual["returned"] and actual["accepted"] == "1"
    assert Counter(v[0]["land_side"] for k, v in opener.items() if k[0] == "1") == {"1": 11, "2": 6}
    assert len(list(pairs(rows("bavaria"), "key"))) == 4
    assert [x["unit"] for x in rows("innsbruck") if x["cities"] == "1"] == ["5", "5"]
    for r in rows("japan"):
        if r["site"] == "14456" and int(r["tick"]) >= 1117:
            assert r["legal"] == r["entry_threat"] == "1" and int(r["num_legal"]) == 17
    jp = {r["tick"]: r for r in rows("japan-cards")}
    assert int(jp["1096"]["upkeep1"]) == int(jp["1117"]["upkeep"]) == 359
    for k in ("1117", "1172"):
        r = jp[k]
        assert r["fed"] == "0" and r["purchased"] == "1" and int(r["money0"]) - int(r["money1"]) == 60
        assert sum(int(r[c]) for c in ("income", "cap", "slack")) == 361 < int(r["upkeep1"]) == 363
    moves = defaultdict(list)
    for m in rows("moves"):
        assert int(m["tick"]) + 1 == int(m["settled"])
        assert m["accepted"] == m["rng_queue"] == "1"
        if m["command"] == "1":
            assert m["uid_match"] == "1"
        moves[m["case"], m["arm"]].append(m)
    windows = rows("windows")
    assert len(windows) == len(moves) == 24
    for a, b in pairs(windows, "case"):
        assert a["start_sha"] == b["start_sha"]
    for r in windows:
        assert r["end"] == "round_boundary" and int(r["max_nodes"]) <= 96
        xs = moves[r["case"], r["arm"]]
        assert int(r["submitted"]) == len(xs) == int(r["settled"])
        fights = [x for x in xs if x["command"] in ("3", "10")]
        seen = defaultdict(set)
        linked = 0
        for x in fights:
            u, v = x["seat"], x["opp_country"]
            identities = {x["unit"], x["opp_id"]}
            linked += int(bool(identities.intersection(seen.get((v, u), set()))))
            seen[u, v].update(identities)
        assert linked == int(r["shared_unit"]) and len(fights) == int(r["strikes"])
        assert sum((v, u) in seen and u < v for u, v in seen) == int(r["opposed"])
        assert summed(xs, "claims cities self_loss other_loss") == summed([r], "claims cities direct_loss inflicted")
    for arm, expected in (("0", (1469, 171, 18, 44, 4, 91, 0)), ("1", (1451, 157, 18, 41, 4, 91, 0))):
        section = [x for x in windows if x["arm"] == arm and x["group"] == "paired"]
        assert summed(section, "settled strikes opposed shared_unit cities reviews seeded") == expected
    print("Verified 88 cuts, 96 boards, 1091 matched calls, 64 G/U seeds and 12 paired continuations.")
    print("The tables do not establish a general playing-strength benefit or a completed 24-hour run.")


if __name__ == "__main__":
    main()
