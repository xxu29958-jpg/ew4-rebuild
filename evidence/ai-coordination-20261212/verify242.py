"""Check the anonymised table without access to either simulator or save files."""
from collections import Counter
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("assertions required")
d = json.loads(Path(__file__).with_name("dispatch242.json").read_text(encoding="utf8"))
c = Counter()
p = Counter()
m = Counter()
groups = Counter()
for i, sample in enumerate(d["controls"]):
    assert i == sample["index"]
    s = sample["stats"]
    c.update(s)
    assert len(sample["switches"]) == s["cross"]
    for side,uid,b,n,trail,kind in sample["switches"]:
        assert b[0] != n[0] and uid > 0 and 0 <= side < 32 and trail
        for prev,row in zip(trail,trail[1:]):
            assert prev[0]+1 == row[0] and prev[2] == row[1]
        m[kind] += 1
        m["engaged"] += any(row[-1] for row in trail)
        m["no_command"] += not any(row[-2] for row in trail)
        if kind == "at_target":
            assert trail[-1][2] == n[2]
            m["already"] += trail[0][1] == n[2] and len(trail)==1
            m["later_target"] += len(trail)>1
assert dict(c) == d["control"] and dict(m) == d["cross"][1]
for row in d["alternative"]:
    delta = row["delta"]
    assert 0<=row["episode"]<7 and row["subject"] not in row["others"]
    q = len(row["others"])+1
    for k,a in row["base"].items():
        b = row["branch"][k]
        assert len(b) == len(a) == q
        assert delta[k+"_own"] == b[0]-a[0] and delta[k+"_other"] == sum(b[1:])-sum(a[1:])
        assert delta[k+"_up"] == (b[0]>a[0]) and delta[k+"_down"] == (b[0]<a[0])
    lhs,rhs = row["losses"]
    assert all(delta[k] == rhs[i]-lhs[i] for i,k in enumerate(("contacts","loss","damage")))
    assert delta["away"] <= delta["commands"] and delta["opening_cities"] <= delta["cities"]
    assert delta["reassigned"] <= delta["allocation"]
    p.update(delta)
    groups.update(row["tags"])
assert dict(p) == d["pairs"]
assert groups == dict(x=2,f=6,g=23,n=27,minus=1,zero=1)
assert (p["paired"], p["reassigned"], p["commands"], p["away"]) == (35,19,23,22)
assert (c["steps"],c["reviews"],c["assigned"],c["cross"]) == (46001,875,3507,67)
for tab,motion in zip((d["total"],c),d["cross"]):
    assert tab["reviews"] == tab["roots"] + tab["followup"]
    assert tab["assigned"] == tab["retained"] + tab["new"]
    assert tab["assigned"] == sum(tab[k] for k in ("on_site","at_origin","transit","unstarted"))
    assert tab["move"] + tab["attack"] == tab["passages"]
    assert tab["cross"] == sum(motion[k] for k in ("censored","not_present","released","new_order","at_target"))
    assert motion["already"] + motion["later_target"] + tab["cross_entered"] == motion["at_target"]
    assert 0 <= tab["cross_entered"] <= tab["cross_moved"] <= tab["cross_acted"] <= tab["cross"]
assert (d["total"]["exit"],d["total"]["filled"],d["total"]["different_order"]) == (9,8,1)
assert len(d["relief"]) == 4
for gap in d["relief"]:
    assert gap["first"][0][2] == gap["site"] and gap["eligible"] == [0,1]
    assert len(set(gap["record"])) == 4 and all(len(x)==64 for x in gap["record"])
    assert gap["job"][1][0] != gap["area"] if not gap["entry"] else gap["entry"][0][3] == gap["site"]
assert sum(not gap["entry"] for gap in d["relief"]) == 1
print("7 controls, 35 settled interventions, 67 transfers, 4 withdrawal contexts")
