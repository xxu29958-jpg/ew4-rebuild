"""Compare a single isolated final tree return with its charged, archived value."""
from pathlib import Path
from collections import Counter, defaultdict
import json
import math

if not __debug__:
    raise RuntimeError("enable assertions")


def read(path, name):
    return json.loads((path/(name+".json")).read_bytes())


def status(t):
    if t[3] < t[4]:
        return "open"
    if not t[6]:
        return "rollback"
    if t[8]:
        return "cut"
    if t[11]:
        return "follow"
    if t[12]:
        return "counter"
    return "empty"


def score(values, weight, fee, credit):
    n = len(values)
    mean = math.trunc(sum(values)/n)
    tail = math.trunc(sum(sorted(values*4)[:n])/n)
    blend = mean+(tail-mean)*weight if mean*tail>0 else weight*tail+(1-weight)*mean
    integral = math.floor(blend+.5) if blend>=0 else math.ceil(blend-.5)
    return min(2**31-1,max(-(2**31),integral - fee + credit))


class Case:
    def __init__(self, rec, idx, offers, visits):
        self.idx = idx
        self.table = rec
        self.rows = defaultdict(list)
        self.market = {}
        self.winner = None
        for i,p,v,h,x,w in offers:
            assert i not in self.market
            self.market[i]=(p,v,h,x)
            if w:
                assert self.winner is None
                self.winner=i
        self.path=[]
        paid=Counter({i:1 for i in self.market})
        depth=Counter({i:1 for i in self.market})
        cursor=len(offers)
        for entry,row in visits:
            i,t,b,a,c,value,valid=entry
            assert [i,t]==row[:2] and b==cursor and b<a<=c<=96
            assert 1+sum(row[4:7])==a-b and valid and (idx[2]==11 or (t==len(self.path) and c==96))
            k=offers[i][0] if idx[1] else i
            paid[k]+=a-b
            cursor=a
            self.path.append((k,t,b,a,c,value,valid,*row[2:]))
            depth[k]=max(depth[k],row[2])
            self.rows[k].append(value)
        self.paid=cursor
        self.weights={int(i):q for i,q in rec["params"].items()}
        assert len(self.market)==len(offers) and self.market.keys()<=self.weights.keys()
        assert sorted(z[0]for z in self.weights.values())==list(range(len(self.weights)))
        assert sum(p[0]for p in self.market.values())==self.paid
        assert len({(t[0],t[1])for t in self.path})==len(self.path)
        for k in self.market:
            draws=[r[1]for r in self.path if r[0]==k]
            assert draws==sorted(draws)
        for i,r in self.market.items():
            assert r[:3]==(paid[i],len(self.rows[i]),depth[i])
            if self.rows[i]:
                assert self.value(i,self.rows[i])==r[3]
        self.scores={i:r[3]for i,r in self.market.items()if self.rows[i]}
        assert self.select(self.scores)==self.winner

    def value(self,i,values):
        _,w,c,h,_=self.weights[i]
        return score(values,w,c,h)

    def select(self,scores):
        return max(scores,key=lambda i:(scores[i],self.weights[i][4],-self.weights[i][0]))

    def substitute(self,last):
        i=self.path[-1][0]
        prefix=self.rows[i][:-1]
        if last is not None:
            prefix=prefix+[last]
        if not prefix:
            return self.winner,self.scores[i]
        changed=self.value(i,prefix)
        return self.select(self.scores|{i:changed}),changed


def question(x,last):
    k,mask,t=x.idx
    return (mask>0,k,last[0],tuple(r[1]for r in x.path if r[0]==last[0]and r[1]<=last[1]))


def answer(t):
    return t[5:9]+t[12:]


class Archive:
    def __init__(self,here,where):
        records=read(where,"paths189")
        tree=read(here,"tree185")
        pools={r["group"]:r for r in records if r["group"]>=0}
        self.base=[Case(v,(v["id"],0,0),[[*e,e[0]==v["winner"]]for e in v["offers"]],
                        zip(v["entries"],v["paths"],strict=True))for v in records if v["group"]<0]
        self.names=read(here,"wide185")["inputs"]
        self.both=[]
        for r in tree:
            i=self.names.index(r[0])
            self.both.append(Case(pools[i],(i,r[3],r[4]),r[9],zip(r[10],r[11],strict=True)))
        assert (len(self.base),len(self.both))==(155,264)
        self.db={}
        self.capped=defaultdict(list)
        for x in self.base+self.both:
            for j,r in enumerate(x.path):
                q=question(x,r)
                if status(r)=="open":
                    assert self.db.setdefault(q,answer(r))==answer(r)
                else:
                    assert j==len(x.path)-1
                    self.capped[q].append(x)
        self.pending=sorted(self.capped.keys()-self.db.keys())
        assert len(self.pending)==246 and sum(map(len,self.capped.values()))==337
        assert sum(len(xs)for q,xs in self.capped.items()if q in self.db)==61
