"""Observe only supply predicates or uncertain end-of-budget probes, using the current roster."""
from pathlib import Path
from collections import Counter
import sys
import io
import contextlib

repo,loc=map(Path,(sys.argv[1],sys.argv[12]))
assets=Path(sys.argv[13]) if len(sys.argv)>13 else None
sys.path.insert(0,str(repo))
# Do not let a new observation folder be parsed as assets by the old collector.
with contextlib.redirect_stdout(io.StringIO()), contextlib.ExitStack() as restore:
    argv=sys.argv
    restore.callback(setattr,sys,"argv",argv)
    sys.argv=argv[:12]
    from compare173 import (active,both,rows,live,same,check_arm,load,sha,run,index)
    from run173 import plans
    from projection167 import projections


def trial(mode,items):
    root=loc/mode
    order=[k for k in starts if k in items]
    refs={k:starts[k].brief for k in order}
    target=root/"96"
    if assets and not target.exists():
        run(root,assets,"96",root/"build/probe.exe",96,0,[[h,refs[h][1],index[h]] for h in order])
        if mode=="look":
            with (target/"proof").open("x") as f:
                f.write(sha(target/"detail.tsv.cuts"))
    z=load(root,"96",order,refs,96,0)
    for h,v in z.items():
        v.projections=projections(v,plans[h])
    check_arm(z)
    for h,v in z.items():
        a=starts[h]
        assert a.brief[:14]==v.brief[:14] and a.brief[23]==v.brief[23] and a.summary[1]==v.summary[1]
        assert a.pool==v.pool and a.route==v.route and a.directives==v.directives
        assert [(r[3],r[10],r[13],r[18]) for r in v.candidates]==[(r[3],r[10],r[13],r[18]) for r in a.candidates]
    return z

starts=active|both
touch={r[0] for r in rows}|{h for h,z in starts.items() if z.stats["incomplete"]}
look=trial("look",touch)
for h,v in look.items():
    assert same(v,starts[h]),h
source=loc/"look/96"
events=source/"detail.tsv.cuts"
assert sha(events)==(source/"proof").read_text()
logged=[]
for l in events.read_text().splitlines():
    key,*d=l.split()
    seq,sector,enabled,own,foe,ok,r1,r2,used,cap,tree=map(int,d)
    assert key in touch and enabled and ok==(own>=foe//2)
    assert r1 in range(3) and r2 in range(3) and 0<=used<=cap<=96
    logged.append((key,seq,sector,own,foe,ok,r1,r2,used,cap,tree))
stock={r[0] for r in logged if not r[5]}
distance={r[0] for r in logged if r[6] and r[7]}
scope=stock|distance
control=set(h for h in sorted(touch-scope)[:5])
control.update(["r86_1","r116_1","gbr-4225648176-01_r12_s10251","r31_4"])
combo=trial("joint",scope|control)
for h in control:
    assert same(combo[h],starts[h])
money=trial("stock",stock)
travel=trial("range",distance)
if __name__=="__main__":
    print(len(touch),len(logged),len(stock),len(distance),len(scope),len(control))
    print(Counter((r[5],bool(r[6] and r[7]),r[8]==r[9])for r in logged))
    for arm in [money,travel,combo]:
        print(len(arm),sum(not same(starts[h],y)for h,y in arm.items()))
        print([(h,y.brief[19],y.brief[21]!=starts[h].brief[21]) for h,y in arm.items() if y.chosen!=starts[h].chosen][:10])
