"""Independent rebuild of a finite dispatch and delivery ledger. Input identifiers come from a local split."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import json
import random
import sys

if not __debug__:raise RuntimeError("assertions required")


def cases(split):
    tags={"general":4096,"conditional":1024,"delivery":512}
    seeds=set()
    groups={k:[] for k in tags}
    for line in split.read_text("utf8").splitlines():
        parts=line.split()
        if not parts or parts[0] not in groups:continue
        assert len(parts)==2 and len(parts[1])==32 and parts[1] not in seeds
        seeds.add(parts[1])
        groups[parts[0]].append(int(parts[1],16))
    assert {k:len(v)for k,v in groups.items()}==tags
    return groups


def location_sums(units,g):
    values=[]
    for group in range(g):
        members=[row for row in units if row[0]==group]
        count=len(members)
        quantity=sum(a[1]for a in members)
        limit=sum(a[2]for a in members)
        flagged=sum(a[3]for a in members)
        by_kind=[sum(a[6]for a in members if a[5]==cat)for cat in range(4)]
        volume=sum(by_kind)
        ok=sum(a[6]for a in members if a[4])
        loss=volume//3
        # Place all losses on one class first, then on the other class.
        extremes=[]
        for priority in [0,1]:
            rest=loss
            remain=0
            for group_ok in (priority,1-priority):
                for a in members:
                    if a[4]!=group_ok:continue
                    take=min(rest,a[6])
                    remain+=(a[6]-take)*group_ok
                    rest-=take
            assert not rest
            extremes.append(remain)
        values.extend([count,quantity,limit,flagged,1000*quantity//limit if limit else -1,
                       1000*flagged//count if count else -1,volume,ok,*by_kind,*sorted(extremes)])
    return values


def settle(units,transfers,g):
    if len(set(t[0]for t in transfers))!=len(transfers):return False,units
    for i,src,dst,credit in transfers:
        if i>=len(units)or src!=units[i][0]or dst>=g or not 0<=credit<=units[i][1]:return False,units
    out=[row.copy()for row in units]
    for i,src,dst,credit in transfers:
        out[i][0]=dst
        out[i][-1]=credit
    return True,out


def graph(gen,delivery=False):
    n=gen.randint(1,32 if delivery else 96)
    g=gen.randint(1,8 if delivery else 12)
    periods=gen.randint(2,6)if delivery else 1
    units=[]
    for _ in range(n):
        h=gen.choice([1,gen.randint(1,200),gen.randint(500,10**6),2**31-1])
        units.append([gen.randrange(g),h,min(2**31-1,h+gen.randrange(0,h+1)),
                      gen.randrange(2),gen.randrange(2),gen.randrange(4),gen.randint(0,h)])
    yield ("start",n,g,periods,units)
    spent=0
    for period in range(periods):
        # An adapter reassigns drivers. Quantities are certified service
        # credits, independent of a person's health and authorization.
        take=gen.randint(1,min(n,(96-spent)//(periods-period)))
        req=[]
        for i in gen.sample(range(n),take):
            group,h=units[i][:2]
            d=gen.choice([0,h,gen.randrange(h+1)])if delivery else gen.randint(0,h)
            req.append([i,group,gen.randrange(g),d])
        attack=gen.randrange(10)
        if attack==0 and take>1:req[1]=req[0].copy()
        if attack==1:req[0][2]=g
        if attack==2:req[0][-1]=units[req[0][0]][1]+1 if units[req[0][0]][1]<2**31-1 else -1
        if attack==3:req[0][1]=g
        if attack==4:req[0][0]=n
        ok,after=settle(units,req,g)
        spent+=len(req)
        yield ("batch",req,ok,units,after)
        units=after
    assert spent<=96


def generate(split,src,answer):
    groups=cases(split)
    result={}
    def emit(f,v):print(*v,file=f)
    with src.open("x",encoding="ascii",newline="\n") as f,answer.open("x",encoding="ascii",newline="\n") as out:
        print(len(groups["general"])+len(groups["delivery"]),file=f)
        for kind in ("general","delivery"):
            total=Counter()
            for seed in groups[kind]:
                it=graph(random.Random(seed),kind=="delivery")
                _,n,g,periods,initial=next(it)
                total.update(cases=1,objects=n,periods=periods)
                emit(f,[n,g,periods])
                for a in initial:emit(f,a)
                for _,req,ok,before,after in it:
                    total['attempted']+=len(req)
                    total['valid_batches']+=int(ok)
                    total['invalid_batches']+=int(not ok)
                    print(len(req),file=f)
                    for t in req:emit(f,t)
                    counts=location_sums(after,g)
                    assert sum(counts[1::14])==sum(a[1]for a in initial)
                    assert sum(counts[2::14])==sum(a[2]for a in initial)
                    total['columns']+=len(counts)
                    total['empty']+=counts[::14].count(0)
                    emit(out,[int(ok),*counts])
                    if not ok:continue
                    total['moved']+=sum(t[1]!=t[2]for t in req)
                    total['reprice']+=sum(src==dst and before[i][-1]!=d for i,src,dst,d in req)
                    total['eligible_change']+=sum(i==7 and v!=w for i,v,w in zip(
                        [j%14 for j in range(len(counts))],location_sums(before,g),counts))
                    total['updates']+=len(req)
            result[kind]=dict(total)
    result['sha']=[sha256(p.read_bytes()).hexdigest()for p in (src,answer)]
    return result


if __name__=="__main__":
    print(json.dumps(generate(*map(Path,sys.argv[1:])),sort_keys=True))
