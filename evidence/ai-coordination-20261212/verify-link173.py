"""Recompute failed force thresholds and charges from the anonymous projection."""
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("enable checks")
x=json.loads(Path(__file__).with_name("link173.json").read_text())
assert (x["n"],x["measured"],x["screen"])==(448,373,90)
amount=[]
option=[]
seen=set()
old=set()
keys=set()
credit=0
for row in x["gate"]:
    i,first,seq,s,kind,n,own,foe,pool,stored,identified,prior,ok,bound,tree,raw,before,after,won,nodes=row
    assert 0<=i<373 and 0<nodes<=96 and n in (1,2) and (i,seq) not in keys
    keys.add((i,seq))
    assert ok==(own+pool>=foe//2) and 0<=identified<=stored<=pool
    if ok and own<foe//2:
        assert bound and won and 39<=after-before<=61 and stored==identified>0
        credit+=stored==pool
        amount.append(i)
    if not ok and tree and bound:
        assert raw==after and not won
        option.append(i)
    seen.add(i)
    if first:
        old.add(i)
assert (len(keys),len(seen),len(old))==(483,75,74)
assert (len(amount),len(set(amount)),credit)==(27,6,23)
assert (len(option),len(set(option)),len(set(option)-old))==(4,3,1)
index={p["id"]:p for p in x["checks"]}
changed=set(amount+option)
assert len(index)==len(x["checks"])==16 and len(changed)==8
rows=0
for i,p in index.items():
    a,b,c,d=p["panels"]
    assert p["control"]==d["exact"]==(i not in changed)
    assert (b is not None)==(i in amount) and (c is not None)==(i in option)
    assert not p["control"] or a==d
    for arm in [a,b,c,d]:
        if arm is None:
            continue
        cost,screen,deep,final,n,pick=arm["bill"]
        assert cost==screen+deep+final==sum(r[1] for r in arm["rows"])
        assert cost<=96 and pick==a["bill"][-1]
        if n:
            cursor=screen+deep
            for _,draw,start,end,_,complete in arm["trials"]:
                assert start==cursor<=end<=cost and (draw>=n or complete)
                cursor=end
            assert cursor==cost
    rows+=sum(u[4]!=v[4] for u,v in zip(a["rows"],d["rows"],strict=True))
    if p["country"]=="gbr" and p["turn"]==15:
        assert a["bill"]==[96,13,43,40,1,7] and d["bill"]==[96,13,43,40,2,7]
        assert not a["trials"][-1][-1] and all(r[-1] for r in d["trials"])
assert rows==17
assert sum(index[i]["actions"] for i in changed)==154
print("483 checks, 27 duplicate strength passes, 4 unchanged tree offers, 8 affected decisions, 17 scores")
