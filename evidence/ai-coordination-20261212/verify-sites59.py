"""Cross-check the site and control data against the #98 input and output tables."""
from collections import Counter
from pathlib import Path
import csv

base = Path(__file__).resolve().parent


def table(name):
    with (base / (name + ".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def key(r):
    return r["sample"], r["seat"]


def check():
    old = {key(r): r for r in table("rations58-category") if r["arm"] == "after"}
    assert len(old) == 113
    original = {(r["mode"], r["arm"]): r["sha256"] for r in table("rations58-manifest")}
    manifest = table("sites59-manifest")
    assert len(manifest) == 6
    for r in manifest:
        disabled = r["version"] == "disabled"
        mode = r["mode"]
        assert r["previous"] == original[mode, "new-disabled" if disabled else "after"]
        assert int(r["rows"]) == (34 if mode == "first" else 113)
        assert (r["current"] == r["previous"]) == (disabled or mode == "first")
        assert int(r["different"]) == (0 if disabled or mode == "first" else
                                       6 if r["version"] == "chosen" else 16)
    changes = table("sites59-changes")
    for version in ("early_skip", "chosen"):
        changed = [r for r in changes if r["version"] == version]
        for c in changed:
            assert all(old[key(c)][f[4:]] == val for f, val in c.items() if f.startswith("old_"))
        found = [r for r in changed if r["old_land_card"] == "-1" and r["new_land_card"] != "-1"]
        assert len(found) == 5 and all(r["new_land_ok"] == "1" for r in found)
        assert sum(r["old_land_card"] != r["new_land_card"] for r in changed) == (10 if version == "early_skip" else 5)
    assert len(changed) == 6
    quotes = table("sites59-quotes")
    assert {key(q) for q in quotes} == {key(r) for r in changed} and len(quotes) == 51
    for c in changed:
        candidates = [q for q in quotes if key(q) == key(c)]
        score = lambda r: int(r["score"])
        leader = max(candidates, key=score)
        winner = max((s for s in candidates if int(s["eligible"])), key=score, default=None)
        if winner is None:
            assert leader["occupied"] == "1" and c["new_land_card"] == c["old_land_card"] == "-1"
            assert c["new_land_draw"] != c["old_land_draw"]
        else:
            assert int(leader["placeable"]) > 0 and int(leader["money"]) < int(leader["cheapest"])
            assert winner["tile"] == c["new_land_site"] and int(winner["score"]) <= int(leader["score"])
            assert winner["occupied"] == "0" and int(winner["money"]) >= int(c["new_land_cash"])
            assert int(winner["industry"]) >= int(c["new_land_steel"])
            assert int(winner["room"]) >= int(c["new_land_extra"])
    seats = table("sites59-decisions")
    assert len(seats) == len({key(x) for x in seats}) == 38
    assert all(0 < int(r["nodes"]) <= 96 and r["changed"] == r["private_draw_changed"] == "0" for r in seats)
    totals = [sum(int(r[k]) for r in seats) for k in (
        "steps", "paired_calls", "proposals", "moves", "attacks", "cards", "trades", "waits")]
    assert totals == [491, 447, 8, 148, 71, 49, 3, 182]
    checks = table("sites59-checks")
    assert len(set((r["mode"], r["test"]) for r in checks)) == 66
    assert Counter(r["mode"] for r in checks) == {"ON": 33, "OFF": 33}
    assert all(r["result"].startswith("pass") for r in checks)
    print("5 funded alternatives, all prior purchases retained, 38 decision paths, 447 paired production calls")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without -O")
    check()
