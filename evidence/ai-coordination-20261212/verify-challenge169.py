"""Score and accounting checks from the published projection. Requires no game state."""
from fractions import Fraction
import json
from pathlib import Path

if not __debug__:
    raise RuntimeError("keep assertions enabled")
data = json.loads(Path(__file__).with_name("challenge169.json").read_text(encoding="utf8"))


def score(row, count):
    ordered = sorted(row["vs"][:count] * 4)
    assert len(ordered) == 4*count
    low = int(Fraction(sum(ordered[:count]),count))
    mean = int(Fraction(sum(ordered),4*count))
    mixed = mean + Fraction(row["w"])*(low-mean)
    return int(mixed + Fraction(1 if mixed >= 0 else -1,2)) + row["offset"]


changed = {}
moved = []
for z in data["staged"]:
    n,small,m = z["draws"]
    assert m >= n == small + 1
    assert all(0 < sum(c) <= 96 for c in z["cost"])
    assert z["same_command"] and z["same_rng"]
    ids = set(z["ties"])
    assert len(z["rows"]) == len(ids) and z["first"] in ids
    assert z["first"] in dict(z["s2"])
    for r in z["rows"]:
        assert r["short"]==score(r,small) and r["final"]==score(r,n)

    def choose(count, group):
        rows = [r for r in z["rows"] if r["slot"] in group]
        assert len(rows) == len(group)
        return min(rows,key=lambda r:(-score(r,count),-r["base"],z["ties"].index(r["slot"])))["slot"]

    keep = ids-{z["first"]}
    assert (z["old"], z["short"]) == (choose(n,keep), choose(small,keep))
    assert (z["matched"], z["extra"]) == (choose(n,ids), choose(small,ids))
    if z["old"] != z["extra"]:
        changed[z["id"]] = z
    if z["matched"] != z["old"]:
        moved.append(z["seat"])
assert len(data["staged"])==11 and len(changed)==3 and moved==["mhr"]
assert sorted(z["seat"] for z in changed.values() if z["short"]!=z["old"])==["swe","swe"]
assert len(data["trees"])==2
for z in data["trees"]:
    a,b,c = [z[k] for k in ("native","reversed","all")]
    assert a["winner"]==b["winner"]==c["winner"]
    for s in (a,b,c):
        assert s["cost"] <= 96 and len(s["results"])==7
        assert max(i for i in s["results"] if i is not None)==s["results"][s["winner"]]
    if z["seat"]=="fra":
        assert a["calls"]==14 and a["results"][6] is None and b["results"][6]==146
        assert c["results"][6]==147 and c["results"][2]==169
assert {z["id"] for z in data["follow"]}==set(changed)
own=others=0
for z in data["follow"]:
    a,b = z["branches"]
    case=changed[z["id"]]
    assert [a["slot"],b["slot"]]==[case["old"],case["extra"]]
    assert a["first"]==b["first"] and a["actions"]==b["actions"] and a["duels"]==b["duels"]
    assert a["stop"]==b["stop"] and a["stop"][0]=="player"
    assert not any(side["changed_orders"] or side["changed_results"] or side["changed_leads"]
                   or side["changed_counts"] for side in (a,b))
    if z["nation"]=="mhr":
        assert a["primary"]!=b["primary"] and a["primary"][-1]==b["primary"][-1]==17650
        for x in a,b:
            assert {i:(t,p) for s,i,t,g,p in x["end"]} == {89:(17650,"arrived"),87:(18299,"in_transit")}
    own+=2*len(a["actions"])
    others+=2*a["stop"][4]
assert (own,others)==(30,886)
print("11 cuts and two trees, 3 paired handoffs,", own, "domestic and", others, "later commands")
