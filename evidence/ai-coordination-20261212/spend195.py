"""Extract new handoff accounts once per distinct after-state."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run195 import *
root=dest
items=[]
def add(source,index,g,original,save):
    a=g["I"][0]
    assert sha(Path(original))==a.source and sha(save)==g["F"][0].digest
    charges=[(j,r) for j,r in enumerate(g["A"])if any((r.gold,r.ind,r.food))]
    job=[(len(items),a.seat,len(charges)),(a.source,original),(g["F"][0].digest,save)]
    job.extend((j,r.command,r.dst,r.card,r.uid)for j,r in charges)
    items.append((source,index,g,job))
seen=set()
for (j,i),(g,saves) in sorted(records.items()):
    end=g["F"][0].digest
    if end in seen:continue
    add(j,i,g,index[sequence[j]],path(saves,g))
    seen.add(end)
assert len(items)==55
dest=root/"debits.tsv"
exe=root/"cash.exe"
proof=root/"debits.ok"
job=''.join('\t'.join(map(str,row))+"\n"for s,i,g,rows in items for row in rows).encode()
if assets and not dest.exists():
    with dest.open("xb")as f:
        subprocess.run([exe,assets],input=job,stdout=f,check=True,timeout=90)
    with proof.open("x")as f:print(sha(exe),sha(dest),file=f)
assert proof.read_text().split()==[sha(exe),sha(dest)]
raw=defaultdict(lambda:defaultdict(list))
for t,i,*values in table(dest):
    raw[int(i)][t].append(list(map(int,values)))
assert len(raw)==len(items)

def facts(j):
    s,i,g,job=items[j]
    before=g["I"][0]
    u=raw[j]
    (receipt,)=u["B"]
    pays=g["B"]
    assert len(pays)==2
    assert list(pays[1][2:5])==receipt[:3]
    assert u["L"]==[list(x[2:])for x in g["L"]if x.tick==pays[1].tick]
    assert u["D"]==[[x.sector,x.priority,x.gold,x.ind,x.food]for x in g["D"]]
    assert [x[0]for x in u["C"]]==[r[0]for r in job[3:]]
    assert before.player==receipt[4]
    return dict(group=s,index=i,source=before.source[:16],end=g["F"][0].digest,
                balances=[x[2:]for x in g['L']if x.tick==pays[0].tick],
                ledger={k:u[k]for k in "CWGBLD"})
if __name__=="__main__":
    data=[facts(j)for j in range(len(items))]
    print([(r["group"],r["index"],r["ledger"]["W"],r["ledger"]["G"])for r in data if r["ledger"]["G"]or r["ledger"]["W"]])
    with (root/'public'/'spending195.json').open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(data,separators=(',',':')),file=f)
