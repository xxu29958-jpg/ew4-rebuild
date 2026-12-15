"""Reconcile frozen totals and distinguish equal returns from equal inputs."""
from pathlib import Path
from itertools import combinations
import sys,hashlib,json
from collections import Counter
from math import isfinite
if not __debug__:raise RuntimeError("enable checks")
root=Path(__file__).resolve().parent
base=Path(sys.argv[1]) if len(sys.argv)>1 else root
sys.path.insert(0,str(base.parents[1]/"tools"))
from strategy_lab.batches import Charge

def read(name):
    return json.loads((root/name).read_bytes())

def ledger(rows):
    start=0
    for raw in rows:
        t=Charge(*raw)
        assert t.before==start and t.after<=t.limit<=96
        assert t.reused in (0,1,3,4)
        if t.shared_from is not None:assert t.before==t.after
        start=t.after
        yield t

def panels():
    # Keep the sealed measurement intact. Apply the correction by id,
    # never by a mutable printed country name or by a raw score.
    p=read("charges192.json")
    raw=(base/"paid190.json").read_bytes()
    assert hashlib.sha256(raw).hexdigest()==p["original"]
    data=json.loads(raw)["original"]
    historical=json.loads((base/"admission185.json").read_bytes())
    listed=historical["rows"]
    old={j:row for j,row in p["omitted"]}
    assert len(old)==len(p["omitted"])==42
    assert set(old)=={j for j,r in enumerate(listed)if not r[2]}
    extra={}
    for j,row in old.items():
        steps=list(ledger(row))
        assert steps[-1].after==listed[j][-2][0]
        later=[t for t in steps if t.followup_cost]
        if later:extra[j]=later
    assert set(extra)=={162,182}
    source={j:r for j,r in enumerate(listed)}
    assert len(p["cuts"])==len(p["extra"])==len(extra)
    assert p["cuts"]==[[j,5,1,4857,0,9,91,1,4]for j in extra]
    byid={r[0]:r for r in data}
    assert sum(r[1]for r in data)==21524 and len(byid)==len(data)==293
    verified=set()
    for j,versions,revised,signature in p["extra"]:
        assert j not in verified and j in extra
        verified.add(j)
        assert source[j][9]==signature
        assert [t.root for t in extra[j]]==[8,7] and all(t.followup_cost==1 for t in extra[j])
        prior,wider,defer,billed,direct,new=versions
        assert prior==defer==[67,8,2,57,20,4,[1,3,4]]
        assert billed==direct==new==wider==[66,8,1,57,20,4,[1,3,4]]
        assert source[j][-2]==source[j][-1] and prior[:6]==source[j][-2][:6]
        a=list(ledger(old[j]))
        b=list(ledger(revised))
        assert b[-1].after==billed[0]
        work=[v for v in p["credit"]if v[0]==j]
        assert [t.root for t in a if t.stage==3]==[v[1]for v in work]
        credit=0
        for x,y in zip(a,b,strict=True):
            assert (x.stage,x.root,x.draw,x.limit,x.reused,x.value,x.complete,x.shared_from)==(
                    y.stage,y.root,y.draw,y.limit,y.reused,y.value,y.complete,y.shared_from)
            assert x.before-y.before==credit
            if x.stage==3:
                _,_,d,spent,skip,total,option=work.pop(0)
                assert (x.draw,y.after-y.before,int(x.root==7))==(d,spent,skip)
                credit+=skip
                assert total==credit and option==0
            assert x.after-y.after==credit
        assert credit==1 and not work
        assert byid[j][1:3]==[prior[0],prior[5]]
        assert sorted(t[0]for t in byid[j][3])==prior[6]
        byid[j][1]=billed[0]
    assert verified==set(extra)
    assert sum(r[1]for r in data)==21522 and sum(len(r[3][0][-1])for r in data)==1955
    return data

def compare(data):
    paid={j:(b,w,{r[0]:r for r in rows})for j,b,w,rows in data}
    raw=read("draws192.json")
    inputs={(j,i):r for j,i,r,f in raw["plans"]}
    expected={(j,i,k)for j,(b,w,offers) in paid.items() for i,k in combinations(offers,2)
              if offers[i][1]!=offers[k][1] and offers[i][-1]==offers[k][-1]}
    assert len(expected)==len(raw["records"])==103
    assert {tuple(r[:3])for r in raw["records"]}==expected
    assert len({j for j,i,k in expected})==81
    assert set(inputs)=={(j,x)for j,i,k in expected for x in (i,k)}
    assert len(inputs)==len(raw["plans"])==173 and sum(map(len,inputs.values()))==1651
    stages,pairs=Counter(),Counter()
    counts=Counter()
    for j,i,k,sections,flags in raw["records"]:
        assert sections and len(flags)==5 and any(flags)
        _,w,offers=paid[j]
        left,right=offers[i],offers[k]
        latest=0
        for a,b,v in zip(inputs[j,i],inputs[j,k],left[-1],strict=True):
            for number,base,coord,fingerprint in (a,b):
                assert isfinite(number) and len(fingerprint)==16
                assert int(number+(.5 if number>=0 else -.5))==base
            rank=2 if a[1]!=b[1] else 1 if a[0]!=b[0] else 0
            if rank==0:assert a==b
            if rank==2:assert a[1]!=v or b[1]!=v
            stages[rank]+=1
            latest=max(latest,rank)
        pairs[latest]+=1
        counts.update(final=left[4]==right[4],winner=w in (i,k),history=flags==[0,0,0,0,1])
    assert stages=={0:291,1:719,2:27} and pairs=={0:34,1:57,2:12}
    assert counts=={"final":89,"winner":52,"history":9}
    for j,i,draws,detail in raw["plans"]:
        if j!=54:continue
        order=next(x for x in detail["M"]if x[0]==3)
        assert order[1:3]==[0,9810] and order[10:13]=={
            1:[2814,311,2452],9:[2811,104,2659],10:[2808,0,2763]}[i]
        assert detail["S"][-1][-1]==draws[0][0] and detail["T"]==[[0,24,881]]
        assert all(x[1]==t for x,t in zip(draws,paid[54][2][i][-1],strict=True))
    return stages,pairs,counts

if __name__=="__main__":
    data=panels()
    print(len(data),sum(r[1]for r in data),sum(len(r[3][0][-1])for r in data))
    print(compare(data))
