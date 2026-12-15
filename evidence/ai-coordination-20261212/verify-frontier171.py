"""No source games needed. Recompute the terminal comparisons from disclosed observations."""
from collections import Counter,defaultdict
from fractions import Fraction
from pathlib import Path
import json,sys

if not __debug__:
    raise RuntimeError("checks required")
here=Path(__file__).resolve().parent
source=json.loads((here/"frontier171.json").read_bytes())
reply=json.loads((here/"turns171.json").read_bytes())


def value(row,values):
    n=len(values)
    a=int(Fraction(sum(values),n))
    b=int(Fraction(sum(sorted(values*4)[:n]),n))
    mixed=a+(b-a)*Fraction(row["w"])
    signed=(1 if mixed>=0 else -1)*int(abs(mixed)+Fraction(1,2))
    return signed+row["adjustment"]


def inspect(x):
    rows={r["slot"]:r for r in x["rows"]}
    a,b,c=rows
    def rank(i,vals):
        r=rows[i]
        return -value(r,vals),-r["base"],r["order"]
    def pick(group,d):
        return min(group,key=lambda i:rank(i,rows[i]["y"][:d]))
    assert list(rows)==[i for i,_ in x["tier2"]]
    top=[-v for i,v in x["tier2"]]
    assert top==sorted(top) and 0<=top[2]-top[1]<=20
    prefix=sum(x["paid"][:2])
    assert all(f[:2]==x["paid"][:2] and sum(f)<=x["cap"]<=96 for f in [x["paid"],x["prior"],x["two"]])
    assert 27<=x["cap"]-prefix<54
    p={i:[] for i in rows}
    first=sorted(rows,key=lambda i:rows[i]["order"])
    upper={}
    cursor=prefix
    d=0
    stopped=False
    seq=x["attempts"].copy()
    while seq:
        assert not stopped
        if d>0:
            assert x["cap"]-cursor>=27
        order=sorted(first,key=lambda i:rank(i,p[i])) if d==1 else first
        for i in order:
            j,k,old,mid,end,stage,p1,p3,p4=seq.pop(0)
            assert j==d and k==i and old==cursor<=mid<=end<=x["cap"]
            assert stage in (0,1,3) and (p1 is not None)==(stage>=1) and (p3 is not None)==(stage==3)
            cursor=end
            if stage==3:
                assert p3<=p1
            if d==0:
                assert mid==old and stage==3 and p1==rows[i]["base"]
                assert value(rows[i],[p3])==dict(x["tier2"])[i]
            if p4 is None:
                assert end==x["cap"] and not seq
                if stage:
                    upper[i]=p[i]+[p3 if stage==3 else p1]
                stopped=True
                break
            assert stage==3 and p4<=p3 and rows[i]["y"][d]==p4
            p[i].append(p4)
        d+=not stopped
    assert d==x["draws"] and sum(x["paid"])==x["actual"]==cursor
    assert all(r["upper"]==(value(r,upper[i]) if i in upper else None) for i,r in rows.items())
    n=x["original"]
    assert n>=d and x["known"]==n and x["short"]==n-d
    assert pick([a,b],n)==x["old"] and pick(rows,n)==x["common"]==x["matched"]
    assert pick([a,b],d)==x["short_control"] and pick(rows,d)==x["price"]

    # Only completed rows may supply a candidate. No other-arm values enter
    # the branch-and-bound calculation. Bound the remaining row, even when
    # it turns out later that its true value could not win.
    complete=[i for i in rows if len(p[i])>d]
    best=min(complete,key=lambda i:rank(i,p[i]),default=None)
    certificate=None
    if best is not None and all(i in complete or (i in upper and
                rank(i,upper[i])>rank(best,p[best])) for i in rows):
        certificate=best
    assert x["cert"]==certificate and x["window"]==d+int(certificate is not None)
    if not stopped:
        return
    assert d<n
    if certificate is not None:
        assert x["window"]==n and certificate==x["common"]
    for i,vals in upper.items():
        assert rows[i]["y"][d]<=vals[d]
    if best is not None:
        labels=sorted(rows,key=lambda i:(-rows[i]["base"],rows[i]["order"]))
        jobs,boxes=[],[]
        for j,i in enumerate(labels):
            w=Fraction(rows[i]["w"])
            jobs.append((j,w.numerator,w.denominator,rows[i]["adjustment"],-(2**31),2**31-1))
            box=[(v,v) for v in p[i]]
            if len(box)==d:
                box.append((-(2**31),upper[i][-1] if i in upper else 2**31-1))
            boxes.append(box)
        parcel=(boxes,jobs,[([i],[labels.index(best)]) for i in range(3)],128)
        trials.append((parcel,labels.index(best),certificate is not None))


trials=[]
data=source["inputs"]
assert len({v["key"] for v in data})==len(data)==79
for x in data:
    inspect(x)
stats=Counter()
for x in data:
    third=x["rows"][2]["slot"]
    stats.update(dict(roots=1,optional_present=int(x["opt"]>=0),optional_final=int(x["optional"]),
        third_short=x["price"]==third,ordered_draws_lost=x["short"],fewer_draws=x["short"]>0,
        short_changed=x["short_control"]!=x["old"],direct_changed=x["price"]!=x["old"],
        direct_command=x["command"],direct_state=x["reply_changed"],same_depth_surplus=x["common"]==third,
        matched_full=1,matched=x["matched"]==third,incomplete=x["attempts"][-1][-1] is None,
        proof=x["cert"] is not None,proof_by_depth=x["cert"] is not None and x["window"]==x["original"],
        certificate_change=x["cert"] is not None and x["cert"]!=x["price"],proof_third=x["cert"]==third,
        less_than_original=x["window"]<x["original"],larger_than_original=x["window"]>x["original"],
        prior_cost=sum(x["prior"]),triple_cost=x["actual"]))
assert dict(stats)==source["counts"]
assert len(reply["plans"])==3 and len(reply["actions"])==20
u,v=reply["slots"]
assert u["lead"]==v["lead"]==[0,1,5300] and u["slot"]==7 and v["slot"]==4
assert all(x["end"][:3]==["player",9,2] for x in (u,v))
assert not reply["at_handoff"] and not reply["at_player"]
if len(sys.argv)==2:
    sys.path.insert(0,str(here))
    from verify168 import run
    bounds=run(Path(sys.argv[1]),[e[0] for e in trials])
    for (task,k,ok),results in zip(trials,bounds,strict=True):
        assert all(d==u for d,u in results)
        assert ok==all(u<=-int(i<k) for i,(d,u) in enumerate(results))
    print("C++ ordered proofs",len(trials),sum(t[-1] for t in trials))
print("OK",len(data),stats["proof"],stats["less_than_original"])
