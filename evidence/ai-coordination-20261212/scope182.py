"""Use previous records to isolate only decisions with a zero-strength boundary."""
from pathlib import Path
from collections import Counter
import sys
here,origin,prior,root=map(Path,sys.argv[1:5])
assets=Path(sys.argv[5]) if len(sys.argv)>5 else None
sys.path.insert(0,str(here))
from start145 import table,sha,run
from run145 import load
def read(folder):
    base=folder/'96'
    refs={r[0]:r for r in table(base/'trace.tsv')[1:]}
    assert sha(base/'detail.tsv.actors')==(base/'actor-digest').read_text()
    return load(folder,'96',list(refs),refs,96,0),table(base/'detail.tsv.actors')
a,first=read(prior/'rebound')
touch={k for k,_,t,*info in first if t=='Y' and (not int(info[2])or not int(info[3]))}
controls=set(sorted(a.keys()-touch)[:8])
selected=touch|controls
if assets and not (root/'96').exists():
    data=[r for r in table(origin/'inputs.txt')if r[0]in selected]
    assert len(data)==len(selected)
    run(root,assets,"96",root/"build/probe.exe",96,0,data)
    with (root/'96/actor-digest').open('x')as f:f.write(sha(root/'96/detail.tsv.actors'))
b,second=read(root)
assert b.keys()==selected
diff={k for k in b if b[k].events!=a[k].events}
changed={k for k in b if b[k].chosen!=a[k].chosen}
assert all(a[k].pool==v.pool and a[k].directives==v.directives and
           a[k].brief[:14]==v.brief[:14] for k,v in b.items())
if __name__=='__main__':
    print('target, control, event or choice changes',len(touch),len(controls),len(diff),len(changed))
    print('changed',sorted(changed)[:6],sorted(diff)[:4])
    print(Counter(j for k,v in b.items()for j in range(28)if v.brief[j]!=a[k].brief[j]))
    print(Counter(j for k,v in b.items()for left,right in zip(v.candidates,a[k].candidates,strict=True)
                  for j in range(len(left))if left[j]!=right[j]))
