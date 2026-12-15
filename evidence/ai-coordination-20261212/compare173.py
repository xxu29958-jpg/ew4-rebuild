"""Single-factor arms only where the original trace hit that factor."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run173 import (active, index, keys, live, rows, observed, out, check_arm, run, load, sha, gates, seen)
from collections import Counter
import json

def arm(mode,items):
    location=out/mode
    trial=location/'build/probe.exe'
    order=[k for k in active if k in items]
    baseline={k:active[k].brief for k in order}
    if len(sys.argv)>12 and not (location/"96").exists():
        run(location,Path(sys.argv[12]),"96",trial,96,0,[[h,baseline[h][1],index[h]] for h in order])
    z=load(location,"96",order,baseline,96,0)
    assert json.loads((location/'96/identity.json').read_text())['binary']==sha(trial)
    from run173 import plans
    from projection167 import projections
    for h,v in z.items():
        v.projections=projections(v,plans[h])
    check_arm(z)
    for h,v in z.items():
        a=active[h]
        assert a.brief[:14]==v.brief[:14] and a.brief[23]==v.brief[23] and a.summary[1]==v.summary[1]
        assert a.pool==v.pool and a.route==v.route and a.directives==v.directives
        assert a.meta[:11]+a.meta[15:]==v.meta[:11]+v.meta[15:]
        assert [(r[3],r[10],r[13],r[18]) for r in v.candidates]==[(r[3],r[10],r[13],r[18]) for r in a.candidates]
    return z


def same(x,y):
    return x.brief[:-2]==y.brief[:-2] and x.candidates==y.candidates and x.events==y.events

amount_keys={r[0] for r in rows if r[11] and r[5]<r[6]//2}
option_keys={r[0] for r in rows if not r[11] and r[12] and r[13]}
focus=amount_keys|option_keys
controls={next(r[0] for r in rows if r[0] not in focus and (r[7]>0,r[11],r[13])==bits)
          for bits in [(True,1,0),(False,1,1),(True,1,1),(True,0,0),(False,0,0)]}
controls.add(next(h for h in keys if not any(r[0]==h for r in rows)))
# Include both known constant-draw controls used to detect stale objects in preliminary work.
controls.update({"r86_1","r116_1"})
both=arm('both',focus|controls)
for h in controls:
    assert same(active[h],both[h])
impacts={h for h,z in both.items() if not same(active[h],z)}
assert impacts<=focus
missing={k for k in impacts if k not in seen}
print("paired, affected, outside changes",len(both),len(impacts),len(missing),flush=True)
for h in sorted(impacts):
    z=active[h]
    v=both[h]
    print(h,z.meta[10],z.brief[14:20],v.brief[14:20],z.brief[21:28]==v.brief[21:28])
only_amount=arm('amount',amount_keys)
only_option=arm('option',option_keys)
print("A O AO changes",*[sum(not same(active[h],v) for h,v in arm0.items()) for arm0 in [only_amount,only_option,both]])
