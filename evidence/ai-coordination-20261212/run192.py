"""Collect the state immediately after a commitment for paid pairs with equal returns."""
if not __debug__:raise RuntimeError("enable assertions")
import sys,json
from pathlib import Path
from collections import Counter,defaultdict
from itertools import combinations
here=Path(sys.argv[1])
sys.path[:0]=[str(Path(__file__).resolve().parent),str(here)]
args=sys.argv
from spend192 import corrected as current,index,sha,comparable,collect
from paths178 import plans
paid=json.loads((here/"paid190.json").read_bytes())["original"]
def pairs():
    for j,spent,winner,rows in paid:
        k=list(current)[j]
        z=current[k]
        for left,right in combinations(rows,2):
            if left[1]==right[1] or left[-1]!=right[-1]:continue
            a,b=left[0],right[0]
            def fields(c):return {x[0]:(x,units,departure)for x,units,departure in plans[k][c][1][1]}
            f=fields(a);g=fields(b)
            assert set(f)==set(g)
            diff={i for i in f if f[i]!=g[i]}
            yield j,spent,winner,a,b,len(left[-1]),diff,f,g,left,right

cases=list(pairs())
selected={p[0]for p in cases}
assert len(cases)==103 and len(selected)==81
controls={18,157,305}
assert not selected&controls
root=Path(args[19])
assets=Path(args[20])if len(args)>20 else None
keys=[k for j,k in enumerate(current)if j in selected|controls]
res=collect(root,keys,assets)
for k,z in res.items():
    v=current[k]
    assert z.brief[:28]==v.brief[:28],(k,"brief")
    assert comparable(v)==comparable(z) and v.candidates==z.candidates and v.directives==z.directives,k
    assert sha(Path(index[k]))==v.brief[1] and int(z.brief[14])<=96
folder=root/'96'
extra=folder/"detail.tsv.parts"
seal=folder/"parts.sha256"
if assets and not seal.exists():
    with seal.open("x")as f:print(sha(extra),sha(root/"build/probe.exe"),file=f)
assert seal.read_text().split()==[sha(extra),sha(root/"build/probe.exe")]
trace={}
for line in extra.read_text().splitlines():
    k,i,t,label,*r=line.split()
    key=k,int(t)
    if label=='W':
        assert key not in trace
        trace[key]=dict(i=int(i),key=k,n=int(t),rows=defaultdict(list))
    u=trace[key]
    assert u['i']==int(i)>=0
    u['rows'][label].append([float(a)if any(t in a for t in '.eE')else int(a)for a in r])
if __name__=="__main__":
    print(len(res),len(cases),len(trace),Counter(t for x in trace.values()for t in x["rows"]))
