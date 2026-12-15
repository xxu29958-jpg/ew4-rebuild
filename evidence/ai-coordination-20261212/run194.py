"""Check the first affected decision in each saved input. Never advance the live run."""
from pathlib import Path
import sys
from collections import Counter
if not __debug__:raise RuntimeError("enable checks")
raw=sys.argv
sys.argv=raw[:21]
sys.path[:0]=[str(Path(__file__).resolve().parent),str(Path(raw[20])/'public'),raw[1]]
from run193 import (current,latest,diff,shared,sequence,related,arm,collect,seats,
                    validate,numbers,sha,index,same,record,table)
from scope186 import measure
sys.argv=raw
folder=Path(raw[21])
assets194=Path(raw[22])if len(raw)>22 else None
affected=diff|{k for k in related if shared(current[k])}
guard={sequence[i]for i in (257,381,416,54,388,18,305)}
guard.update(k for k in arm if k not in related)
selected=[k for k in sequence if k in affected|guard]
assert affected|guard<=arm.keys()
data=collect(folder,selected,assets194)
original=record.read_text().splitlines()
orders=folder/"96/detail.tsv.orders"
assert orders.read_text().splitlines()==[line for line in original if line.split()[0]in data]
for k,z in data.items():
    z.finish_started=True
    z.projections=arm[k].projections
    assert sha(Path(index[k]))==current[k].brief[1]
    assert k in affected or same(current[k],z)
validate(data)
repaired=current|data
straight=measure("direct",{k:v.brief for k,v in data.items()},folder,assets194)
off_history=Path(raw[17])/"time/off.tsv"
disabled=measure("off",{v[0]:v for v in table(off_history)[1:]},folder,assets194)
def prefix(v):
    return [(e[1],int(e[2]),int(e[3]),int(e[8]))for e in v.events
            if e[0]=="E"and e[1]in("0","3","4") and e[9]=="1"
            and(e[1]=="0" or any(a[:3]==["P",e[1],e[3]]and a[-1]=="1"for a in v.events))]
def tournament(v):
    return tuple((t,d)for t,d,_,_ in prefix(v) if t!="4")
def covered(a,b):
    prior=prefix(a)
    return prior==prefix(b)[:len(prior)] and tournament(a)==tournament(b)
if __name__=="__main__":
    print("eligible,measured,stock,off",len(affected),len(data),len(straight),len(disabled))
    for tag,trial in (("prior",current),("sharing",latest),("guard",repaired)):
        print(tag,numbers(trial,related))
        print("changed",Counter(i for k in data for i in range(28)if current[k].brief[i]!=trial[k].brief[i]))
    for k,z in data.items():
        if k not in related:continue
        v=current[k]
        if not covered(v,z) or seats(v)!=seats(z)or z.brief[19:20]+z.brief[21:28]!=v.brief[19:20]+v.brief[21:28]:
            print("inspect",sequence.index(k),k,v.brief[14:20],z.brief[14:20],seats(v),seats(z))
    print("different from sharing", [sequence.index(k)for k in data if not same(repaired[k],latest[k])])
