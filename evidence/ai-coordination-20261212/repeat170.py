"""Check fixed inputs separately from coincidental ties. Keep original search receipts."""
from collections import Counter
from pathlib import Path
import json
import subprocess
import sys

if not __debug__:
    raise RuntimeError("keep assertions on")
if __name__ == "__main__":
    root=Path(sys.argv.pop(1)).resolve()
    sys.path[:0]=[str(root),str(root.parents[1]/"tools")]

from exposure166 import cohort
from projection167 import projections, test
from against153 import setup, load, check_arm, table
from start145 import run


def known(b,o,r,q,pre,folder,prior,named,assets=None):
    active,plans,index=cohort(b,o,r,q)
    k0,_,_,after=test(b,o,r,q,pre,folder,None)
    active[k0]=after
    fixed=json.loads((prior/'facts.json').read_bytes())
    def same(z,items):
        shared,_,pool,_=setup(z,items)
        if not shared or int(z.summary[4])<2:
            return False
        n=int(z.summary[4])
        series=[[int(e[8]) for e in z.events if e[0]=="E" and int(e[1])==4 and int(e[2])==i
                 and e[9]=="1"][:n] for i in pool]
        assert all(len(values)==n for values in series)
        return all(len(set(t))==1 for t in series)

    # Necessary for skipping a draw, never sufficient.
    current={k for k,z in active.items() if same(z,plans[k])}
    missing=sorted(current-set(fixed))
    target=named/"facts.tsv"
    if not target.exists() and assets:
        rows=[[k,active[k].brief[1],active[k].brief[4],index[k]] for k in missing]
        with target.open("xb") as out:
            subprocess.run([named/"facts.exe",assets],input="".join("\t".join(r)+"\n" for r in rows).encode(),
                           check=True,stdout=out,timeout=120)
    for tag,k,*d in table(target):
        assert k in missing
        if tag=="T":
            z=active[k]
            assert k not in fixed and d[:5]==[z.brief[6],z.brief[5],z.summary[1],z.brief[13],str(z.prefix)]
            fixed[k]=list(map(int,z.summary[4:6]+d[5:]))
        else:
            assert tag=="F" and k in fixed and d==["1"]
    assert current<=fixed.keys()
    proved=sorted(k for k in current if not any(fixed[k][2:6]))
    controls=sorted((current-set(proved))-set(missing))[:4]
    keys=sorted(set(proved+controls+missing+[k0,"r31_0","cycle2step219"]))
    return active,plans,index,current,proved,keys,k0


def check(b,o,r,q,pre,folder,prior,named,assets=None):
    active,plans,index,current,proved,keys,k0=known(b,o,r,q,pre,folder,prior,named,assets)
    two=named/"two"
    ref={k:active[k].brief for k in keys}
    if not (two/"96").exists() and assets:
        run(two,assets,"96",two/"build/probe.exe",96,0,[[k,ref[k][1],index[k]] for k in keys])
    changed=load(two,"96",keys,ref,96,0)
    changed[k0].projections=projections(changed[k0],plans[k0])
    check_arm(changed)
    result=Counter(checked=len(keys),identical=len(current),proven=len(proved))
    rows=[]
    for k,z in changed.items():
        x=active[k]
        # Include all source IDs, seeded posterior projections, proposed and
        # settled game commands, and random stream digests. Column 20 hashes
        # paid work too, so it must change for a genuine saving.
        assert z.meta==x.meta and z.pool==x.pool and z.directives==x.directives
        assert z.chosen==x.chosen and z.eligible==x.eligible
        assert z.brief[:14]==x.brief[:14] and z.brief[15:17]==x.brief[15:17]
        assert z.brief[19]==x.brief[19] and z.brief[21:28]==x.brief[21:28]
        if k not in proved or len(z.events)==len(x.events):
            assert x.events==z.events and x.candidates==z.candidates
            assert z.summary==x.summary and z.brief[:-2]==x.brief[:-2]
            result["control"]+=1
            continue
        assert z.brief[20]!=x.brief[20] and z.events==x.events[:len(z.events)]
        assert z.summary[4]=="2" and z.summary[3]=="staged_shared_panel_ply4"
        remainder=x.events[len(z.events):]
        assert all(t[1]=="4" and int(t[3] if t[0]=="E" else t[2])>=2 for t in remainder)
        saved=sum(int(t[5])-int(t[4]) for t in remainder if t[0]=="E")
        assert 0<saved==int(x.summary[2])-int(z.summary[2])
        for a,c in zip(x.candidates,z.candidates,strict=True):
            assert a[:5]+a[7:9]+a[10:21]==c[:5]+c[7:9]+c[10:21]
        assert z.summary[:2]+z.summary[3:4]+z.summary[5:11]+z.summary[14:]==(
            x.summary[:2]+x.summary[3:4]+x.summary[5:11]+x.summary[14:])
        result["shorter"]+=1
        result["old"]+=int(x.summary[2])
        result["new"]+=int(z.summary[2])
        result["saving"]+=saved
        result["omitted_complete"]+=int(x.summary[4])-2
        rows.append(list(map(int,[x.summary[5],x.summary[4],x.summary[9],x.summary[10],
                                   x.summary[11],z.summary[11],x.summary[2],z.summary[2]])))
    assert result["shorter"] and len(proved)<len(current)
    return active,changed,dict(counts=dict(result),bills=sorted(rows))


if __name__=="__main__":
    *params,assets,path=map(Path,sys.argv[1:])
    _,_,record=check(*params,assets)
    print(record["counts"])
    with path.open("x",encoding="utf8",newline="\n") as f:
        json.dump(record,f,separators=(",",":"))
        f.write("\n")
