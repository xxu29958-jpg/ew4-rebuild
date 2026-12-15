"""Exercise decisions where a fourth-step batch exhausted the screen limit, plus controls."""
from pathlib import Path
import sys,subprocess
from collections import Counter
args=sys.argv
sys.argv=args[:18]
area=Path(args[18])
target=area/"app"
sys.path[:0]=[str(Path(__file__).resolve().parent),str(Path(args[17])/'public')]
from exact185 import after as baseline,index,collect,sha,table,validate,seats,same
sys.argv=args
assets=Path(args[19])if len(args)>19 else None
def interrupted(v):
    return any(e[:2]==['P','4']and e[4]=='0'for e in v.events)
failures={k for k,v in baseline.items()if interrupted(v)}
relevant={k for k in failures if baseline[k].stats['reserved']}
no_slots=failures-relevant
other=set(sorted(k for k,v in baseline.items()if v.meta[7]=='1' and not interrupted(v) and v.stats['reserved'])[:3])
trees=set(sorted(k for k,v in baseline.items()if v.meta[7]=='0')[:3])
controls=no_slots|other|trees
keys=[k for k in baseline if k in relevant|controls]
obtained=collect(target,keys,assets)
for v in obtained.values():
    v.finish_started=True
validate(obtained)
current=baseline|obtained
def comparable(v):
    return [e[:6]+["96"]+e[7:]if e[:2]==['E','4']else e for e in v.events]
for k,u in obtained.items():
    a=baseline[k]
    assert a.pool==u.pool and a.directives==u.directives and a.route==u.route
    assert a.brief[:14]==u.brief[:14] and a.brief[15:17]==u.brief[15:17]
    assert int(u.brief[14])<=96
    if u.meta[7]=='1':assert u.stats["ply4"]>=a.stats["ply4"]
    if k in controls:
        assert comparable(a)==u.events and a.candidates==u.candidates and a.brief[:28]==u.brief[:28]
        assert a.summary==u.summary
    else:
        assert len(a.events)==len(u.events)and comparable(a)[:-2]==u.events[:-2]
        assert a.events[-1][:4]==u.events[-1][:4]
        assert a.events[-2][:5]==u.events[-2][:5]
        assert a.events[-2][9]=="0" and a.events[-2][5]==a.events[-2][6]
changed={k for k in relevant if baseline[k].chosen!=obtained[k].chosen}

def measure(label,refs,target=target,assets=assets):
    rows=[[k,r[1],index[k]]for k,r in refs.items()]
    src=target/(label+".exe")
    log,output,receipt=[target/(label+"."+p)for p in ("log","tsv","ok")]
    if assets and not output.exists():
        data="".join("\t".join(r)+"\n"for r in rows).encode()
        with output.open("xb")as dst,log.open("xb")as err:
            subprocess.run([src,assets],input=data,stdout=dst,stderr=err,timeout=180,check=True)
        with receipt.open("x")as f:print(sha(src),sha(output),sha(log),file=f)
    assert receipt.read_text().split()==[sha(src),sha(output),sha(log)]
    assert all(sha(Path(path))==digest for k,digest,path in rows)
    proof=table(output)[1:]
    assert [v[:28]for v in proof]==[v[:28]for v in refs.values()]
    return proof
direct=measure("direct",{k:v.brief for k,v in obtained.items()})
old=Path(args[17])/'time/off.tsv'
closed=measure("off",{v[0]:v for v in table(old)[1:]})
if __name__=="__main__":
    print(len(relevant),len(controls),len(direct),len(closed))
    for k in sorted(relevant):
        a,b=baseline[k],current[k]
        print(k,[(t.brief[14],t.brief[18],t.brief[19],t.stats["excluded"])for t in(a,b)])
    print("changed",changed,Counter(i for k in obtained for i in range(28)if obtained[k].brief[i]!=baseline[k].brief[i]))
