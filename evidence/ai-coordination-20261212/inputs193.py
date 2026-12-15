"""Compare proposed equivalences only on the actual ordered inputs."""
import sys,json
from itertools import combinations
from pathlib import Path
from collections import Counter,defaultdict
if not __debug__:raise RuntimeError("enable checks")
args=sys.argv
here=Path(args[1])
out=Path(args[20])
sys.path[:0]=[str(here),str(Path(__file__).resolve().parent)]
sys.argv=args[:20]
from spend192 import corrected as current,sha,index,collect,comparable
from projection167 import projections
from paths178 import plans
from run173 import live
sys.argv=args
def money(k):
    z=live[k]
    assert z['I'][0].source==current[k].brief[1]
    t=z['B'][0].tick
    cash={r.sector:(r.gold,r.ind)for r in z['L']if r.tick==t}
    assert tuple(sum(r[c]for r in cash.values()) for c in (0,1))==z['B'][0][5:7]
    return cash
def keys(v,k):
    data=projections(v,plans[k])
    cash=money(k)
    def unit(d,mode):
        x,ids,depart=d
        cover=cash.get(x[0],(0,0))
        req=tuple(max(0,min(a,b))for a,b in zip(x[4:6],cover))
        boost=min(28,req[0]//6+req[1]//2)
        rank=x[3]>=60 or bool(ids)
        if mode==0:return d
        if mode==1:return x,ids
        if mode==2:return x[:6],ids
        if mode==3:return x[:3],rank,x[4:6],ids
        if mode==4:return x[:3],rank,req,ids
        if mode==5:return x[:3],rank,boost,ids
        if mode==6:return x[:3],boost,ids
        if mode==7:return x[:3],ids
    return {i:tuple(tuple(unit(d,mode)for d in a)for mode in range(8))for i,a in data.items()}
def levels(v,k):
    q=keys(v,k)
    active={int(e[2])for e in v.events if e[:2]==["E","3"]}
    final={int(e[2])for e in v.events if e[:2]==["E","4"]}
    approved=[i for i in q if v.candidates[i][3]=='1']
    for i,j in combinations(approved,2):
        a=next((x for x,(b,c) in enumerate(zip(q[i],q[j])) if b==c),8)
        if a==8:continue
        stage=2 if {i,j}<=final else int({i,j}<=active)
        same=v.candidates[i][10]==v.candidates[j][10]
        yield i,j,a,stage,same
if __name__=="__main__":
    rec=[]
    for j,(k,v)in enumerate(current.items()):
        if v.meta[7]=='0':continue
        for r in levels(v,k):rec.append((j,*r))
    print(Counter((a,s,t)for j,x,y,a,s,t in rec))
    for m in range(8):
        print(m, len({j for j,x,y,a,s,t in rec if a==m and s}),[(j,x,y)for j,x,y,a,s,t in rec if a==m and s==2][:6])
    print("budget",[(j,x,y,a,s)for j,x,y,a,s,t in rec if a<=5 and not t][:6])
