"""A paid probe is a full reaction inquiry. Preserve admission, spend only on new work."""
import sys
from pathlib import Path
from collections import Counter
inputs=sys.argv
prior,out=map(Path,inputs[16:18])
art=out/'exact'
sys.argv=inputs[:17]
sys.path.insert(0,str(prior/'public'))
sys.path.insert(0,str(Path(__file__).resolve().parent))
from load184 import updated,arm as first,used,scope,controls,table,sha,load,run,origin
from paths178 import plans,index
from projection167 import projections
from audit145 import check_arm
from compare173 import same
sys.argv=inputs
assets=Path(inputs[18]) if len(inputs)>18 else None
def collect(art,targets,assets):
    if assets and not (art/"96").exists():
        run(art,assets,"96",art/"build/probe.exe",96,0,[[k,updated[k].brief[1],index[k]] for k in targets])
    return load(art,'96',targets,{h:updated[h].brief for h in targets},96,0)

def seats(z):
    return {int(c[1])for c in z.candidates if c[8]=='3'} if z.meta[7]=='1' else set()

def validate(data):
    for k,v in data.items():
        u=updated[k]
        assert v.pool==u.pool and v.directives==u.directives and v.brief[:14]==u.brief[:14] and v.route==u.route
        assert all(a[3]==b[3] and a[10]==b[10] and a[13]==b[13] for a,b in zip(v.candidates,u.candidates,strict=True))
        if not hasattr(v,"projections"):v.projections=projections(v,plans[k])
    check_arm(data)

tests=set(used)|controls
selected=[k for k in first if k in tests]
exact=collect(art,selected,assets)
checks=art/'96/detail.tsv.cuts'
counter=art/'96/detail.tsv.work'
seal=art/'96/observations.sha256'
if assets and not seal.exists():
    with seal.open("x")as f:print(sha(checks),sha(counter),file=f)
assert seal.read_text().split()==[sha(checks),sha(counter)]
hits=[]
for r in checks.read_text().splitlines():
    k,*v=r.split()
    seq,source,tile,need,cursor,cap,first_response,n=map(int,v)
    assert k in used and 0<=need<4 and 0<=cursor<=cap<=96 and first_response in(0,1) and n>=0
    hits.append((k,seq,source,tile,need,cursor,cap,first_response,n))
work={k:{} for k in exact}
for r in counter.read_text().splitlines():
    k,*v=r.split()
    i,d,paid,s,x,y=map(int,v)
    assert (i,d) not in work[k] and min(paid,s,x,y)>=0
    work[k][i,d]=paid,s,x,y
after=updated|exact
for a in (updated,first,exact):validate(a)
diff={k for k,v in exact.items() if v.events!=updated[k].events}
changed={k for k,v in exact.items() if v.chosen!=updated[k].chosen}
assert changed<=diff<={t[0]for t in hits}<=used
assert all(same(exact[k],updated[k])for k in controls)
def entries(v):
    return {(int(x[2]),int(x[3])):(int(x[5])-int(x[4]),int(x[8]),int(x[9]))for x in v.events if x[:2]==["E","3"] and len(x)==10}
ct=Counter()
incorrect={}
for k,z in exact.items():
    x,y=entries(updated[k]),entries(z)
    assert y.keys()==work[k].keys(),k
    for j,(p,h,reg,extra) in work[k].items():
        assert 0<=p<=y[j][0]
        p=y[j][0]
        if j not in x:ct["added"]+=1;continue
        cost,value,done=x[j]
        ct["orig"]+=cost
        ct["paid"]+=p
        ct["saved"]+=h
        ct["values"]+=y[j][1:]!=x[j][1:]
        if cost!=p+h:
            ct[(p+h-cost)]+=1
            incorrect.setdefault(k,[]).append((j,cost,p,h,value,done))
    ct["missing"]+=len(x.keys()-y.keys())
if __name__=="__main__":
    print(len(hits),len(used),len(diff),len(changed),sorted(changed)[:9])
    print(Counter((v.meta[7],k in diff,seats(updated[k])!=seats(v),int(updated[k].brief[18])>int(v.brief[18]))for k,v in exact.items()))
    print(ct,len(incorrect));print(list(incorrect.items())[:5])
