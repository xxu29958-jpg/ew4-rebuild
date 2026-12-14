"""Verify the published #97 review ledger. No engine or original saves required."""
from pathlib import Path
from collections import Counter
import csv
import sys

root = Path(__file__).resolve().parent
countries = "fra gbr aus spa rus ned pru tur usa por swe chi mhr koi bav den nap che per mar jap kor sia sax pie egy alg sik vnm pap bur hai".split()


def rows(name):
    with (root / (name + ".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def key(r):
    return r["game"], int(r["seat"])


def read(table, arm):
    return [r for r in rows("renew56-" + table) if r["arm"] == arm]


def require_unique(items):
    result = {key(r): r for r in items}
    assert len(result) == len(items)
    return result


def total(items, col):
    return sum(int(r[col]) for r in items)


def verify():
    if not __debug__:
        raise RuntimeError("Use Python without -O")
    states = require_unique(rows("contact55-states"))
    groups = {"shortage": set(), "control": set(), "counterpart": set()}
    for r in rows("soak42-late"):
        k = r["game"], countries.index(r["country"])
        if r["surviving"] != "1" or r["wars"] != "100" or r["armed"] != "100" or states[k]["ai"] != "1":
            continue
        if k[0].startswith("g0022-") and k[1] == 4:
            groups["counterpart"].add(k)
        if int(states[k]["reserves"]) <= 0:
            continue
        combat = int(r["attacks"]) + int(r["received"])
        if not combat and r["food0"] == "100":
            groups["shortage"].add(k)
        elif combat and r["food0"] == "0":
            groups["control"].add(k)
    assert list(map(len, groups.values())) == [31, 48, 1]
    sample = set.union(*groups.values())
    assert len(sample) == 80 and len({g for g, _ in sample}) == 23
    if sys.argv[1:] == ["--seats"]:
        for game in sorted({g for g, _ in sample}):
            print(game, ",".join(str(i) for g, i in sorted(sample) if game == g))
        return
    assert not sys.argv[1:]
    seats = {arm: require_unique(read("seats", arm)) for arm in ("old", "new", "off_old")}
    for arm, table in seats.items():
        assert set(table) == sample
        for k, r in table.items():
            assert r["started"] == "0" and r["before"] == states[k]["reserves"]
            assert 0 < int(r["nodes"]) <= 96
            assert (r["status"], r["ok"]) in {("3", "1"), ("6", "-1")}
            assert all(len(r[s]) == 64 for s in ("battle", "strategy", "platform"))
    old, new = seats["old"], seats["new"]
    invariant = "started food_before food pressure troops broken pool before status kind src mid dst cmd from to card ok pre_draw_free battle strategy platform".split()
    diff = {k for k in sample if any(old[k][c] != new[k][c] for c in old[k] if c != "arm")}
    assert diff <= groups["shortage"]
    assert {(g[:5], i) for g, i in diff} == {("g0003", 9), ("g0022", 15), ("g0049", 9), ("g0070", 11)}
    assert all(old[k][c] == new[k][c] for k in sample for c in invariant)
    assert Counter(r["cmd"] for r in new.values()) == {"-1": 32, "13": 39, "1": 5, "3": 2, "4": 2}
    den = next(k for k in diff if k[1] == 15)
    assert (old[den]["primary"], new[den]["primary"]) == ("2908", "4857")
    retained = []
    for arm, nodes, root_count, assignments, blocked_count, bad_roots in (
            ("old", 6034, 766, 431, 26, 27), ("new", 6053, 762, 405, 0, 0)):
        table = seats[arm]
        assert (total(table.values(), "nodes"), total(table.values(), "roots"),
                total(table.values(), "after")) == (nodes, root_count, assignments)
        units, roots = read("units", arm), read("roots", arm)
        assert set(map(key, units)) == set(map(key, roots)) == diff
        assert len({(key(x), x["uid"]) for x in units}) == len(units)
        for k in diff:
            u = [x for x in units if key(x) == k]
            roots_k = [x for x in roots if key(x) == k]
            r = table[k]
            assert r["pressure"] == "4" and r["troops"] == r["broken"] == str(len(u))
            assert r["after"] == str(total(u, "current")) and r["status"] == "6"
            assert r["roots"] == str(len(roots_k)) and total(roots_k, "chosen") == 1
            winner = next(x for x in roots_k if x["chosen"] == "1")
            assert winner["id"] == r["chosen"] and winner["bindings"] == r["after"]
        assert all(u["morale"] == "-3" and u["current"] == u["tactical"] == u["selected"] for u in units)
        blocked = [u for u in units if u["current"] == "1" and u["src"] != u["new_target"]]
        assert len(blocked) == blocked_count
        assert all(u["status"] == "committed" for u in blocked)
        assert sum(r["feasible"] == "1" and int(r["nodes"]) > 0 and int(r["broken_away"]) > 0 for r in roots) == bad_roots
        retained.append({(key(u), u["uid"]) for u in units if u["current"] == "1" and u["src"] == u["new_target"]})
        actor = next(u for u in units if key(u) == den and u["uid"] == "2739")
        assert actor["old_target"] == "2908" and actor["src"] == "2477"
        assert (actor["eligible"], actor["old_eta"], actor["scored_mentions"]) == (
            ("1", "1", "5") if arm == "old" else ("0", "99", "0"))
    assert retained[0] == retained[1] and len(retained[0]) == 2
    manifest = rows("renew56-manifest")
    assert len(manifest) == 12
    for name in ("seats", "units", "roots"):
        off = [r for r in manifest if r["table"] == name and r["arm"].startswith("off_")]
        assert {r["arm"] for r in off} == {"off_old", "off_new"}
        assert len({(r["rows"], r["digest"]) for r in off}) == 1
    tests = rows("renew56-tests")
    passed = [{r["test"] for r in tests if r["mode"] == mode and r["result"] == "passed"} for mode in ("ON", "OFF")]
    assert len(tests) == 66 and len(passed[0]) == 33 and passed[0] == passed[1]
    print("23 archives, 80 reviews per arm, 26 -> 0 off-site, 2 retained on-site, same first action and RNG")
    print("OFF digests match; 33 passed test records per configuration")


if __name__ == "__main__":
    verify()
