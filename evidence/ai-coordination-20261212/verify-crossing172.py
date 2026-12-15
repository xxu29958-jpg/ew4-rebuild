"""Recompute supported scores, cost and motion partitions from the public projection."""
from collections import Counter
from pathlib import Path
import json
import sys
if not __debug__:
    raise RuntimeError("enable checks")
root=Path(__file__).resolve().parent
sys.path.insert(0,str(root.parents[1]/"tools"))
from strategy_lab.continuation import Objective
from strategy_lab.batches import integer_risk
from fractions import Fraction

data=json.loads((root/"crossing172.json").read_text())
curves={4:-13,5:10,8:-14}
def score(i,series):
    return Objective(Fraction(73,400),curves[i]).apply(*integer_risk(series))[-1]


table={}
for arm,slots in zip(data["arms"],[(4,5),(4,5,8),(5,8)],strict=True):
    n=arm["draws"]
    assert n in (2,3) and sum(arm["costs"])<=96
    assert arm["costs"][-1]==sum(t[2] for t in arm["trials"])
    assert [[d,i] for d,i,_,_ in arm["trials"]]==[[d,i] for d in range(n) for i in slots]
    for d,i,c,v in arm["trials"]:
        assert c>0 and table.setdefault((d,i),(c,v))==(c,v)
    scores={i:score(i,[table[d,i][1] for d in range(n)]) for i in slots}
    assert scores=={int(i):v for i,v in arm["scores"].items()}
    assert all(scores[5]>scores[i] for i in slots if i!=5)

assert len(table)==9
all_scores={str(i):score(i,[table[d,i][1] for d in range(3)]) for i in curves}
assert all_scores==data["aligned"]=={"4":1160,"5":1223,"8":1205}
budget=sum(data["arms"][1]["costs"][:2])+sum(t[0] for t in table.values())
assert budget==114
# Only change U's third complete raw outcome. The higher screen score gives U a tie.
def change(delta):
    return score(8,[table[d,8][1]+(delta if d==2 else 0) for d in range(3)])-all_scores["5"]


tie=next(d for d in range(1,500) if change(d)>=0)
beat=next(d for d in range(tie,500) if change(d)>0)
assert (tie,beat)==(64,67)
print("aligned",all_scores,"nodes",budget,"tie, strict",tie,beat)

for name,counts in [("all",[448,1248,4346,1129,285,298,122]),("without",[369,1036,3398,927,247,257,95])]:
    g=data[name]
    assert [g["counts"][k] for k in "saves orders moves assignments defense many retained".split()]==counts
    assert sum(row[3] for row in g["rows"])==counts[3]
    by_state=Counter()
    transit=Counter()
    for x,y,m,n in g["rows"]:
        assert n>0 and (y=="unavailable")==(m=="unknown")
        by_state[y]+=n
        if y=="in_transit":
            transit[m]+=n
    assert sum(transit.values())==by_state["in_transit"]
    print(name,by_state,transit)
r=data["rus"]
assert r["end"]==[32,0,26,465,2160,5079,0] and r["direct"]==0
assert r["applied"]==38 and r["fights"][1]==[782,5079,5295,1,0,34,20]
for i,u,orig,da,start,v,depart,db,end,m in r["reserves"]:
    assert end=="in_transit" and depart>=0 and depart!=v
    assert (orig>=0 and u!=orig)==(start=="in_transit")
    assert m==("closer" if da>db else "farther" if da<db else "same_tile" if u==v else "same_range")
    assert (v==5295)==(db==0)
