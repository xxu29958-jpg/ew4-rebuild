"""Read comparable cold input snapshots, time only the decision itself."""
from pathlib import Path
import json,sys,csv,subprocess,statistics
from collections import defaultdict,Counter
if not __debug__:
    raise RuntimeError('assertions required')
if __name__=="__main__":
    report=Path(sys.argv.pop(1)).resolve()
    sys.path[:0] = [str(Path(__file__).resolve().parent),str(report),str(report.parents[1]/"tools")]
from repeat170 import check,table
from start145 import sha


def measure(b,o,r,q,pre,folder,prior,named,assets):
    old, fresh, rec=check(b,o,r,q,pre,folder,prior,named)
    inputs={k:(h,path) for k,h,path in table(b/"inputs.txt")}
    lines=[]
    for k,z in fresh.items():
        h,source=inputs[k]
        assert z.brief[1]==h
        lines.append("\t".join([k,h,z.brief[4],source]))
    path=named/"bench.tsv"
    if not path.exists():
        with path.open("xb") as f:
            subprocess.run([named/"bench.exe",assets],input=("\n".join(lines)+"\n").encode(),
                           check=True,timeout=180,stdout=f)
    data=defaultdict(dict)
    closed=set()
    for t,k,*row in table(path):
        assert k in fresh and k not in closed
        if t=="F":
            assert row==['1'] and len(data[k])==16
            closed.add(k)
            continue
        assert t=='N'
        a,i,view,cost,draw,chosen,ns=map(int,row)
        z=(old,fresh)[i][k]
        assert (view,cost,draw,chosen)==tuple(map(int,[z.summary[j] for j in [1,2,4,6]]))
        assert 0<=a<8 and (a,i) not in data[k] and ns>=0
        data[k][a,i]=ns
    assert closed==set(fresh)
    time={}
    for tag,short in (("saved",True),("control",False)):
        keys=[k for k in fresh if (old[k].brief[14]!=fresh[k].brief[14])==short]
        group={}
        medians=[]
        for i,s in enumerate([old,fresh]):
            group["tick"+str(i)]=statistics.median(int(s[k].brief[28]) for k in keys)
            medians.append([statistics.median(data[k][a,i] for a in range(8)) for k in keys])
            group["search"+str(i)]=statistics.median(medians[i])
            group["sum"+str(i)]=sum(medians[i])
        pairs=list(zip(*medians,strict=True))
        group["quicker"]=sum(y<x for x,y in pairs)
        group["median_ratio"]=statistics.median(y/x for x,y in pairs)
        group["n"]=len(keys)
        time[tag]=group
    print(time)
    print('full',sum(int(old[k].summary[2]) for k in old if old[k].route[0]))
    print('columns',sum((n-2)*m for m,n,*_ in rec['bills']))
    print('eligible',sorted({int(z.summary[5]) for k,z in fresh.items()if old[k].brief[14]!=z.brief[14]}))
    return dict(timings_ns=time, pairs=8, input_records=len(fresh), binary=sha(named/"bench.exe"))


if __name__=="__main__":
    dest=Path(sys.argv.pop())
    time=measure(*map(Path,sys.argv[1:]))
    with dest.open("x",encoding="utf8",newline="\n") as f:
        json.dump(time,f,indent=2)
        f.write("\n")
