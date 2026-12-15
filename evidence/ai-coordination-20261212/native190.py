"""Reconcile rational witnesses with the actual C++ scoring operation on this archive."""
from pathlib import Path
from fractions import Fraction as F
import sys, subprocess, json
from collections import Counter
if not __debug__:raise RuntimeError("enable checks")
base=Path(__file__).resolve().parent
sys.path.insert(0,str((Path(sys.argv[2]) if len(sys.argv)>2 else base.parents[1]) / "tools"))
from strategy_lab.coupling import oracle_range
from strategy_lab.continuation import Objective
from strategy_lab.batches import integer_risk

def variants(w):
    # Enumerate all possible multiplicities from the archive's commander count bound.
    a=(F(1,4)-w)/F(45,1000)
    return {0.25-0.045*int(i*a)/i for i in range(1,33) if (i*a).denominator==1}

def record(tag,w,ys,adjust=0):
    v=tuple(ys)
    m,t=integer_risk(v)
    exact=Objective(w,adjust).apply(m,t)[1]
    for y in variants(w):
        k=(y,max(-adjust,0),max(adjust,0),len(v),*v)
        assert lookup.setdefault(k,(m,t,exact))==(m,t,exact)
        counts[tag]+=1
        labels.setdefault(k,set()).add(tag)
    return exact

lookup={}
counts=Counter()
labels={}
for j,budget,first,rows in json.loads((base/'paid190.json').read_bytes())['original']:
    w,={F(r[2])for r in rows}
    assert variants(w)
    groups={}
    for i,g,_,offset,score,values in rows:
        assert record('committed',w,values,offset)==score
        c=[v+offset for v in values]
        groups[g]=max(c,groups.get(g,c))
    for g,values in groups.items():
        others=[u for group,u in groups.items() if group!=g]
        r=oracle_range(others,[values],w)
        for key,items in (("observed",[(*others,values)]),
                          ("witness",[a.kept+a.withdrawn for a in
                                      (r.minimum,r.maximum,r.integer_min.witness,r.integer_max.witness)])):
            for v in items:
                record(key,w,map(max,zip(*v)))
                record(key,w,map(max,zip(*v[:-1])))
job="".join(" ".join(map(str,r))+"\n" for r in lookup)
proc=subprocess.run([sys.argv[1]],input=job,capture_output=True,text=True,check=True,timeout=20)
miss=Counter()
for (key,answer),line in zip(lookup.items(),proc.stdout.splitlines(),strict=True):
    actual=tuple(map(int,line.split()))
    if actual!=answer:
        miss.update(labels[key])
        print(key,actual,answer,labels[key])
print(dict(counts),len(lookup),dict(miss))
assert not miss
