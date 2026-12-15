"""Pair archived first decisions. Eliminate roots that paid only the single-ply base charge."""
from pathlib import Path
import sys,io
from contextlib import redirect_stdout
from collections import Counter
inputs=sys.argv
sys.argv=inputs[:16]
sys.path.insert(0,str(Path(sys.argv[15])/'public'))
sys.path.insert(0,str(Path(__file__).resolve().parent))
with redirect_stdout(io.StringIO()):
    from wide182 import updated,table,run,sha,origin
    from run145 import load
sys.argv=inputs
here,folder=Path(inputs[1]),Path(inputs[16])
assets=Path(inputs[17])if len(inputs)>17 else None
def checkable(v):
    return any(e[0]=='E' and e[1]in{'2','3','4'} and int(e[5])>int(e[4])+1 for e in v.events)
scope={k for k,v in updated.items()if checkable(v)}
controls=set()
for mode in ('0','1'):
    controls.update(sorted(k for k in updated.keys()-scope if updated[k].meta[7]==mode)[:4])
selected=scope|controls
rec=folder/'96'
cuts=rec/'detail.tsv.cuts'
if assets and not rec.exists():
    data=[r for r in table(origin/'inputs.txt')if r[0] in selected]
    assert len(data)==len(selected)
    run(folder,assets,"96",folder/"build/probe.exe",96,0,data)
    with (rec/'hits-digest').open('x')as f:f.write(sha(cuts))
assert (rec/'hits-digest').read_text()==sha(cuts)
keys=[r[0]for r in table(rec/'trace.tsv')[1:]]
arm=load(folder,'96',keys,{k:v.brief for k,v in updated.items()},96,0)
assert arm.keys()==selected
assert all(updated[k].pool==v.pool and updated[k].directives==v.directives and
           updated[k].brief[:14]==v.brief[:14] and updated[k].route==v.route and int(v.brief[14])<=96
           for k,v in arm.items())
records=[]
for s in cuts.read_text().splitlines():
    k,*info=s.split()
    seq,source,target,need,spent,cap,first,n=map(int,info)
    assert k in scope and seq>0 and source>=0 and 0<=need<=3 and 0<=spent<=cap<=96 and first in(0,1)and n>=0
    records.append((k,seq,source,target,need,spent,cap,first,n))
used={r[0]for r in records}
diff={k for k,v in arm.items()if v.events!=updated[k].events}
changed={k for k,v in arm.items()if v.chosen!=updated[k].chosen}
assert changed<=diff<=used<=scope
after=updated|arm
if __name__=='__main__':
    print('scope, controls, hits, touched, changed, choice',len(scope),len(controls),len(records),len(used),len(diff),len(changed))
    print(Counter((v.meta[7],k in used,k in diff,k in changed)for k,v in arm.items()))
    print('changed',sorted(changed)[:18])
    print(Counter(j for k,v in arm.items()for j in range(28)if v.brief[j]!=updated[k].brief[j]))
