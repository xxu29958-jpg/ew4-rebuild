from against153 import reference,setup,table
from pathlib import Path
from collections import Counter
import json,sys,subprocess
if not __debug__:
    raise RuntimeError("assertions required")
b,fixed,p,q,assets=map(Path,sys.argv[1:])
active,roots,index=reference(b,fixed,p)
chosen={}
for k,x in active.items():
    shared,_,pool,_=setup(x,roots[k])
    if not shared:
        continue
    m=int(x.summary[4])
    outcomes={i:[int(t[8]) for t in x.events if t[0]=="E" and t[1]=="4"
                 and int(t[2])==i and t[9]=="1"][:m] for i in pool}
    assert all(len(v)==m for v in outcomes.values())
    if m>1 and len(set(zip(*outcomes.values())))==1:
        chosen[k]=(m,len(pool))
print(len(chosen))
if not (q/"facts.tsv").exists():
    lines=[]
    for k in chosen:
        x=active[k]
        lines.append("\t".join([k,x.brief[1],x.brief[4],index[k]]))
    with (q/"facts.tsv").open("xb") as stream:
        subprocess.run([q/"facts158.exe",assets],input=("\n".join(lines)+"\n").encode(),
                       stdout=stream,timeout=240,check=True)
paid={}
for t,k,*d in table(q/"facts.tsv"):
    if t=="T":
        x=active[k]
        assert k not in paid and d[:5]==[x.brief[6],x.brief[5],x.summary[1],x.brief[13],str(x.prefix)]
        paid[k]=chosen[k]+tuple(map(int,d[5:]))
    else:
        assert t=="F" and k in paid and d==["1"]
assert chosen.keys()==paid.keys()
ok={k:v for k,v in paid.items()if not any(v[2:6])}
print(Counter((v[0],not any(v[2:6])) for v in paid.values()))
print(Counter(paid.values()).most_common(10))
print(len(ok),sum((m-1)*width for m,width,*_ in ok.values()))
with (q/"facts.json").open("x",encoding="utf8",newline="\n")as f:
    json.dump(paid,f,sort_keys=True)
