"""Audit shared inputs, original candidate opportunities, cost and issued orders without starting the game."""
from collections import defaultdict
import csv
import math
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Run without -O")
here = Path(__file__).resolve().parent
ref = Path(sys.argv[1]) if len(sys.argv) == 2 else here


def load(file):
    with file.open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def rows(name):
    return load(here / f"vacancy67-{name}.tsv")


def only(data, **match):
    return [x for x in data if all(x[k] == str(v) for k, v in match.items())]


def one(data, **match):
    result, = only(data, **match)
    return result


def iround(x):
    return int(math.copysign(math.floor(abs(x) + 0.5), x))


same = rows("identity")
assert len(only(same, control="movement")) == 5 and len(only(same, control="disabled")) == 11
assert all(len(x["before"]) == 64 and x["before"] == x["after"] for x in same)
cuts = only(load(ref / "blocked53-cuts.tsv"), config="ON", arm=1)
hold = rows("holdout")
assert len(cuts) == len(hold) == len({r["id"] for r in hold}) == 59
for r in hold:
    c = one(cuts, id=r["id"])
    assert c["plan_sha"] == r["plan0"] == r["plan1"] and c["end_sha"] == r["end0"] == r["end1"]
assert len(only(cuts, ok=1)) == 50

clusters, opts, scores, actors = [rows(x) for x in ("clusters", "options", "scores", "actors")]
assert len(actors) == 8 and len(opts) == 69
for tick, count in ((421, 44), (428, 17), (429, 8)):
    c = one(clusters, tick=tick)
    assert c["target"] == c["local"] == "15902" and int(c["seed"]) > 0
    assert len(only(actors, tick=tick)) == int(c["active"]) and len(only(opts, tick=tick)) == count
    for a in only(actors, tick=tick):
        actions = only(opts, tick=tick, slot=a["slot"])
        assert [int(x["option"]) for x in actions] == list(range(int(a["options"])))
    for arm in ("base", "fix"):
        deep = only(scores, tick=tick, arm=arm)
        win = one(deep, stage="selected")
        assert any(s["order"] == win["order"] and s["rank"] == win["rank"]
                   for s in deep if s["stage"] in ("baseline", "reply"))
        for s in deep:
            assert int(s["total"]) == int(s["ply1"]) + iround(.85 * int(s["reply"])) + iround(.45 * int(s["third"]))
            for gene in s["order"].split(","):
                slot, action, follow = gene.split(":")
                one(opts, tick=tick, slot=slot, option=action)
                assert int(follow) < int(one(actors, tick=tick, slot=slot)["blitz"])

for tick, ids in ((428, ["62", "61"]), (429, ["62"])):
    inside = [f for f in only(rows("pressure"), tick=tick)
              if int(f["distance"]) <= max(3, int(f["radius"]) + int(f["reach"]))]
    assert [f["unit"] for f in inside] == ids and inside[0]["category"] == "3"
assert one(actors, tick=428, unit=141)["threat"] == "2"
a = one(actors, tick=429, unit=143)
assert a["threat"] == "1"
charge = max(140, int(a["value"])) * float(a["weight"])
access = rows("access")
assert len(access) == 17 and all(r["available"] == r["visible"] == "91" and r["entered"] == "0" for r in access)
assert len({x["dst"] for x in only(opts, tick=429, kind=2)}) == 6
for o in only(opts, tick=429):
    assert o["live"] == "1"
    one(access, tick=429, dst=o["dst"], hit=o["attack"])
    action = "0:" + o["option"] + ":0"
    left, right = [one(scores, tick=429, arm=arm, stage="conditional", order=action) for arm in ("base", "fix")]
    assert all(left[k] == right[k] for k in ("reply", "third", "has2", "has3", "potential"))
    delta = int(right["total"]) - int(left["total"])
    assert delta == int(right["ply1"]) - int(left["ply1"])
    assert abs(delta - (0 if o["kind"] == "0" else charge)) < 1
assert one(scores, tick=429, arm="base", stage="selected")["total"] == "-23"
assert one(scores, tick=429, arm="fix", stage="selected")["total"] == "69"

win = rows("windows")
for start in (419, 428, 429):
    group = only(win, start=start)
    assert len({g["source_sha"] for g in group}) == 1
    a, b = [only(group, arm=arm) for arm in ("base", "fix")]
    if start == 419:
        assert a[0]["nodes"] == b[0]["nodes"] == "96"
        assert all(x[k] == y[k] for x, y in zip(a[:2], b[:2]) for k in x if k != "arm")
        assert a[2]["unit"] == "144" and b[2]["unit"] == "143"
    else:
        assert a[0]["mode"] == "6" and b[0]["mode"] == "3" and a[0]["target"] == b[0]["target"] == "15902"
        assert a[0]["rng"] == b[0]["rng"] == b[1]["rng"] and b[1]["accepted"] == "1"
        assert b[1]["unit"] == "143" and b[1]["dst"] == ("16331" if start == 428 else "16548")
assert one(win, start=428, arm="fix", tick=431)["other_loss"] == "33"

events = rows("events")
for r in rows("handover"):
    key = int(r["cycle"]), r["arm"]
    reviews = only(rows("reviews"), cycle=key[0], arm=key[1])
    whole = only(events, cycle=key[0], arm=key[1])
    assert len(reviews) == 32 and all(0 < int(v["nodes"]) <= 96 for v in reviews)
    assert one(whole, tick=r["first_diff"])["seat"] == "7"
    orders = only(whole, mode=5)
    assert r["issued"] == r["settled"] == str(len(orders)) and int(r["rejected"]) == 0
    assert all(x["accepted"] == "1" and one(reviews, seat=x["seat"])["battle"] == x["battle"] for x in orders)
    history = defaultdict(set)
    hits = only(orders, command=3)
    related = 0
    for x in hits:
        a, b = x["seat"], x["opp_country"]
        units = {x["unit"], x["opp_id"]}
        related += int(bool(history.get((a, b), set()) & units))
        history[b, a].update(units)
    both = sum((b, a) in history for a, b in history) // 2
    summary = len(orders), len(hits), both, related
    assert summary == {(1, "base"): (206, 54, 13, 19), (1, "fix"): (215, 52, 13, 17),
                       (2, "base"): (222, 52, 12, 13), (2, "fix"): (242, 61, 11, 16)}[key]
    print(*key, *summary)
print("59 controls, 69 common options, 17 conditional branches, 4 independent handovers verified.")
