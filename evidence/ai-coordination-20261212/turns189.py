"""Continue only the two full-pool reversals, including the opposing responses."""
from pathlib import Path
import sys,subprocess,json
from collections import defaultdict

args=sys.argv
here,out=map(Path,(args[1],args[18]))
sys.path[:0]=[str(Path(__file__).resolve().parent),str(here)]
sys.argv=args[:18]
from exact185 import after,index,sha,table
from home185 import identify
sys.argv=args
assets=Path(args[19]) if len(args)>19 else None
from state147 import types,layout,text
from window164 import play
from results152 import responses,affected,reply,command
from readshadow189 import read_shadow,question
archive,answers,prices,_=read_shadow(here,out/'public')
binding={}
sources={}
references={}
for case in archive.base:
    j=case.idx[0]
    w=case.winner
    other,cost=case.substitute(answers[question(case,case.path[-1])][0])
    if w==other:continue
    name=list(after)[j]
    v=after[name]
    g,d=identify(name,v)
    a,=g["I"]
    n,=g["N"]
    assert v.meta[7]=="0" and w==int(v.brief[19])==n.choice
    assert g["H"][0].digest==v.brief[26]and g["J"][0].digest==v.brief[27]
    assert n.info==int(v.summary[1]) and v.brief[1]==a.source
    assert case.paid==int(v.brief[14])==96
    assert all(case.market[i]==tuple(map(int,(r[5],r[6],r[7],r[14]))) for i,r in enumerate(v.candidates)if r[3]=="1")
    r=v.candidates[other]
    assert r[3:5]==["1","0"] and int(r[1])==other
    binding[j]=[name,a.source,v.brief[4],n.info,other,r[18],index[name]]
    sources[j]=case
    references[j]=(g,d/'states')
assert list(binding)==[260,336]
def intact():
    assert all(sha(Path(t[-1]))==t[1] for t in binding.values())
intact()
file=out/'witness.exe'
events=out/'events.tsv'
proof=out/'events.ok'
states=out/'states'
if assets and not events.exists():
    states.mkdir()
    task=''.join('\t'.join(map(str,v))+'\n'for v in binding.values()).encode()
    with events.open('xb')as f:
        subprocess.run([file,assets,states],input=task,stdout=f,timeout=90,check=True)
    with proof.open('x')as f:print(sha(events),sha(file),file=f)
assert proof.read_text().split()==[sha(events),sha(file)]
groups={v[0]:defaultdict(list)for v in binding.values()}
for t,k,i,*fields in table(events):
    groups[k][t].append(types[t](k,int(i),*(v if h in text else int(v)
                      for h,v in zip(layout[t].split(),fields,strict=True))))
arms={}
for j,(k,h,gate,info,slot,signature,path)in binding.items():
    g,d=references[j]
    x=groups[k]
    assert x["I"]==g["I"] and x['O']==g['O']
    assert (x['N'][0].choice,x['N'][0].nodes,x['N'][0].info)==(slot,0,info)
    a,=g['I']
    requests=[]
    for y,dir_ in ((g,d),(x,states)):
        f,=y["F"]
        assert not f.rejected and f.applied==len(y["A"])and f.first==y["J"][0].digest
        assert len({t.uid for t in y["R"]})==len(y["R"])==sum(t.count for t in y["D"])
        for p,r in zip((t for t in y["P"]if t.command>=0),y["A"],strict=True):
            assert r.ok and p.tick<r.tick and (p.command,p.src,p.dst,p.card,p.sourceuid)==(r.command,r.src,r.dst,r.card,r.uid)
        src=dir_/(f.digest+".ew4save")
        assert sha(src)==f.digest
        requests.append((k,y["N"][0].choice,a.seat,a.round,0,g["N"][0].target,f.digest,src))
    assert len(set(r[-2]for r in requests))==2
    post=play(out,assets,j,requests)if assets else responses(out,j,requests)
    for y,p in zip((g,x),post,strict=True):
        assert p["I"][0].rng==y["F"][0].rng
        assert p["F"][0].why=="player"and all(t.seat!=a.seat for t in p["B"])
    arms[j]=((g,post[0]),(x,post[1]))
    if __name__=="__main__":
        print(j,k,[(y["N"][0].choice,len(y["A"]),len(p["N"]),len(p["A"])) for y,p in arms[j]],flush=True)
intact()
