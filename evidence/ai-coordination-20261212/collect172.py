"""Reuse matched starts, reconciled decisions, and successor receipts. No policy injection."""
from pathlib import Path
from collections import Counter
from contextlib import redirect_stdout
from fractions import Fraction
import io
import json
import sys

if not __debug__:
    raise RuntimeError("enable checks")
here=Path(sys.argv[1])
sys.path[:0]=[str(here),str(here.parents[1]/"tools")]
from run171 import reference, ts, cut
from exposure166 import paired
from start145 import run
from run145 import load
from audit145 import check_arm
from state147 import read, sha
from window164 import play
from results152 import responses
from strategy_lab.continuation import Objective, Estimate, WorldSet


b,o,r,q,pre,folder,prior,named=map(Path,sys.argv[2:10])
with redirect_stdout(io.StringIO()):
    active,plans,index=reference(b,o,r,q,pre,folder,prior,named)

out=Path(sys.argv[10])
k='r31_4'
mixed=active[k]
off=paired(active,index,pre)[k]
assert cut(mixed,plans[k])[1][:3]==[5,8,4] and mixed.route[2]==8
if len(sys.argv)>13 and not (out/"96").exists():
    run(out,Path(sys.argv[13]),"96",out/"build/probe.exe",96,0,[[k,mixed.brief[1],index[k]]])
tops=load(out,"96",[k],{k:mixed.brief},96,0)
check_arm(tops)
dual=tops[k]

old,gates=read(Path(sys.argv[11]),b)
recent,_=read(q/'follow',q/'follow')
live=old|recent

g=live[k]
orig=Path(sys.argv[11])/"states"/(g["F"][0].digest+".ew4save")
assert k not in recent and sha(orig)==g["F"][0].digest
batch=[(k,5,4,31,782,5295,sha(orig),orig)]
post,=play(out,Path(sys.argv[13]),0,batch) if len(sys.argv)>13 else responses(out,0,batch)
assert post["I"][0].rng==g["F"][0].rng

def arm(z):
    assert z.chosen==mixed.chosen and z.brief[:13]==mixed.brief[:13]
    assert z.brief[21:28]==mixed.brief[21:28] and z.brief[22]=="1"
    assert z.brief[19]=="5" and z.summary[1]==mixed.summary[1]
    keep=sorted([int(c[1]) for c in z.candidates if c[18] in z.eligible])
    trials=[]
    for e in ts(z,4):
        slot,d,a,b,l,reused,v,ok=map(int,e[2:10])
        assert ok and b<=l<=96 and slot in keep
        assert z.candidates[slot][18]==mixed.candidates[slot][18]
        trials.append([d,slot,b-a,v])
    n=int(z.brief[18])
    assert len(trials)==n*len(keep)
    return dict(costs=list(map(int,z.brief[15:18])),draws=n,trials=trials,
                scores={str(i):int(z.candidates[i][14]) for i in keep})


assert dual.pool==mixed.pool and dual.directives==mixed.directives
assert [e for e in dual.events if e[1]!='4']==[e for e in mixed.events if e[1]!='4']
arms=[arm(z) for z in (off,mixed,dual)]
scores={}
for i in (4,5,8):
    obj,_=plans[k][i]
    assert obj==Objective(Fraction(73,400),{4:-13,5:10,8:-14}[i])
    series={}
    for a in arms:
        for d,j,n,v in a["trials"]:
            if j==i:
                assert series.setdefault(d,(n,v))==(n,v)
    panel=WorldSet(mixed.brief[1],mixed.summary[1],("ply4",96,mixed.brief[12]),(0,1,2))
    scores[str(i)]=Estimate.evaluate(panel,obj,[(d,v) for d,(_,v) in series.items()]).score


def assignment(g):
    for a,y in zip(g['R'],g['Y'],strict=True):
        assert a.authority and a.eligible and a.sector==a.received
        assert a.uid==y.uid and a.sector==y.sector
        if y.progress=="unavailable":
            assert y.tile<0
            motion="unknown"
        else:
            assert (a.sector,a.mission,a.target)==(y.received,y.mission,y.target)
            assert y.progress==("arrived" if y.tile==a.target else "in_transit"
                                if y.departure>=0 and y.departure!=y.tile else "committed")
            motion=("closer" if a.distance>y.distance else "farther" if a.distance<y.distance
                    else "same_tile" if a.tile==y.tile else "same_range")
        yield a,y,motion


def aggregate(only):
    tally=Counter()
    bins=Counter()
    for h,y in live.items():
        reference=active[h]
        if only and gates[h][2]:
            continue
        begin=y["I"][0]
        assert [begin.source,y["H"][0].digest,y["J"][0].digest]==[reference.brief[j] for j in [1,26,27]]
        assert [begin.rng,y["H"][0].rng,y["J"][0].rng]==reference.brief[23:26]
        assert y["N"][0].choice==int(reference.brief[19])
        end=y["F"][0]
        assert not end.rejected and len(y["A"])==end.applied and all(a.ok for a in y["A"])
        ds=y["D"]
        tally.update(dict(saves=1,orders=len(ds),moves=len(y["A"]),assignments=len(y["R"]),
                          defense=int(any(d.mission==1 for d in ds)),many=int(len(ds)>1),
                          retained=int(any(d.committed<d.reviewed for d in ds))))
        for a,fin,motion in assignment(y):
            bins[a.progress,fin.progress,motion]+=1
    return dict(counts=tally,rows=[[*keys,v] for keys,v in sorted(bins.items())])


assert g["N"][0].target==5295 and g["N"][0].mission==0 and post["F"][0].why=="player"
e=post["F"][0]
assert int(mixed.candidates[8][10])>int(mixed.candidates[5][10])
payload=dict(arms=arms,aligned=scores,all=aggregate(False),without=aggregate(True),
             rus=dict(end=[e.turn,e.seat,e.episodes,e.count,e.paid,e.where,e.owner],
                      direct=sum(a.command in (3,10) and a.other==4 for a in post["A"]),
                      applied=len(g["A"]),command=list(map(int,dual.brief[21].split(","))),
                      reserves=[[a.uid,a.tile,a.departure,a.distance,a.progress,y.tile,y.departure,
                                 y.distance,y.progress,m] for a,y,m in assignment(g)],
                      fights=[[a.uid,a.src,a.dst,a.opponent,a.other,a.own_loss,a.other_loss]
                              for a in g["A"] if a.command in (3,10)]))
with Path(sys.argv[12]).open("x",encoding="utf8",newline="\n") as f:
    json.dump(payload,f,sort_keys=True,indent=2)
    f.write("\n")
