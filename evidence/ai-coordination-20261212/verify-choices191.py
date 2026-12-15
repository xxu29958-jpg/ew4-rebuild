"""Check the public projection, command handoffs and decision timing. No engine required."""
import csv
import json
import sys
from collections import Counter
from fractions import Fraction
from pathlib import Path

if not __debug__:
    raise RuntimeError("enable checks")
area = Path(__file__).resolve().parent
repo = Path(sys.argv[1]) if len(sys.argv)>1 else area.parents[1]
panels = Path(sys.argv[2]) if len(sys.argv)>2 else area
sys.path.insert(0, str(repo/"tools"))
from strategy_lab.coupling import oracle_gap, oracle_range

data = json.loads((area/"choices191.json").read_bytes())
local = {(s["id"],s["slot"]):s for s in data["local"]}
follow = {(s["id"],s["policy"],s["slot"]):s for s in data["follow"]}
rows = json.loads((panels/"paid190.json").read_bytes())["original"]
with (repo/"tests/fixtures/1805-openings.tsv").open(encoding="utf-8-sig") as f:
    seats = list(csv.DictReader(f, delimiter="\t"))
assert [(seats[i]["country"],seats[i]["city"]) for i in (19,12)]==[("mar","拉巴特"),("mhr","浦那")]

def validate():
    expected = {18:(88,3,"rus",22,23,23,39),54:(70,1,"usa",0,0,0,11),
                157:(90,8,"mar",7,10,5,23),305:(88,9,"mar",23,22,19,22)}
    assert len(local)==len(data["local"])==11
    assert len(follow)==len(data["follow"])==12
    seen, later = set(), set()
    count = Counter()
    for j,budget,winner,entries in rows:
        if j not in expected:continue
        assert j not in seen
        seen.add(j)
        first = local[j,winner]
        assert len({r[1]for r in entries})==len(entries)
        cost = max(r[4]for r in entries) - max(r[4]for r in entries if r[0]!=winner)
        cols = {i:[t+a for t in y]for i,g,w,a,s,y in entries}
        w, = {Fraction(r[2])for r in entries}
        others = [v for i,v in cols.items() if i!=winner]
        gap = oracle_gap(others,[cols[winner]],w)
        bounds = oracle_range(others,[cols[winner]],w)
        assert bounds.integer_min.exact and bounds.integer_max.exact
        assert (budget,winner,first["who"],cost,gap.integer,
                bounds.integer_min.outer,bounds.integer_max.outer)==expected[j]
        assert 0<budget<=96
        assert sorted(i for k,i in local if k==j)==sorted(cols)
        count.update(inputs=1,paid=budget)
        if j==54:assert len(set(tuple(v)for v in cols.values()))==1 and len(cols[winner])==20
        for i in cols:
            s=local[j,i]
            assert s["recorded"]==(i==winner)
            assert all(s[k]==first[k]for k in ("who","seat","turn","source","before"))
            assert seats[s["seat"]]["country"]==s["who"]
            assert s["rng"][:3]==[first["rng"][0]]*3
            orders={o[0]:o for o in s["orders"]}
            assert len(orders)==len(s["orders"])
            assert orders[s["national"][1]][:3]==s["national"][1:]
            assert Counter(t[0]for t in s["assigned"])==Counter({k:o[10]for k,o in orders.items()})
            assert sorted(t[1]for t in s["result"])==sorted(t[1]for t in s["assigned"])
            assert len(set(t[1] for t in s["assigned"]))==len(s["assigned"])
            for r in s["assigned"]+s["result"]:
                assert r[17:]==orders[r[0]][:3] and r[10]
            assert all(r[11]for r in s["assigned"])
            for x,a in zip(s["plan"],s["events"],strict=True):
                assert a[4]==1 and x[8:]==a[:4]+[a[5]]
                assert x[0]<0 or x[:3]==orders[x[0]][:3]
            u,v=s["resources"]
            paid=[sum(t[k]for t in s["events"])for k in range(17,20)]
            assert [a-b for a,b in zip(u[:3],v[:3])]==paid and paid[0]==60
            count.update(arms=1,orders=len(orders),assigned=len(s["assigned"]),commands=len(s["events"]))
            policies=([152,164] if i==10 else [152] if i==9 else [164]) if j==54 else [186]
            for version in policies:
                key=(j,version,i)
                later.add(key)
                y=follow[key]
                assert y["from_digest"]==s["states"][-1] and y["rng"][0]==s["rng"][-1]
                assert all(b!=s["seat"] and seats[b]["country"]==name for t,b,name in y["actors"])
                assert [t[:2]for t in y["actors"]]==[t[:2]for t in y["decisions"]]
                assert y["end"][:3]==["player",s["turn"]+1,0]
                assert y["end"][3:7]==[len(y["actors"]),len(y["events"]),len(y["decisions"]),
                                       sum(r[-1]for r in y["decisions"])]
                assert all(0<=a[-1]<=96 for a in y["decisions"])
                order={tuple(r[:2]):idx for idx,r in enumerate(y["actors"])}
                ticks=[order[tuple(r[:2])]for r in y["events"]]
                assert sorted(ticks)==ticks
                if j!=54 or (version,i)!=(164,10):
                    count.update(episodes=len(y["actors"]),replies=len(y["events"]))
    assert seen==set(expected) and later==set(follow)
    print(dict(count))

def delta(j,policy,one,two):
    x,y=[follow[j,policy,i]for i in (one,two)]
    assert x["actors"]==y["actors"]
    def commands(a,t):
        return [r[:7] for r in a["events"]if r[:2]==t[:2]]
    return (sum(a[:5]!=b[:5]for a,b in zip(x["decisions"],y["decisions"],strict=True)),
            sum(commands(x,t)!=commands(y,t)for t in x["actors"]))

def hits(j,i):
    a=local[j,i]
    return [(r[1],r[4],r[7],r[14])for r in follow[j,186,i]["events"]if r[8]==a["seat"] and r[14]]

def orders(j,i):
    return Counter(tuple(r[:4]+[r[5]])for r in local[j,i]["events"])

def cases():
    assert delta(18,186,3,10)==(3,16)
    assert delta(305,186,8,9)==(1,3) and delta(157,186,8,9)==(4,9)
    for j,a,b in [(18,3,10),(305,8,9),(54,1,10)]:
        assert local[j,a]["rng"][-1]==local[j,b]["rng"][-1]
    assert hits(18,3)==hits(18,10)==[(7,10714,93,41)]
    assert [hits(305,i)for i in (5,8,9)]==[[(26,13906,119,34),(26,13906,119,7)],
                                          [(26,14337,187,26)],[(26,14121,120,19)]]
    assert hits(157,8)==[(26,14120,119,24)]
    assert delta(54,152,9,10)==(0,0)
    assert delta(54,164,10,1)==(1,0)
    assert local[54,9]["events"]==local[54,10]["events"]
    assert sum((orders(54,10)-orders(54,1)).values())==10
    assert sum((orders(54,1)-orders(54,10)).values())==15
    x,y=follow[54,152,10],follow[54,164,10]
    assert {k for k in x if x[k]!=y[k]}=={"policy"}
    for policy,slot in [(152,9),(164,1)]:
        z=follow[54,policy,slot]
        assert x["events"]==z["events"] and x["rng"]==z["rng"]
    print("4 inputs, 8 current handoffs, 2 historical pairs, one shared bridge verified")

if __name__=="__main__":
    validate()
    cases()
