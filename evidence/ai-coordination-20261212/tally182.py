from pathlib import Path
from collections import Counter,defaultdict
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from wide182 import *
from scope182 import first,second,touch,controls
total=Counter()
pairs={}
deltas=Counter()

for k,v in (b|late).items():
    u=prior_arm[k]
    assert u.pool==v.pool and u.meta==v.meta and v.summary==u.summary and u.events==v.events and v.directives==u.directives
    assert u.brief[:20]==v.brief[:20] and u.brief[21:28]==v.brief[21:28]
    total['events']+=len(v.events)
    total['nodes']+=int(v.brief[14])
    total['slots']+=len(v.candidates)
    for i,(r,t) in enumerate(zip(u.candidates,v.candidates,strict=True)):
        if r==t:continue
        assert r[:15]==t[:15] and r[16:]==t[16:]
        assert r[15]=='hold_line' and t[15]=='no_available_unit'
        pairs[k,i]=i==int(u.brief[19])
        deltas[r[16],r[17]]+=1
    assert (u.brief[20]!=v.brief[20])==any(h==k for h,i in pairs)
for k,e,t,*x in second+signals:
    val=updated[k]
    total[t]+=1
    if t=='B':
        if (k,int(x[0])) in pairs:
            assert x[1]=='no_available_unit'and x[2:5]==['0','-1','-1']
        continue
    event=val.events[int(e)]
    assert event[0]=='E'
    i=int(event[2])
    if t=="Y":
        y=list(map(int,x))
    if t=="H":
        assert y[0]==int(x[0]) and y[2]==int(x[3])
        if not y[2]:
            total['no_holders']+=1
            assert int(x[1])==0 and int(x[2])==-1
    if t=="C":
        if x[1]=='depth_fallback':assert y[3]>0
        if x[1]=='restore_link':assert y[2]>0
print(total,len(pairs),len({k for k,i in pairs}),sum(pairs.values()),deltas)

print('zero H old',sum(k in b and t=='H' and bool(int(x[1])) and not int(x[3])for k,e,t,*x in first))
