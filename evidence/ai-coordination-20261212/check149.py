"""Check initial-state identity, predictions, choices and first settlements, original vs corrected."""
import sys
from pathlib import Path
from collections import Counter
import json
import hashlib

if not __debug__:
    raise RuntimeError("keep assertions enabled")
here=Path(__file__).resolve().parent
if __name__=="__main__":
    sys.path[:0]=[str(here),str(Path(sys.argv[3])/"tools")]
from read149 import read, rows, fields
from runfix149 import targets
from run145 import load, check_control
from audit145 import check_arm


def report(b,q):
    dest=q/"corrected"
    _,ref=check_control(b)
    baseline=load(b,"96",list(ref),ref,96,0)
    keys=[r[0] for r in rows(dest/"96/trace.tsv") if r[0]!="key"]
    new=load(dest,"96",keys,ref,96,0)
    old={k:baseline[k] for k in keys}
    assert list(new)==list(old)
    s0=check_arm(old)
    s1=check_arm(new)
    original=read(q/"draw",b)
    assert targets(original)<=set(keys)
    corrected=read(dest,dest)
    def key(d):
        return d.key,d.id,d.sector
    left={key(d):d for d in original if d.key in new}
    right={key(d):d for d in corrected}
    assert left.keys()==right.keys() and len(right)==len(corrected)
    effects=Counter()
    changes=[]
    first=set()
    for k,a in left.items():
        z=right[k]
        if a.score!=z.score:
            first.add(k[:2])
        if z.mission==0 and z.seen:
            assert z.fog==0
        if a.fog!=z.fog:
            assert a.mission==0 and z.target==z.dest and z.target!=a.prior_target
            if a.seen:
                effects["visible"]+=1
            else:
                assert not z.ordinary and z.fog>0
                effects["unseen"]+=1
            changes.append([a.round,a.country,a.id,a.sector,a.prior_target,z.target,z.seen,
                            a.fog,z.fog,a.score,z.score,a.capture,z.capture])
        assert all(getattr(a,f)==getattr(z,f) for f in fields if f not in
                   ("fog","score","capture","keep","momentum","limited","clipped"))
    changed=[]
    for k,v in new.items():
        a=old[k]
        assert a.pool==v.pool and a.route==v.route and a.directives==v.directives
        assert a.meta==v.meta and a.chosen==v.chosen
        x,y=a.brief,v.brief
        assert x[:16]==y[:16] and x[19]==y[19] and x[21:28]==y[21:28]
        if x[20]!=y[20]:
            def detail(r):
                return [int(r[i]) for i in (1,5,6,7,8,10,11,12,14,21)]
            changed.append(dict(nation=a.meta[10],round=int(x[5]),before=x[14:20],after=y[14:20],
                                roots=[[detail(u),detail(w)]for u,w in zip(a.candidates,v.candidates,strict=True)
                                       if u!=w]))
        else:
            assert a.candidates==v.candidates and a.events==v.events
    return dict(original=dict(legal=len({(v.key,v.id) for v in original}),orders=len(original),
                              advance=sum(v.mission==0 for v in original)),
                subset=dict(n=len(keys),changes=len(targets(original)),orders=len(left),before=s0,after=s1),
                prior=effects,projections=changes,base_changed=len(first),candidates=changed)


if __name__=="__main__":
    payload=report(*map(Path,sys.argv[1:3]))
    with Path(sys.argv[4]).open("x",encoding="utf-8",newline="\n") as f:
        json.dump(payload,f,indent=2)
        f.write("\n")
    print(payload["prior"],payload["base_changed"])
