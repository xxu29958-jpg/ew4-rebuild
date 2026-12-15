"""Direct observations at the original cap. Root byte identities are checked by start145."""
import sys
from pathlib import Path
if __name__=='__main__':
    here=Path(sys.argv.pop(1))
    sys.path[:0]=[str(here),str(here.parents[1]/"tools")]
from exposure166 import cohort, run, load, check_arm
from against153 import classify, setup
from strategy_lab.competition import Decision, Entry
from strategy_lab.batches import ledger, Charge, Batch, integer_risk

if not __debug__:
    raise RuntimeError("keep assertions enabled")


def all_final(z):
    assert z.route == (1,1,-1) and len(z.candidates) == 7
    assert z.summary[3]=="staged_shared_panel_ply4"
    d=Decision(z.brief[1],96,tuple(map(int,z.brief[15:18])),int(z.summary[5]),int(z.brief[18]),
               tuple(Entry(i,int(r[8]),int(r[6]),int(r[5]),i==int(z.summary[6]))
                     for i,r in enumerate(z.candidates)))
    bills=[Charge(*map(int,e[1:9]),bool(int(e[9]))) for e in z.events if e[0]=="E"]
    marks=[Batch(*map(int,e[1:4]),bool(int(e[4]))) for e in z.events if e[0]=="P"]
    assert len(bills)+len(marks)==len(z.events)
    support=ledger(d,bills,marks)
    assert support.depth==4 and len(support.eligible)==7
    for i,c in enumerate(z.candidates):
        assert integer_risk(support.values[i])==tuple(map(int,c[11:13]))
    z.eligible={c[18] for c in z.candidates}
    return support


def read(b,o,r,q,folder,assets=None):
    base,plans,index=cohort(b,o,r,q)
    # The same-projection fix has no applicable pair in these selected decisions.
    cuts=classify(base,plans)["cut"]
    trees=[k for k,x in base.items() if not x.route[0] and
           sum(i>=x.prefix for i in plans[k])==2]

    def get(keys,place):
        ref={k:base[k].brief for k in keys}
        if assets and not (place/"96").exists():
            run(place,assets,"96",place/"build/probe.exe",96,0,[[k,ref[k][1],index[k]] for k in keys])
        out=load(place,"96",keys,ref,96,0)
        for k,z in out.items():
            a=base[k]
            assert z.pool==a.pool and z.directives==a.directives and z.summary[1]==a.summary[1]
            assert a.route[2]<0 and len(set(p[:2] for _,p in plans[k].values()))==len(plans[k])
        return out

    shadow=get(cuts+trees,folder)
    check_arm(shadow)
    panel=get(trees,folder/"all")
    for z in panel.values():
        all_final(z)
    return cuts,trees,base,plans,shadow,panel


if __name__=="__main__":
    cuts,trees,base,plans,shadow,panel=read(*map(Path,sys.argv[1:]))
    for k in cuts:
        a,z=base[k],shadow[k]
        _,i,p,_=setup(a,plans[k])
        _,j,w,_=setup(z,plans[k])
        assert i==j
        print(k,a.brief[14:20],z.brief[14:20],i,w.get(i),max(w.values()), z.chosen==a.chosen, z.brief[21:28]==a.brief[21:28])
    for k in trees:
        for z in (base[k],shadow[k],panel[k]):
            print(k,z.brief[14:20],[(r[6],r[14]) for r in z.candidates],z.chosen==base[k].chosen)
