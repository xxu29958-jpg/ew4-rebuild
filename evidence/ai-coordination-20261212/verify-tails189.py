"""Run from this directory, optionally with the built risk189 executable."""
from pathlib import Path
import sys,subprocess
where=Path(__file__).resolve().parent
here=Path(sys.argv[2]) if len(sys.argv)>2 else where
sys.path.insert(0,str(where))
from tails189 import read,status,question,Counter,math
from readshadow189 import read_shadow

archive,ans,prices,unseen=read_shadow(here,where)
prior=read(here,"admission185")
def compare(x):
    t=x.path[-1]
    i=t[0]
    actual=ans[question(x,t)]
    (winner,score)=x.substitute(actual[0])
    repeat=len(x.rows[i])>1
    (without,s0)=x.substitute(None)if status(t)!="open" and repeat else (x.winner,x.scores[i])
    proposed=x.scores|{i:score}
    diff=lambda j:proposed[winner]-proposed[j]
    return actual[0],winner,without,diff(x.winner),diff(without)
def metrics(q):
    c=Counter()
    for x in q:
        v,j,k,d,e=compare(x)
        t=x.path[-1]
        c.update(n=1,visits=len(x.path),nodes=x.paid)
        if status(t)=="open":
            assert v==t[5]and j==k==x.winner
            continue
        c.update(capped=1,lower=v<t[5],higher=v>t[5],change=j!=x.winner,
                 dropped=k!=x.winner,errors=k!=j,single=len(x.rows[t[0]])==1,
                 original_loss=d,drop_loss=e,original_ties=(j!=x.winner and not d),drop_ties=(k!=j and not e))
    return c

def separate():
    cases={x.idx:x for x in archive.both}
    category=lambda i,j:"optional"if j==8 else "same" if i==j else "incidental"
    def key(x,y):
        return (category(x.winner,y.winner),category(compare(x)[1],compare(y)[1]))
    return Counter(key(a,cases[k,m,11])for(k,m,t),a in cases.items()if t==10)
def checks(x,i,values):
    _,w,fee,credit,_=x.weights[i]
    n=len(values)
    assert 0<=w<1 and n
    key=(w,fee,credit,n,*values)
    request=(math.trunc(sum(values)/n),math.trunc(sum(sorted(values*4)[:n])/n),x.value(i,values))
    assert native.setdefault(key,request)==request
    return request[2]
def threshold(x):
    # Minimum inclusive final raw value at which its own proposal wins.
    # All other rows stay fixed. Do not invert a continuous substitute.
    i=x.path[-1][0]
    prefix=x.rows[i][:-1]
    def selected(v):
        w,score=x.substitute(v)
        assert checks(x,i,prefix+[v])==score
        return w==i
    lower=-(1<<31)
    upper=(1<<31)-1
    assert not selected(lower) and selected(upper)
    while upper-lower>1:
        mid=(lower+upper)//2
        if x.substitute(mid)[0]==i: upper=mid
        else: lower=mid
    assert not selected(upper-1) and selected(upper)
    t=x.path[-1]
    v,j,k,d,e=compare(x)
    assert (v>=upper)==(j==i) and (t[5]>=upper)==(x.winner==i)
    checks(x,i,prefix+[v])
    if prefix:checks(x,i,prefix)
    return upper

def match():
    counts=Counter()
    receipts={}
    for x in archive.both:
        k,m,t=x.idx
        for r in x.path:
            i,d=r[:2]
            if i==8:continue
            if t==10:
                assert (k,m,i,d) not in receipts
                receipts[k,m,i,d]=x,r
            else:counts['compared']+=1
    for x in archive.both:
        k,m,t=x.idx
        if t==10:continue
        for r in x.path:
            i,d=r[:2]
            if i==8 or (k,m,i,d) not in receipts:continue
            other,row=receipts[k,m,i,d]
            counts['paired']+=1
            if r[5]==row[5]:continue
            counts['different']+=1
            if status(row)==status(r)=='open':
                counts['open']+=1
                assert question(x,r)!=question(other,row)
    return counts
native={}
look=read(here,"handoffs187")
known={(k,w):ix for tag,k,m,t,cost,w,ix in look["cases"]if tag=="after"}
def handoff_check():
    for x in archive.both:
        k,m,t=x.idx
        v,w,d,*_=compare(x)
        if w==x.winner:continue
        yield x.idx,x.winner,w,known.get((k,x.winner)),known.get((k,w))
def hdiff():
    rows=[(x,y) for j,i,k,x,y in handoff_check() if x is not None and y is not None]
    for a in [rows,sorted(set(rows))]:
        yield [len(a),*(sum(look["paths"][x][t]!=look["paths"][y][t]for x,y in a)for t in ("action","commands","attacks"))]
def verify_branch(x):
    home=x["action"]
    replies=x["results"]
    assigned=x["assigned"]
    order,=x["orders"]
    lead=x["plan"][2:]
    assert x["turn"]==1 and x["owner"]==22 and x["nation"]=="sia"
    assert lead==order[:3]
    assert order[10]==len({a[1]for a in assigned})==len(assigned)
    assert all(w[17:20]==lead and w[0]==lead[0]for w in assigned)
    for r,a in zip(x["intents"],home,strict=True):
        assert r[4:8]==a[:4] and r[8]==a[5] and a[4]
    assert x["cash"][0][:3]==[120,45,350] and x["cash"][1][:3]==[60,45,350]
    assert [sum(r[j]for r in home)for j in range(17,20)]==[60,0,0]
    last=x["end"]
    assert last[0]=="player" and last[1]==2 and last[3:7]==[
        len(x["actors"]),len(replies),len(x["later"]),sum(r[8] for r in x["later"])]
    assert all(0<=r[8]<=96 for r in x["later"])and x["streams"][3]==x["streams"][4]
    live={(t,k)for t,k,name in x["actors"]}
    assert all(k!=x["owner"]for _,k in live)
    assert all(tuple(r[:2])in live for r in x["later"]+replies)
    attacks=[r for r in replies if r[8]==22 and r[2]in(3,10)]
    goals=[r[4]for r in x["later"]if r[1]in(28,30)]
    assert [r[2]for r in x["actors"]if r[1]in(28,30)]==["vnm","bur"]
    return (len(home),len(replies),len(attacks),home[0][1],len(assigned),goals)

def changes(a,b,field,stop):
    def steps(x,k):
        return [r[:stop] for r in x[field] if r[1]==k]
    return sorted(k for k in {r[1]for x in (a,b)for r in x[field]} if steps(a,k)!=steps(b,k))

def siam():
    cases={x.idx[0]:x for x in archive.base if compare(x)[1]!=x.winner}
    branches=read(where,"siam189")
    assert [r[0]for r in branches]==list(cases)==[260,336]
    for i,a,b in branches:
        x=cases[i]
        assert a["source"]==b["source"]==prior["rows"][i][0]
        assert a["active"]==b["active"] and a["streams"][0]==b["streams"][0]
        assert a["plan"][0]==x.winner and b["plan"][0]==compare(x)[1]==1
        assert a["streams"][3]!=b["streams"][3]
        assert all(p!=q for p,q in zip(a["settled"],b["settled"],strict=True))
        assert b["plan"][2:]==[16,1,20909]
        assert changes(a,b,"later",5)==[28,30]
        acts=changes(a,b,"results",7)
        assert acts==([0,1,28,30,31] if i==260 else [28,30,31])
        yield verify_branch(a),verify_branch(b)

def check():
    paths={i:y for i,old,y in prior["trees"]}
    assert set(paths)=={x.idx[0] for x in archive.base}
    for x in archive.base:
        j=x.idx[0]
        assert x.table["paths"]==paths[j]
        r=prior["rows"][j][-1]
        assert (x.paid,len(x.market),x.winner,len(x.path))==(r[0],r[1],r[5],r[8])
    for x,r in zip(archive.both,read(here,"tree185"),strict=True):
        assert x.paid==r[5]
    thresholds={}
    for x in archive.base+archive.both:
        for i in x.scores:
            checks(x,i,x.rows[i])
        if status(x.path[-1])!="open":
            assert x.path[-1][3]==96
            thresholds[x.idx]=threshold(x)
    assert len(thresholds)==337
    assert [thresholds[i,0,0]for i in (114,260,336,428)]==[165,67,68,410]
    assert metrics(archive.base)==Counter(n=155,visits=3807,nodes=14845,capped=120,lower=59,higher=3,
               change=2,dropped=2,errors=4,original_loss=5,drop_loss=57)
    assert metrics(archive.both)==Counter(n=264,visits=4584,nodes=25297,capped=217,lower=103,higher=36,
               change=12,dropped=14,errors=10,single=9,original_loss=55,drop_loss=60,drop_ties=2)
    assert separate()==Counter({("same","same"):92,("same","optional"):2,("same","incidental"):1,
        ("optional","optional"):22,("incidental","incidental"):6,("incidental","same"):9})
    assert match()==Counter(compared=2059,paired=1627,different=120,open=65)
    assert list(hdiff())==[[9,4,4,4],[8,4,4,4]]
    assert list(siam())==[
        ((5,88,5,22855,1,[21989,21989]),(7,88,4,20909,1,[21988,22638])),
        ((7,48,4,22855,4,[21989,21989]),(6,52,5,20909,1,[22638,22638]))]
    print("419 trees, 337 boundaries, 246 separate questions, 14 selection changes, 4 responses")
    if len(sys.argv)>1:
        proc=subprocess.run([sys.argv[1]],input="".join(" ".join(map(str,r))+"\n"for r in native),
                            text=True,capture_output=True,check=True,timeout=15)
        for (key,expected),line in zip(native.items(),proc.stdout.splitlines(),strict=True):
            assert tuple(map(int,line.split()))==expected,(key,line,expected)
        print(len(native),"unique engine scores")

if __name__=="__main__":
    check()
