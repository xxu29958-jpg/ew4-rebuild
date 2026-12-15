"""Inspect only the signed before/after pairs. No restart and no player action."""
from pathlib import Path
from collections import defaultdict
import sys,subprocess,json
if not __debug__:
    raise RuntimeError("assertions required")
args=sys.argv
here=Path(args[1])
sys.path[:0]=[str(here),str(Path(args[17])/"public"),str(Path(args[19])/"public")]
sys.argv=args[:18]
import home185 as earlier
sys.argv=[args[0],args[1],args[2],args[10],args[17],args[18],args[19]]
import run187 as recent
sys.argv=args
from state147 import sha,table
root=Path(args[20])
assets=Path(args[21])if len(args)>21 else None
items=[]
def add(source,index,g,original,save):
    a=g["I"][0]
    assert sha(Path(original))==a.source and sha(save)==g["F"][0].digest
    charges=[(j,r) for j,r in enumerate(g["A"])if any((r.gold,r.ind,r.food))]
    job=[(len(items),a.seat,len(charges)),(a.source,original),(g["F"][0].digest,save)]
    job.extend((j,r.command,r.dst,r.card,r.uid)for j,r in charges)
    items.append((source,index,g,job))
for i,k in enumerate(earlier.order):
    for side,g in enumerate(earlier.pairs[k]):
        if side and k in earlier.wanted:
            where=earlier.follow
        else:
            a,where=earlier.identify(k,(earlier.after if side else earlier.updated)[k])
            assert a==g
        add(185,i,g,earlier.index[k],where/"states"/(g["F"][0].digest+".ew4save"))
observed=set()
for z,g in recent.data.items():
    digest=g["F"][0].digest
    if digest in observed:continue
    add(187,len(observed),g,recent.orig[z[1]][1],recent.files[z[1]][digest])
    observed.add(digest)
assert len(items)==37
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
if __name__=="__main__":
    for j,(s,i,g,batch)in enumerate(items):
        z=raw[j]
        c=g['B'][0]
        a=g['A']
        print(j,'W',sum((u[2]+2)//3 for u in z['W']),'G',z['G'],
            'gap', [c[t]-sum(row[17+t]for row in a)-z['B'][0][t-2]for t in range(2,5)])
