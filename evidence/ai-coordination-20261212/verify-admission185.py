"""Independent consistency checks on published, decision-local records. No saves or games required."""
import json
from pathlib import Path
from collections import Counter, defaultdict
from statistics import median

if not __debug__:
    raise RuntimeError("assertions required")
root=Path(__file__).resolve().parent

def read(name):
    return json.loads((root/name).read_bytes())

def columns(rows):
    return [sum(s)for s in zip(*rows,strict=True)]

def original():
    data=read("admission185.json")
    rows=data["rows"]
    assert len(rows)==len({r[0] for r in rows})==448
    assert columns([r[1:9]for r in rows])==[293,406,411,290,154,233,7,7]
    changed=set()
    for k,(h,p,possible,trial,exact,plain,diff,choice,result,receipt,key,a,b)in enumerate(rows):
        assert len(h)==16 and len(receipt)==len(key)==64
        assert choice==int(a[5]!=b[5])==result and choice<=plain<=exact<=trial
        assert choice<=diff<=possible<=trial
        assert a[1]==b[1]and a[7]==b[7] and b[4]>=a[4]
        if choice:changed.add(k)
        if not diff:assert a==b
        for z in (a,b):
            assert sum(z[1:4])==z[0]<=96 and 0<=z[6]<=z[0]
            if p:assert z[5]in z[7]and not any(z[8:])
            else:assert not z[7]and 0<=z[9]<=z[8]
    for p in (0,1):
        for i in (-2,-1):
            print("tree" if not p else "panel",i,columns([r[i][:5]+[r[i][6]]+r[i][8:]for r in rows if r[1]==p]))
    for tag,n in (("hits",15724),("trial_hits",21194)):
        seen=set()
        for k,r,source,target,pred,used,cap,stage,size in data[tag]:
            assert rows[k][3] and r>0 and source>=0 and 0<=pred<4 and 0<=used<=cap<=96
            assert stage in(0,1) and size>=0
            seen.add(k)
        assert len(data[tag])==n and len(seen)==285
        assert {i for i,r in enumerate(rows)if r[6]}<=seen
    assert len(data["alternatives"])==231
    for i in (1,2):
        c=Counter()
        for record in data["alternatives"]:
            key,z=record[0],record[i]
            u=rows[key][-2]
            assert sum(z[1:4])==z[0]<=96
            c.update(paid=z[0],draws=z[4],changed=z[5]!=u[5],reduced=z[4]<u[4],members=z[6]!=u[7])
        print("alternative",i,c)
    credit=defaultdict(lambda:[0,0])
    keys=set()
    for k,i,d,old,spent,refund,score,ok,c1,c2,optional in data["credits"]:
        assert (k,i,d)not in keys
        keys.add((k,i,d))
        assert old==spent+refund and min(spent,refund)>=0 and ok==1
        credit[k][int(i==optional)]+=refund
        assert credit[k]==[c1,c2]
    assert len(keys)==1361 and columns([r[3:6]for r in data["credits"]])==[5824,4473,1351]
    for k,cs in credit.items():
        assert rows[k][-2][2]-rows[k][-1][2]==sum(cs)
    held=data["held"]
    assert len(held)==293 and columns([x[1:3]for x in held])==[3665,5077]
    for k,x,y,h in held:
        assert len(h)==64 and 0<x<=y
        assert [x,y]==[v[4]*len(v[7])for v in rows[k][-2:]]
    for k,a,b in data["trees"]:
        left,right=[{(j,d):r for j,d,*r in arm}for arm in (a,b)]
        assert len(left)==len(a)and len(right)==len(b)
        for group,brief in zip((a,b),rows[k][-2:],strict=True):
            assert [len(group),sum(r[2]==4 for r in group),sum(r[3]for r in group)]==brief[8:]
            assert sum(1+sum(r[4:7])for r in group)+brief[1]==brief[0]
        for j,x in left.items():
            y=right[j]
            assert y[0]>=x[0]and y[1]<=x[1]and y[5]>=x[5]
    found=set()
    c=Counter()
    for k,proof in data["observations"]:
        found.add(k)
        assert [p[0]for p in proof["headers"]]==[v[5]for v in rows[k][-2:]]
        a,b=proof["directives"]
        assert a!=b and [r[:4]for r in a]==[r[:4]for r in b]
        obs=proof["observed"]
        assert obs[0]=="player"and obs[-2]==1 and all(t[4]for t in proof["actions"])
        c.update(cached=proof["cached"],commands=len(proof["actions"]),responses=obs[1],reviews=obs[2],incoming=len(proof["attacked"]))
    assert found==changed and (c["cached"],c["commands"],c["responses"],c["reviews"])==(4,34,1051,163)
    print("successors",c)
    timing=data['timing']
    assert len(timing['closed'])==11 and sum(j[1]for j in timing['closed'])==1055
    for batch in timing['times']:
        values=sorted(x/1e6 for t,_ in batch for x in t)
        assert len(values)==96 and values[0]>0
        print("median/p95 ms, peak MiB",median(values),values[(95*len(values)-1)//100],max(x[1]for x in batch)/2**20)

def narrow():
    _,old=read("tree179.json")
    new=read("tree185.json")
    def details(r):
        offers={i:(paid,n,d,val,chosen)for i,paid,n,d,val,chosen in r[9]}
        win,=[i for i,t in offers.items()if t[-1]]
        matches={}
        cursor=r[6]
        for x,y in zip(*r[10:12],strict=True):
            i,d,lo,hi,cap,value,ok=x
            assert [i,d]==y[:2]and cursor==lo<=hi<=cap<=96 and hi-lo==1+sum(y[4:7])
            k=r[9][i][0],d
            assert k not in matches
            matches[k]=value,ok,*y[2:]
            cursor=hi
        assert cursor==r[5] and sum(t[0] for t in offers.values())==cursor
        return offers,win,matches
    assert len(old)==len(new)==264
    for rows in (old,new):
        c=Counter()
        for a,b in zip(rows[::2],rows[1::2],strict=True):
            s,i,u=details(a)
            t,j,v=details(b)
            assert a[:4]==b[:4] and a[4]==10 and b[4]==11 and s.keys()<t.keys()
            opt,=t.keys()-s.keys()
            lost=[k for k in s if s[k][2]>=4>t[k][2]]
            flip=j not in (i,opt)
            c.update(visits=len(u)+len(v),paid=a[5]+b[5],winner=j==opt,flip=flip,shallow=bool(lost),
                     both=bool(lost)and flip,missing=len(lost),first=sum(s[k][1]>0==t[k][1]for k in s))
            for k in u.keys()&v.keys():
                c['lost_result']+=u[k][1] and not v[k][1]
                if u[k][1] and v[k][1]:
                    c.update(aligned=1,cut=v[k][3]and not u[k][3],changed=u[k][0]!=v[k][0])
        print("narrow",c)
        assert c['first']==0
        assert (c['shallow'],c['missing'],c['lost_result'],c['flip'])==((11,12,4,12) if rows is old else (3,3,0,15))
    for x,y in zip(old,new,strict=True):
        s,_,u=details(x)
        t,_,v=details(y)
        assert x[:5]==y[:5] and s.keys()==t.keys() and len(v)>=len(u)
        assert all(t[k][2]>=4 or s[k][2]<4 for k in s)
        assert all(v[k][2]>=u[k][2]and v[k][3]<=u[k][3]for k in u.keys()&v.keys())

def wide():
    data=read("wide185.json")
    cases=data["inputs"]
    assert len(cases)==len(set(cases))==11
    tables=[{},{}]
    for k,m,t,a,b in data["rows"]:
        assert 0<=k<11 and (m==0 and t==11 or m.bit_count()==8 and 0<m<4096 and t in(10,11))
        assert (k,m,t)not in tables[0]
        for state,row in zip(tables,(a,b),strict=True):
            paid,contender,finals,draws,discard,w=row
            assert 0<=discard<paid<=96 and draws>0 and finals&(1<<w) and not finals&~contender
            state[k,m,t]=row
        assert a[1:3]==b[1:3]and a[3]<=b[3]
    assert len(tables[0])==10901
    for state in tables:
        c=Counter()
        for (k,m,t),a in state.items():
            if t!=10:continue
            b=state[k,m,11]
            assert not (a[1]&~b[1] or a[2]&~b[2])
            c.update(pairs=1,paid=a[0]+b[0],rounds=a[3]+b[3],lost=b[3]<a[3],discard=a[4]+b[4],
                     interrupted=int(a[4]>0)+int(b[4]>0),ordinary_switch=b[5]not in(a[5],8),u=b[5]==8)
        print("wide",c)
        assert c["pairs"]==5445 and c['u']==375
        assert [c[t]for t in ("rounds","lost","ordinary_switch","discard")]==(
            [29196,980,0,33463]if state is tables[0]else[49295,1230,18,24944])
    return cases,tables

if __name__=="__main__":
    original()
    narrow()
    wide()
