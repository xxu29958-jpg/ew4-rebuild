"""Reconcile the exact cost of finishing each already started comparison."""
import json
from pathlib import Path
from collections import Counter
if not __debug__:
    raise RuntimeError("checks require assertions")
root=Path(__file__).resolve().parent
def read(file):
    return json.loads((root/file).read_bytes())

wide=read('wide185.json')
history=read('admission185.json')
report=read('release186.json')
before={(k,m,t):v for k,m,t,_,v in wide['rows']if m}
after=before.copy()
partial={k for k,v in before.items()if v[4]}
found=set()
matched=flips=0
for k,m,t,plain,stamp,item,tail,previous,scores in report["panels"]:
    key=(k,m,t)
    old=before[key]
    assert key not in found and key in partial and len(stamp)==64 and plain in(0,1)
    found.add(key)
    matched+=plain
    old_cost,contenders,finalists,rounds,excluded,winner=old
    price,second,third,completed,incomplete,chosen=item
    assert old_cost==91+(t==11) and old_cost<price<=96
    assert contenders==second and finalists==third and rounds+1==completed and incomplete==0
    cohort=sorted(x[0] for x in tail)
    assert finalists==sum(1<<i for i in cohort)and len(cohort)==len(set(cohort))
    assert previous[cohort.index(winner)]==max(previous)and scores[cohort.index(chosen)]==max(scores)
    assert len(scores)==len(previous)==len(tail) and all(type(n)is int for n in previous+scores)
    cursor=old_cost-excluded
    assert cursor>=8 and excluded>0
    for i,start,end,v in tail:
        assert start==cursor and start<end<=96 and type(v)is int
        cursor=end
    assert cursor==price
    if chosen!=winner:
        flips+=1
        assert plain and wide["inputs"][k]=="gbr-4225648176-01_r16_s16036"
        assert (t,winner,chosen,rounds,completed)==(11,4,10,2,3)
    after[key]=item
assert found==partial and (len(found),matched,flips)==(1181,60,18)
for state in (before,after):
    c=Counter()
    for (k,m,t),a in state.items():
        if t!=10:continue
        b=state[k,m,11]
        assert not (a[1]&~b[1] or a[2]&~b[2])
        c.update(pairs=1,paid=a[0]+b[0],rounds=a[3]+b[3],short=b[3]<a[3],unused=a[4]+b[4],
                 change=b[5]not in(a[5],8),extra=b[5]==8)
    print('width eight',c)
    assert c["pairs"]==5445 and c["extra"]==375
    assert [c[n] for n in ("paid","rounds","short","unused","change")]==(
        [879545,49295,1230,24944,18]if state is before else [882970,50476,955,0,0])
archive={r[0]:r[-1]for r in history['rows']}
c=Counter()
for k,target,a,b,h in report['stored']:
    assert a==archive[k][:7]and len(h)==64
    assert a[1:3]==b[1:3]and a[5]==b[5]and sum(b[1:4])==b[0]<=96
    if not target:
        assert a==b
        c["control"]+=1
        continue
    assert 0<a[6]and a[0]<b[0]and a[4]<=b[4]<=a[4]+1
    c.update(target=1,paid=b[0]-a[0],extra=b[4]-a[4],unused=b[6]-a[6])
assert c==dict(target=8,control=8,paid=8,extra=1,unused=-14)
assert report["closed"]==history["timing"]["closed"]
print("natural deltas",c,"closed",len(report["closed"]))
