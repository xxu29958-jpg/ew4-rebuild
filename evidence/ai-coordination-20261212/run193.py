"""Check the projection gate against an independent reconstruction and every charge."""
import sys,json,subprocess
from pathlib import Path
from itertools import combinations
from collections import Counter,defaultdict
if not __debug__:raise RuntimeError("enable checks")
sys.path[:0]=[str(Path(__file__).resolve().parent),sys.argv[1]]
from inputs193 import current,index,collect,sha,comparable,args,here,out,levels,plans,projections,money
from exact185 import validate,seats,table
from load184 import charges
assets=Path(args[21])if len(args)>21 else None
sequence=list(current)
related={k:list(levels(v,k))for k,v in current.items() if v.meta[7]=="1"}
targets={k for k,rows in related.items() if any(0<r[2]<=6 for r in rows)}
controls={sequence[j]for j in (54,18,157,305,388,162,182,4)}
controls.update(list(k for k,v in current.items()if v.meta[7]=="0")[:5])
sel=[k for k in current if k in controls|targets]
arm=collect(out,sel,assets)
record=out/"96/detail.tsv.orders"
seal=out/"96/extra.sha256"
if assets and not seal.exists():
    with seal.open("x")as f:print(sha(record),file=f)
assert seal.read_text().split()==[sha(record)]
sectors,pairs=defaultdict(dict),defaultdict(dict)
for line in record.read_text().splitlines():
    k,t,*s=line.split()
    if t=="S":
        i,*state=map(int,s)
        assert i not in sectors[k]
        sectors[k][i]=state
    else:
        a,b,alike=map(int,s)
        assert t=="E" and (a,b)not in pairs[k] and alike in(0,1)
        pairs[k][a,b]=alike

def proof(k,r):
    x,people,_=r
    sec=x[0]
    if sec not in sectors[k] or sectors[k][sec][-1]:return (sec,r)
    gold,ind,leader,merit,_=sectors[k][sec]
    assert (gold,ind)==money(k).get(sec,(0,0))
    bonus=(merit if leader>=0 else 0)//(2 if people or x[3]>=60 else 4)
    support=min(28,max(0,min(gold,x[4]))//6+max(0,min(ind,x[5]))//2)
    return x[:3],people,bonus,support

basis={}
eligible=Counter()
for k,z in arm.items():
    v=current[k]
    z.finish_started=True
    assert v.route==z.route and v.pool==z.pool and v.directives==z.directives
    assert v.brief[:14]==z.brief[:14] and sha(Path(index[k]))==v.brief[1]
    q=projections(z,plans[k])
    z.projections={i:tuple(proof(k,d)for d in order) for i,order in q.items()}
    ok=[i for i,c in enumerate(z.candidates)if c[3]=="1"]
    basis[k]=q
    assert set(combinations(ok,2))==pairs[k].keys()
    for (i,j),hit in pairs[k].items():
        assert (z.projections[i]==z.projections[j])==hit,(k,i,j)
        if hit:
            assert z.candidates[i][10]==z.candidates[j][10]
            eligible.update(equal=1,new=q[i]!=q[j])
    assert all(a[10]==b[10] and a[13]==b[13]for a,b in zip(v.candidates,z.candidates,strict=True))
validate(arm)
def shared(v):
    return [(t.stage,t.root,t.draw,t.shared_from)for t in charges(v)if t.shared_from is not None]
def same(a,b):
    return a.brief[:28]==b.brief[:28]and a.candidates==b.candidates and comparable(a)==comparable(b)
diff={k for k,z in arm.items()if not same(current[k],z)}
shared_more={k for k,z in arm.items()if shared(z)!=shared(current[k])}
assert diff<=shared_more<=targets
changed={k for k,v in arm.items()if v.chosen!=current[k].chosen}
latest=current|arm
def numbers(d,keys):
    c=Counter()
    for k in keys:
        v=d[k];u=current[k]
        c.update(paid=int(v.brief[14]),stage2=int(v.brief[16]),final=int(v.brief[17]),complete=int(v.brief[18]),
                 failed=v.stats["excluded"],members=len(seats(v)),changed=v.chosen!=u.chosen,
                 deeper=int(v.brief[18])>int(u.brief[18]),lost=int(v.brief[18])<int(u.brief[18]),
                 add=len(seats(v)-seats(u)),drop=len(seats(u)-seats(v)),shared=len(shared(v)))
    return dict(c)
if __name__=="__main__":
    print("target,actual,nochange",len(targets),len(arm),len(diff),len(shared_more),len(changed))
    print(sum(map(len,pairs.values())),eligible)
    print("initial",numbers(current,related),"now",numbers(latest,related))
    for k in sequence:
        if k not in changed and not(k in diff and seats(current[k])!=seats(latest[k])):continue
        u,v=current[k],latest[k]
        print(sequence.index(k),k,u.brief[14:20],v.brief[14:20],seats(u),seats(v),u.brief[21:28]==v.brief[21:28])
