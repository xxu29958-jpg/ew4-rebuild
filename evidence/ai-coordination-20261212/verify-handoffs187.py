"""Bind conditional winner identities to the paid records and count distinct execution windows."""
from collections import Counter
from pathlib import Path
import json
if not __debug__:
    raise RuntimeError("keep assertions enabled")
def load(file):
    return json.loads(Path(__file__).with_name(file+".json").read_bytes())
report=load("handoffs187")
paths=report["paths"]
wide=load("wide185")
names=wide['inputs']
pairs={(i,m,t):a for i,m,t,b,a in wide['rows']if m}
changes={(i,m) for (i,m,t),a in pairs.items() if t==11 and a[-1]not in(8,pairs[i,m,10][-1])}
new={(i,m,t):a for i,m,t,p,h,a,*unused in load("release186")["panels"]}
slots={}
horizons={}
for name,info,count,m,t,price,s,f,n,items,*etc in load("tree185"):
    k=names.index(name),m,t
    winner,=[a[0]for a in items if a[-1]]
    slots[k]=(price,winner)
    horizons[k]={i:d for i,c,v,d,x,w in items}
flips=set()
lower=set()
for (i,m,t),(p,w)in slots.items():
    if t!=10:continue
    if slots[i,m,11][1]not in(8,w):flips.add((i,m))
    if any(d==4 and horizons[i,m,11][j]<4 for j,d in horizons[i,m,10].items()):lower.add((i,m))
assert len(changes)==18 and len(flips)==15 and len(lower)==3 and not lower&flips
expected={}
for i,m in changes:
    assert i==7
    for tag,t in [('before',10),('before',11),('after',11)]:
        a=(new if tag=='after' else pairs)[i,m,t]
        expected[tag,i,m,t]=(a[0],a[-1])
        assert a[5]==(4 if tag=='before' and t==11 else 10)
    assert pairs[i,m,10][4]==0
for i,m in flips|lower:
    for t in (10,11):expected['after',i,m,t]=slots[i,m,t]
seen={}
ids={}
trial={}
for tag,i,m,t,cost,w,p in report['cases']:
    k=tag,i,m,t
    assert k not in trial and (cost,w)==expected[k] and 0<cost<=96
    assert p==ids.setdefault((i,w),p)
    src=paths[p]
    assert seen.setdefault(i,src["source"])==src["source"]
    trial[k]=p
assert expected.keys()==trial.keys()and len(seen)==len(set(seen.values()))==7
assert len(paths)==len(ids)==23 and set(ids.values())==set(range(len(paths)))
assert report['stored']==ids[7,7]
assert len({x["settled"][2]for x in paths})==len(paths)
metric=Counter()
for x in paths:
    who=x['actor'][2]
    assert x['random'][3]==x['random'][4]and len(x['random'])==6
    assert all(len(y)==64 for y in x['settled']+x['random']+[x['commands'],x['outcomes'],x['plans']])
    pre,end=x['cash']
    assert all(m>=m0>=0 and j>=j0>=0 for m,j,f,m0,j0,*r in x["cash"])
    for i in range(3):
        assert 0<=sum(row[6+i]for row in x['directives'])<=max(0,pre[i])
    orders={row[0]:row for row in x["directives"]}
    assert len(orders)==len(x['directives'])and x['plan'][1:]==orders[x['plan'][1]][:3]
    assigned=x["assigned"]
    assert len(assigned)==len({r[1]for r in assigned})==sum(t[-1]for t in orders.values())
    assert all(sum(1 for r in assigned if r[0]==s)==d[-1]for s,d in orders.items())
    for r in assigned:
        assert r[10:12]==[1,1]and r[-3:]==orders[r[0]][:3]
    for s,r in zip(x['submitted'],x['action'],strict=True):
        assert s[6:]==r[:4]+r[5:6]and r[4]==1
    f=x['end']
    assert f[0]=='player' and f[5]==len(x['next']) and f[6]==sum(y[-1]for y in x['next'])
    assert all(0<=a[-1]<=96 for a in x['next'])
    assert all(a[8]==who and a[1]!=who and a[2]in(3,10)for a in x['attacks'])
    metric.update(assigned=len(assigned),home=len(x['action']),next=f[5],later=f[4],incoming=len(x["attacks"]))
assert metric==dict(assigned=160,home=590,next=702,later=10749,incoming=152)
print("distinct windows",len(paths),metric)
a,b,c=(paths[ids[7,k]]for k in(10,4,7))
assert {k for k in a if a[k]!=b[k]}=={'plan','directives','end','settled','comparison'}
assert a['plan'][1:]==b['plan'][1:]and a['end'][:-1]==b['end'][:-1]
assert b['comparison']==[[0,1,1,1]]*2 and a['comparison']==[[1,1,1,1]]*2
assert len(a['action'])==29 and len(c['action'])==31 and a['end'][4]==498 and c['end'][4]==502
assert any(z[:3]==[1,4842,5057]and z[5]==513 and z[16]==1 for z in a['action'])
assert [q[6]for q in a["site"]]==[46,212]and a["site"][-1][10:13]==[0,-1,1]
assert a['end'][8:10]==[1,-1]and c['end'][8:10]==[5,-1]
for path,goal in ((a,[6,0,5057]),(c,[10,1,26754])):
    assert dict(path['countries'])[5]=="ned"
    assert [p[2:5]for p in path["next"]if p[1]==5]==[goal]

def projections(x):
    return dict(
        reserve=sorted((r[1],r[0],r[-2],r[-1])for r in x['assigned']),
        front=x['plan'][1:],
        first=x['action'][0],
        local=[row[:4]+row[5:6]for row in x["action"]],
        later=x["commands"],other=[t[:5]for t in x['next']],
        direct=x["attacks"],home_rng=x["random"][3],post_rng=x["random"][-1])
result=Counter()
for i,m in flips|lower:
    l,r=(trial['after',i,m,t]for t in(10,11))
    assert (l==r)==((i,m)in lower)
    if l==r:continue
    a,b=map(lambda p:projections(paths[p]),(l,r))
    result.update({k:int(a[k]!=b[k])for k in a})
print("conditional narrow switches",len(flips),result,"unchanged horizon cases",len(lower))
assert [result[k]for k in ("reserve","first","local","later","other","direct","home_rng","post_rng")]==[10,0,9,8,6,7,7,8]
