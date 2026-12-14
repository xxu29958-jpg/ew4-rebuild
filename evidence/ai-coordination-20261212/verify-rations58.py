"""Check the public #98 data and draw lists without running the game."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import re

base = Path(__file__).resolve().parent


def rows(name):
    with (base / ("rations58-" + name + ".tsv")).open(encoding="utf8", newline="") as source:
        return list(csv.DictReader(source, delimiter="\t"))


def key(r):
    return r["sample"], int(r["seat"])


def index(records):
    result = {key(v): v for v in records}
    assert len(result) == len(records)
    return result


def digest(s):
    return re.fullmatch("[0-9a-f]{64}", s) is not None


def main():
    sources = index(rows("inputs"))
    assert len(sources) == 113 and all(digest(r["sha256"]) for r in sources.values())
    assert len({r["sha256"] for r in sources.values()}) == 69
    history = {}
    for fn in ("limit32-games.tsv", "soak42-games.tsv"):
        with (base / fn).open(encoding="utf8", newline="") as f:
            history.update((r["game"], r["terminal_sha256"]) for r in csv.DictReader(f, delimiter="\t"))
    assert len(history) == 78 and sum(k[0] in history for k in sources) == 97
    assert all(sources[k]["sha256"] == history[k[0]] for k in sources if k[0] in history)
    first = {k for k, r in sources.items() if r["first"] == "1"}
    assert len(first) == 34 and sum(k[0] in history for k in first) == 18
    assert all(sources[k]["round"] == "1000" for k in first if k[0] in history)

    raw = rows("manifest")
    hashes = {(r["mode"], r["arm"]): r["sha256"] for r in raw}
    assert len(raw) == len(hashes) == 8
    for r in raw:
        assert int(r["records"]) == (113 if r["mode"] == "category" else 34)
        assert digest(r["sha256"])
    for mode in ("first", "category"):
        assert hashes[mode, "old-disabled"] == hashes[mode, "new-disabled"]
    assert hashes["first", "before"] == hashes["first", "after"]
    assert hashes["category", "before"] == hashes["category", "old-disabled"]

    current = {}
    for arm in ("before", "after"):
        group = index([r for r in rows("category") if r["arm"] == arm])
        assert group.keys() == sources.keys()
        for k, r in group.items():
            assert r["room"] == sources[k]["room"]
            assert int(r["income"]) + int(r["imports"]) - int(r["upkeep"]) == int(r["room"])
            assert digest(r["land_draw"]) and digest(r["navy_draw"])
            assert r["navy_kind"] == "-1"
        paid = {k for k, r in group.items() if r["land_ok"] == "1"}
        assert len(paid) == 18
        over = {k for k in paid if int(group[k]["land_extra"]) > int(group[k]["room"])}
        assert len(over) == (6 if arm == "before" else 0)
        if arm == "before":
            violations = over
        current[arm] = group

    changed = {k for k in sources if current["before"][k]["land_card"] != current["after"][k]["land_card"]}
    assert len(changed) == 8 and violations <= changed and not (first & changed)
    for k in sources:
        a, b = current["before"][k], current["after"][k]
        assert all(a[f] == b[f] for f in a if f != "arm" and (k not in changed or not f.startswith("land_")))
        if k in changed:
            assert a["land_site"] == b["land_site"] and a["land_ok"] == b["land_ok"] == "1"

    draws = defaultdict(list)
    for r in rows("draws"):
        if int(r["card"]) < 33:
            draws[r["arm"], key(r)].append(r)
    assert len(draws) == 16
    assert sum(map(len, draws.values())) == 164
    assert sum(r["rank"] == "0" for pool in draws.values() for r in pool) == 39
    for k in changed:
        old, new = draws["before", k], draws["after", k]
        assert [(r["card"], r["upkeep"]) for r in old] == [(r["card"], r["upkeep"]) for r in new]
        assert any(int(r["rank"]) == 0 for r in new)
        for arm, group in (("before", old), ("after", new)):
            ref = current[arm][k]
            assert all(r["site"] == ref["land_site"] for r in group)
            for r in group:
                excluded = arm == "after" and int(r["upkeep"]) > int(ref["room"])
                assert (int(r["rank"]) == 0) == excluded
                assert r["rank"] != "1" or r["admitted"] == "1"
                assert r["rank"] != "0" or r["admitted"] == "0"
            pool = [r for r in group if r["admitted"] == "1"]
            assert all(int(r["finalists"]) == len(pool) for r in group)
            selected, = [r for r in pool if r["selected"] == "1"]
            assert selected == pool[int(selected["draw"])]
            assert selected["card"] == ref["land_card"] and selected["upkeep"] == ref["land_extra"]

    for arm in ("after", "new-disabled"):
        active = index([r for r in rows("first") if r["arm"] == arm])
        assert set(active) == first
        assert all(0 < int(r["nodes"]) <= 96 and r["no_draw"] == "1" for r in active.values())
        assert all(digest(r[f]) for r in active.values() for f in ("battle", "strategy", "platform"))
        if arm == "after":
            assert Counter(int(r["cmd"]) for r in active.values()) == {-1: 18, 4: 10, 13: 5, 3: 1}
            assert all(r["applied"] == ("-1" if r["cmd"] == "-1" else "1") for r in active.values())
    checks = rows("checks")
    assert len(checks) == 16 and all(r["outcome"] == "passed" for r in checks)
    assert Counter(r["candidate"] for r in checks) == {"ON": 8, "OFF": 8}
    print("113 paired categories, 6 over capacity -> 0, 2 other draws changed, 34 matched first ticks")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without -O")
    main()
