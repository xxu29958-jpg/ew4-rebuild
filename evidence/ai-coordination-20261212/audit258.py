"""Validate the terminal-tree proof and report charges separately from timing work."""
from collections import Counter,defaultdict
import csv
from hashlib import sha256
import json
from pathlib import Path
import statistics as stats
import sys

if not __debug__:
    raise RuntimeError("assertions required")
base=Path(__file__).resolve().parent
sys.path.insert(0,str(base))
from audit257 import read

root=Path(sys.argv[1])
checks={}
events={}
expected={}
seen=set()
case={}


def check(path):
    file=root/path
    err=(root/(path+".stderr")).read_text().split()
    proof=json.loads((root/(path+".bill")).read_text())
    assert not proof["code"] and proof["sha"]==sha256(file.read_bytes()).hexdigest()
    assert err[0]=="peak" and int(err[1])<=proof["peak"] and len(err)==2
    checks[path]=proof
    return file


def samples(name):
    with check(name+".tsv").open(encoding="utf8") as f:
        return {v["key"]:v for v in csv.DictReader(f,delimiter="\t")}


def exclude(row,drop):
    return [v for i,v in enumerate(row) if i not in drop]


def demand_same(a,b,except_for):
    assert a.keys()==b.keys()
    assert all(a[k]==b[k]for k in a.keys()-set(except_for))


def pair(key,earlier,later,n):
    assert earlier["I"][0][1:3]==["96","0"] and later["I"][0][1:3]==["96","1"]
    assert exclude(earlier["I"][0],[2])==exclude(later["I"][0],[2])
    ta=earlier["T"][0]
    tb=later["T"][0]
    assert exclude(ta,[1,10,12])==exclude(tb,[1,10,12])
    assert earlier["D"]==later["D"] and earlier["P"]==later["P"]
    for before,after in zip(earlier["R"],later["R"],strict=True):
        assert exclude(before,[4,5,20])==exclude(after,[4,5,20])
    for code in ("E","V"):
        assert earlier[code][:len(later[code])]==later[code]
    orig,now=int(ta[1]),int(tb[1])
    assert 0<=now<=orig<=96
    n["offers"]+=len(earlier["R"])
    n["before"]+=orig
    n["after"]+=now
    n["count"]+=1
    if ta[2]!="ismcts_ucb":
        assert orig==now and ta[2]=="staged_shared_panel_ply4"
        return
    short=orig>now
    expected[key]=[orig,now,int(ta[5])]
    case[key]=short
    n["tree"]+=1
    proof=int(earlier["I"][0][14])
    n["fixed"]+=proof
    if not short:
        for k in ("T","R","E","V"):
            assert earlier[k]==later[k]
        return
    assert proof and all(v[2:7]==[1,0,0,0,0] for v in earlier["V"])
    n["short"]+=1
    n["saved"]+=orig-now
    n["old_affected"]+=orig
    n["new_affected"]+=now
    n["roots"]+=int(tb[4])
    offered={int(v[0])for v in later["R"]if int(v[2])}
    assert len(offered)==int(tb[4])
    for log in (earlier,later):
        values=defaultdict(list)
        for phase,i,draw,before,after,limit,reused,value,ok,source,leaves,steps in log["E"]:
            assert after==before+1 and ok and source<0 and not (leaves or steps or reused)
            if phase==2: values[i].append(value)
        assert values.keys()==offered
        assert all(len(v)>=2 and len(set(v))==1 for v in values.values())
        assert len(log["V"])==sum(map(len,values.values()))
        assert all(len(values[int(v[0])])==int(v[5])==int(v[20])for v in log["R"] if int(v[2]))
    assert len(earlier["E"])-len(later["E"])==orig-now


groups={}
for group in ("core","held","fresh"):
    a,b=(samples(group+j)for j in "01")
    if group=="core":
        for direct,compared in zip(("before","after"),(a,b)):
            other=samples(group+direct)
            assert other.keys()==compared.keys()
            for k,row in other.items(): demand_same(row,compared[k],["ns","proof"])
    left,right=[],[]
    for side in "01":
        path=root/(group+side+".events")
        events[path.name]=sha256(path.read_bytes()).hexdigest()
        if side=="0": left=read(path)
        else: right=read(path)
    assert a.keys()==b.keys()==left.keys()==right.keys()
    n=Counter()
    for k,q in a.items():
        label=group+"_"+k
        assert q["input"] not in seen
        seen.add(q["input"])
        demand_same(q,b[k],["ns","visits","nodes","final"])
        pair(label,left[k],right[k],n)
        if label in expected:
            assert expected[label][:2]==[int(q["nodes"]),int(b[k]["nodes"])]
    groups[group]=dict(n)


def analyse(short):
    sample=defaultdict(dict)
    sizes=Counter()
    for line in (root/"price.txt").read_text().splitlines():
        k,*v=line.split()
        if case[k]!=short: continue
        rep,j,side,cost,chosen,total,inner=map(int,v)
        assert 0<=j<=1 and side==(rep+j)%2 and cost==expected[k][side] and chosen==expected[k][2]
        assert rep not in sample[k,side] and 0<=inner<=total
        sample[k,side][rep]=[total,inner]
        sizes[k]+=1
    assert set(sizes)=={k for k,v in case.items() if v==short}
    assert all(v==20 for v in sizes.values())
    metrics={}
    for field,tag in enumerate(("review","search")):
        rows=[[stats.median([v[field] for v in sample[k,side].values()]) for side in (0,1)] for k in sizes]
        metrics[tag]={"median_ns":[stats.median(r[i] for r in rows) for i in (0,1)],
                      "sum_medians_ns":[sum(r[i] for r in rows) for i in (0,1)],
                      "median_delta_ns":stats.median(b-a for a,b in rows),
                      "faster":sum(a>b for a,b in rows)}
    graph=[]
    for line in (root/"graph.txt").read_text().splitlines():
        k,*v=line.split()
        if case[k]!=short: continue
        rep,j,side,cost,chosen,total,inner,*counts=map(int,v)
        assert rep==0 and j==side and cost==expected[k][side] and chosen==expected[k][2]
        assert len(counts)==8
        graph.append((k,side,counts))
    assert {(k,j)for k,j,v in graph}==set(sample) and len(graph)==len(sample)
    metrics["graph"]=[[sum(v[i]for k,j,v in graph if j==side)for i in range(8)]for side in (0,1)]
    metrics["nodes"]=[sum(expected[k][side]for k in sizes)for side in (0,1)]
    metrics["count"]=len(sizes)
    return metrics


check("price.txt")
check("graph.txt")
print(json.dumps(dict(groups=groups,receipts=checks,events=events,short=analyse(True),controls=analyse(False)),
                 sort_keys=True,indent=1))
