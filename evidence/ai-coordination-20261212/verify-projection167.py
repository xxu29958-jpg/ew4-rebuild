"""Public arithmetic checks. Stored certificates are not a substitute for input validation."""
from collections import Counter
from pathlib import Path
import json
import sys
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1]/"tools"))
from strategy_lab.competition import Decision, Entry
from strategy_lab.batches import Batch, Charge, integer_risk, ledger

if not __debug__:
    raise RuntimeError("checks require assertions")

base = json.loads((here/"exposure166.json").read_text())
assert base["screens"]["matched"] == 293 and base["screens"]["tree"] == 155
for groups, expected in zip(base["history"], [(324,6,98,20,15), (422,1,20,5,5)], strict=True):
    counts = Counter()
    for mask, n in groups.items():
        assert len(mask)==5 and set(mask)<=set("01") and n>0
        counts[int(mask[:2],2)] += n
        if mask[-1]=="1":
            assert mask[:2]=="11"
            counts[4] += n
    assert tuple(counts[i] for i in range(5)) == expected
records = base["observations"]
assert len({r["id"] for r in records}) == 11 and sum(r["ordinary"] for r in records) == 132
for r in records:
    a,b = r["off"], r["on"]
    for tag in ("winner","supported","eligible"):
        assert a[tag]==b[tag]
    for x in (a,b):
        assert sum(x["costs"]) <= 96 and 0 <= x["incomplete"] <= sum(x["costs"])
    for job in r["changed_support"]:
        assert len(job["before"]) == a["draws"] and len(job["after"]) == b["draws"]
        assert job["before"][:-1] == job["after"]
assert sum(len(r["changed_support"]) for r in records) == 4
data = json.loads((here/"projection167.json").read_text())
record, = [r for r in records if r["id"] == data["id"]]
assert record["same_orders"] == [5] and data["certified"] == [[5,8]]


def flag(bit):
    assert type(bit) is int and bit in (0,1)
    return bool(bit)


def check(mode):
    t = data[mode]
    entries = tuple(Entry(i, tier, visits, cost, t["winner"]==i, t["optional"]==i)
                    for i,tier,visits,cost,*_ in t["entries"])
    d = Decision(data["id"],96,tuple(t["cost"]), t["eligible"],t["draws"],entries)
    charges, panels = [], []
    for tag,*row in t["events"]:
        if tag=="E":
            assert len(row) in (9,10)
            charges.append(Charge(*row[:8], flag(row[8]), *row[9:]))
        else:
            assert tag=="P" and len(row)==4
            panels.append(Batch(*row[:3], flag(row[3])))
    shared = [c for c in charges if c.shared_from is not None]
    proof = {k:g for g,group in enumerate(data["certified"]) for k in group} if mode=="after" else None
    log = ledger(d, charges, panels, projections=proof)
    for i,*_,mean,tail,net in t["entries"]:
        assert integer_risk(log.values[i]) == (mean,tail)
    assert t["winner"]==5 and t["entries"][5][-1]==max(t["entries"][i][-1] for i in log.eligible)
    return sum(t["cost"]),log,shared


a,b,c = map(check, ("off","before","after"))
assert (a[0],b[0],c[0]) == (82,96,83) and b[1].incomplete_cost==27 and not c[1].incomplete_cost
assert b[1].eligible==c[1].eligible and len(b[1].values[5])==1
assert a[1].values[5]==c[1].values[5]==c[1].values[8]==(1207,1202)
assert a[1].values[11]==c[1].values[12]==(1122,1117)
assert not a[2] and not b[2] and [(t.stage,t.draw,t.shared_from,t.root) for t in c[2]] == [
    (3,0,5,8), (4,0,5,8), (4,1,5,8)]
print("Historical overlaps, eleven pairs and three complete charge ledgers verified.")
