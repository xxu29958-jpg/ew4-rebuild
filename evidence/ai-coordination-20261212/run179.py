"""New conditional evidence only. Replay each distinct end-of-country state once."""
from pathlib import Path
from collections import defaultdict
import csv
import subprocess
import sys

here,b,old,new,out=map(Path,sys.argv[1:6])
assets=Path(sys.argv[6]) if len(sys.argv)>6 else None
sys.path.insert(0,str(here))
from state147 import types, text, layout, table, sha
from window164 import play
from results152 import responses
if not __debug__:
    raise RuntimeError("run with assertions")

key="gbr-1135410633-01_r15_s14957"
row,=[r for r in table(b/'96/trace.tsv') if r[0]==key]
input_key,digest,src=next(r for r in table(b/"inputs.txt") if r[0]==key)
assert row[1]==sha(Path(src))==digest=="c18ac784fe35f7a1986d321e5c8e672ca3105069901065f34f286ea51073c298"
heads={}
for folder,name in ((old,"active"),(new,"path")):
    for a in table(folder/(name+".tsv")):
        if a[:2]==["T",key] and a[4]!="0":
            heads[name,int(a[4]),int(a[5])]=a
def offer(r):
    for item in r[13:]:
        k,kind,paid,v,s,d,x,w= item.split(",")
        yield tuple(map(int,(k,paid,v,d,x,w)))
def picked(r):
    w,=[j[0]for j in offer(r)if j[-1]]
    return w
selected=sorted({m for ver,m,s in heads
    if s==11 and picked(heads[ver,m,11]) not in (8,picked(heads[ver,m,10]))})

def verify(paths,proof):
    if assets and not proof.exists():
        with proof.open('x')as f:
            print(*(sha(p)for p in paths),file=f)
    assert proof.read_text().split()==[sha(p)for p in paths]

def first(version):
    exe=out/(version+".exe")
    folder=out/version
    events,checks,saves=folder/"events.tsv",folder/"checks",folder/"states"
    cases=[(version,m,s) for m in selected for s in (10,11)]
    ids={a:version+str(a[1])+"_"+str(a[2])for a in cases}
    if assets and not folder.exists():
        saves.mkdir(parents=True)
        job="".join(f"{ids[i]}\t{digest}\t{row[4]}\t{i[1]}\t{i[2]}\t{src}\n" for i in cases)
        with events.open("xb")as f,checks.open("xb")as err:
            subprocess.run([exe,assets,saves],input=job.encode(),stdout=f,stderr=err,timeout=180,check=True)
    verify([events,checks,exe],folder/"proof")
    assert [tuple(map(int,t.split())) for t in checks.read_text().splitlines()]==[
        raw for k in cases for raw in offer(heads[k])]
    groups={ids[k]:defaultdict(list)for k in cases}
    for t,k,tick,*xs in table(events):
        groups[k][t].append(types[t](k,int(tick),*(v if field in text else int(v)
                      for v,field in zip(xs,layout[t].split(),strict=True))))
    for k in cases:
        g=groups[ids[k]]
        (start,), (n,), (end,)=(g[t] for t in "INF")
        h=heads[k]
        assert start.source==digest and n.nodes==int(h[7]) and n.info==int(h[2])
        assert list(offer(h))[n.choice][0]==picked(h)
        assert end.rejected==0 and end.first==g["J"][0].digest and end.applied==len(g["A"])
        assert len([z for z in g["P"] if z.command>=0])==end.applied and all(z.ok for z in g["A"])
        file=saves/(end.digest+".ew4save")
        assert sha(file)==end.digest
        yield k,g,file

data={}
nexts={}
for version in ("active","path"):
    for k,g,file in first(version):
        data[k]=g
        nexts.setdefault(g["F"][0].digest,file)
assert sha(Path(src))==digest
bundles=[(key,i,1,15,0,5057,x,path)for i,(x,path) in enumerate(nexts.items())]
if __name__=='__main__':
    print(selected,len(data),len(bundles),flush=True)
post=play(out,assets,0,bundles) if assets else responses(out,0,bundles)
window=dict(zip(nexts,post,strict=True))
for k,g in data.items():
    a=window[g["F"][0].digest]
    assert g["F"][0].rng==a["I"][0].rng and a["F"][0].why=='player'
    if __name__=='__main__':
        print(*k,picked(heads[k]),g["N"][0].target,
              list(nexts).index(g["F"][0].digest),len(g["A"]),len(a["A"]))
