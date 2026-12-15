"""Verify separate settlements when the same calculation is sufficient for a forecast."""
import csv
import hashlib
import json
import runpy
import sys
from collections import Counter
from fractions import Fraction
from pathlib import Path

if not __debug__:
    raise RuntimeError("enable checks")
here = Path(__file__).resolve().parent
report = Path(sys.argv[1]) if len(sys.argv)>1 else here
repo = report.parents[1]
sys.path[:0] = [str(here),str(report),str(repo/"tools")]
from cash_checks import verify_cash
from strategy_lab.continuation import Objective

def read(name):
    return json.loads((here/(name+".json")).read_bytes())

def digest(value):
    return hashlib.sha256(json.dumps(value,separators=(",",":")).encode()).hexdigest()

shared = runpy.run_path(str(report/"verify-requests194.py"))
prior = shared["load"]()
groups = shared["equivalence"](prior)
verified = {j:shared["check"](j,arms[2],groups[j],True)
            for j,*_,arms in prior["rows"] if arms}
columns = read("commitments195")
duos = dict(columns["duos"])
path = {(r["id"],r["slot"]):r for r in columns["local"]}
windows = {r["id"]:r for r in columns["follow"]}
footprints = {j:v for j,*v in columns["foot"]}
decisions = {j:(nation,turn,seat,m[-1]) for j,nation,turn,seat,m,*_ in prior["rows"]}
sources = json.loads((report/"admission185.json").read_bytes())["rows"]
with (repo/"tests/fixtures/1805-openings.tsv").open(encoding="utf-8-sig") as f:
    seats = list(csv.DictReader(f,delimiter="\t"))

def similarity():
    stats = Counter()
    expected = {(j,i,h) for j,_,_,links in prior["orders"] for i,h in links}
    observed = {(j,i,h) for j,i,h,*_ in columns["aliases"]}
    assert expected == observed and len(observed) == len(columns["aliases"]) == 122
    matched = set()
    for j,a,b,u,v,i,h,w,offset,left,right,best in columns["aliases"]:
        assert groups[j][a] == groups[j][b]
        if max(u,v)==3:
            log,trace,ratings,_ = verified[j]
            order = [r for t,r,_,_ in trace if not t]
            assert order.index(a) == i and order.index(b) == h
            assert best == max(s for s,t in ratings.values())
            for x,stage,s in ((a,u,left),(b,v,right)):
                assert (x in log.eligible)==(stage==3)
                assert Objective(Fraction(w),offset).apply(*shared["integer_risk"](log.values[x]))[1]==s
            if u==v:
                assert left==right and log.values[a]==log.values[b]
                if j!=388:
                    assert duos[j]==[a,b]
                    matched.add(j)
            else:
                # The eliminated offer can be queried in this conditional table.
                # No missing raw values, extra execution rights or extra votes.
                assert min(u,v)==2
                assert (i<h)==(u==3)
                stats["tie"] += (left if u==3 else right)==best
        stats[min(u,v),max(u,v)] += 1
    assert matched==duos.keys() and len(duos)==32
    assert stats==Counter({(1,1):25,(1,2):13,(2,2):39,(2,3):12,(3,3):33,"tie":6})

def compare():
    count = Counter()
    cash = read("spending195")
    records = {x["end"]:x for x in cash}
    assert len(records)==len(cash)==55
    assert len(path)==len(columns["local"])==64 and len(windows)==len(columns["follow"])==23
    assert set(footprints)==set(duos) and len(columns["foot"])==len(duos)
    used = set()
    for j,(a,b) in duos.items():
        who,t,seat,w = decisions[j]
        first,other = path[j,a],path[j,b]
        assert first["identity"]!=other["identity"]
        assert first["national"][0]!=other["national"][0]
        assert first["national"][1:]==other["national"][1:]
        assert all(first[k]==other[k] for k in ("assigned","result","rng","before","resources"))
        same,orders,restored,*diff=footprints[j]
        assert restored==1 and bool(same)==(first["states"][-1]==other["states"][-1])
        assert bool(same)==(first["orders"]==other["orders"]) and same==(j not in windows)
        assert bool(orders)==(first["events"]==other["events"])==(first["plan"]==other["plan"])
        assert diff==([11208,222,221,13583,221,222] if j==425 else [])
        for i in (a,b):
            s=path[j,i]
            assert len(s["identity"])==64 and s["source"]==sources[j][0]
            assert (who,t,seat)==(s["who"],s["turn"],s["seat"])
            assert who==seats[seat]["country"] and s["recorded"]==(i==w)
            count["reuse"]+=s["recorded"]
            by={r[0]:r for r in s["orders"]}
            assert len(by)==len(s["orders"]) and by[s["national"][1]][:3]==s["national"][1:]
            assert Counter(r[0]for r in s["assigned"])==Counter({k:v[10]for k,v in by.items()})
            ids=sorted(r[1]for r in s["assigned"])
            assert len(ids)==len(set(ids)) and ids==sorted(r[1]for r in s["result"])
            for r in s["assigned"]+s["result"]:
                assert r[17:]==by[r[0]][:3] and r[10]
            assert all(r[11]for r in s["assigned"])
            for x,e in zip(s["plan"],s["events"],strict=True):
                assert e[4] and x[8:]==e[:4]+[e[5]]
                assert x[0]<0 or x[:3]==by[x[0]][:3]
            count.update(home=len(s["events"]),assigned=len(ids),directives=len(by))
            end=s["states"][-1]
            y=records[end]
            assert y["source"]==s["source"] and y["ledger"]["D"]==[[r[0],*r[5:9]]for r in s["orders"]]
            if end not in used:
                assert (j,i)==(y["group"],y["index"])
                verify_cash((j,i),y,count,s["seat"],s["resources"],s["events"])
                used.add(end)
        if same:continue
        z=windows[j]
        assert z["policy"]==194 and [m[0]for m in z["arms"]]==[a,b]
        assert z["end"][0]=="player" and z["end"][2]!=seat
        assert all(c!=seat and seats[c]["country"]==tag for _,c,tag in z["actors"])
        assert [r[:2]for r in z["actors"]]==[r[:2]for r in z["decisions"]]
        assert z["end"][3:7]==[len(z["actors"]),len(z["events"]),len(z["decisions"]),
                                sum(r[-1]for r in z["decisions"])]
        assert all(0<=r[-1]<=96 for r in z["decisions"])
        for i,source,stop,x,y,mark in z["arms"]:
            assert source==path[j,i]["states"][-1] and len(stop)==64
            assert z["rng"][0]==path[j,i]["rng"][-1]
            assert mark==digest([z["decisions"],z["events"]])
            assert x==y==([1]*4 if i==a else [0]+[orders]*3)
        count.update(episodes=len(z["actors"]),later=len(z["events"]),
                     targets=sum(r[8]==seat and r[7]>0 for r in z["events"]))
    assert used==records.keys()
    assert [count[k]for k in ("reuse","home","assigned","directives","episodes","later","targets")]==[
             13,514,360,176,484,3231,38]
    assert [count[k]for k in ("receipts","accounts","books","healed","workshops")]==[55,148,165,36,12]
    assert [(r["group"],r["index"],t[:3]) for r in cash for t in r["ledger"]["W"]]==[
        (209,1,[440,7,3]),(209,4,[440,7,3]),(425,0,[80,4,15]),(425,4,[80,4,15])]
    return count

def business():
    quotes=read("quotes195")
    def ranking(i):
        best=0
        choice=None
        base=[]
        for site,card,sector,anchor,distance,priority,score,prior,money in quotes[str(i)]:
            assert prior==best
            base.append((site,card,sector,anchor,distance,score-priority//5,money))
            if score>best:
                best=score
                choice=site,card
        assert len(base)==94 and path[425,i]["events"][1][:4]==[4,choice[0],*choice]
        return base
    assert ranking(0)==ranking(4)
    for i,price,rank in ((0,113,100),(4,110,85)):
        rows={tuple(r[:2]):r[5:7]for r in quotes[str(i)]}
        assert rows[13583,2]==[rank,price] and rows[11208,0]==[95,112]
    a,b=[path[425,i]["events"]for i in (0,4)]
    assert a[0]==b[0] and a[3:]==b[3:] and a[5][5:7]==[79,90] and a[5][12:14]==[41,42]
    assert sorted(x[:9]+x[10:]for x in a[1:3])==sorted(x[:9]+x[10:]for x in b[1:3])
    assert [x[9]for x in a[1:3]]==[x[9]for x in b[1:3]]==[221,222]
    assert any(r[2:5]==[3,20277,20275] and r[6:9]==[90,79,11] and r[13:15]==[30,21]
               for r in windows[425]["events"])

if __name__=="__main__":
    similarity()
    print(compare())
    business()
    print("32 pairs, 55 distinct handoffs, 23 paired responses, 94 matched quotes")
