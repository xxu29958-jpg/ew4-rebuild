"""Audit the two public time cuts. No gameplay, hidden cases or new simulations."""
import json
from pathlib import Path
from collections import Counter

if not __debug__:
    raise RuntimeError("enable assertions")
here = Path(__file__).resolve().parent
old = json.loads((here / "paths230.json").read_bytes())["cases"]
study = json.loads((here / "time233.json").read_bytes())
groups, run = study["local"], study["run"]
assert set(groups) == set(old) == {"5","6"}
tags = {"base"}
stats = Counter()
for label, rows in groups.items():
    uid = ("222" if label == "5" else "72")
    assert len(rows) == len(old[label]["options"])
    for i, new in enumerate(rows):
        option = old[label]["options"][i]
        tag = f"{label}-{i}" if i else "base"
        tags.add(tag)
        live = run[tag]
        if i:
            assert live["seal"][1] == option["signatures"][0]
        start, opponent, own, opponent2, own2, end = live["frames"]
        native = own["units"][uid]
        assert start["units"][uid][:5] == [option["handover"][0], 9, option["handover"][3], *option["handover"][1:3]]
        assert native[5] == option["direct"][12]
        assert new["raw"] == option["candidate"][11] == 0 and option["candidate"][12:14] == [1, 1]
        active, owned, rivals, projected, alive = new["support"]
        assert owned == 3 and active == len(new["menus"]) == 2 + alive
        assert projected == (option["responses"][-1][-2] if option["responses"] else option["candidate"][6])
        stats.update(cuts=1, rolls=active, out=int(not alive), hp_errors=projected != native[2])
        for menu in new["menus"]:
            slot, tile, hp, moves, locked, attempted, accepted, good, sites, kind, to, aim, score, count, *lands = menu
            assert len(lands) == len(set(lands)) == count and tile not in lands
            assert attempted == accepted and good == sites == kind == score == locked == 0
            assert to == tile and aim == -1
            stats.update(evaluated=accepted, vacant=count, shots=accepted>0)
            if slot:
                continue
            assert hp == projected and tile == native[0] and alive
            actual = own["reachable"][uid]
            stats.update(compared=1, movement_errors=moves != native[5], set_errors=set(lands) != set(actual),
                         local_only=len(set(lands)-set(actual)), actual_only=len(set(actual)-set(lands)))
assert set(run) == tags and len(tags) == 17
for item in run.values():
    assert len(item["seal"]) == 5 and all(len(bytes.fromhex(h)) == 32 for h in item["seal"])
    assert item["expense"][4] <= 96 and item["expense"][2] == 60
    assert [(f["round"], f["actor"]) for f in item["frames"]] == [(117,0),(117,8),(117,9),(118,8),(118,9),(119,0)]
    assert len({r[0] for r in item["orders"]}) == len(item["orders"])
assert len({item["seal"][1] for item in run.values()}) == 17
assert len({item["seal"][0] for item in run.values()}) == 1
costs = list(zip(*(item["expense"] for item in run.values())))
bill = [sum(col) for col in costs[:4]] + [max(costs[4])]
assert bill == [54812,10436,1020,58976,96]
assert stats["cuts"] == 18 and stats["rolls"] == 52 and stats["evaluated"] == 112 and stats["vacant"] == 276
assert stats["compared"] == 16 and stats["out"] == 2 and stats["movement_errors"] == 7
for slot, moves, reached, age, later in [(7,4,6,3,3), (8,6,7,0,6)]:
    assert old["5"]["options"][slot]["candidate"][14] == -19
    item = run[f"5-{slot}"]
    early, late = item["frames"][2:5:2]
    assert early["units"]["222"][4:6] == [age,moves] and len(early["reachable"]["222"]) == reached
    assert late["units"]["222"][5] == later and len(late["reachable"]["222"]) == 5
    assert [r[5] for r in item["orders"] if r[3] == 222 and r[6] == 1] == [28354,28355]
assert [k for k, v in run.items() if v["frames"][-1]["market"][0] == 9] == ["5-1","5-4"]
assert [row[3:11] for row in run["5-4"]["orders"] if row[3] in (1608,1523,222) and row[1] == 117][:3] == [
    [1608,27924,27923,1,0,0,0,0], [1523,28572,28355,3,222,1,15,0], [222,28355,28356,1,0,0,0,1]]
assert run["base"]["frames"][-1]["forces"][1] == 290 and run["5-4"]["frames"][-1]["forces"][1] == 275
print(dict(stats), bill)
