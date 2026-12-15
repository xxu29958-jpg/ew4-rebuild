"""Use each authorized, paid finalist of the three new windows; read back the fourth."""
from pathlib import Path
import json,sys,subprocess
from collections import defaultdict,Counter
if not __debug__:raise RuntimeError("checks required")
args=sys.argv
base,b,earlier=map(Path,(args[1],args[2],args[10]))
p164=Path(args[5])
source,p152,dest=map(Path,args[19:22])
sys.path.insert(0,str(base))
sys.argv=args[:19]
from scope186 import current,index,sha,table
from home185 import identify
from paths178 import plans
from state147 import types,text,layout,read
from window164 import play
from results152 import responses,command,affected
sys.argv=args
assets=Path(args[22])if len(args)>22 else None
inputs=(18,54,157,305)
panels={j:(amount,first,rows)for j,amount,first,rows in
        json.loads((source/"paid190.json").read_bytes())["original"] if j in inputs}
names={j:list(current)[j]for j in inputs}
def path(dir_,g):return dir_/(g["F"][0].digest+".ew4save")
def extract(file,selected):
    groups=defaultdict(lambda:defaultdict(list))
    for t,k,i,*vals in table(file):
        if k not in selected:continue
        groups[k][t].append(types[t](k,int(i),*(v if f in text else int(v)
                              for v,f in zip(vals,layout[t].split(),strict=True))))
    assert set(groups)==set(selected)
    return groups
key=names[54]
normal=read(earlier,b)[0][key]
prior=extract(p152/'variants/events.tsv',{key+'@9'})[key+'@9']
records={(54,9):(prior,p152/'variants/saves'),(54,10):(normal,earlier/'states')}
jobs={}
for j in inputs:
    k=names[j]
    v=current[k]
    paid,first,rows=panels[j]
    g,where=identify(k,v)
    assert int(v.brief[19])==g['N'][0].choice==first
    assert g['J'][0].digest==v.brief[27]and g['H'][0].digest==v.brief[26]
    assert v.meta[7]=="1" and int(v.brief[14])==paid<=96
    assert {c[18]for c in v.candidates if c[18]in v.eligible}=={v.candidates[r[0]][18]for r in rows}
    records[j,first]=g,where/'states'
    for i,group,w,c,s,y in rows:
        z=v.candidates[i]
        assert z[1]==str(i)and z[3:5]==["1","0"] and z[18]in v.eligible
        assert int(z[14])==s
        if (j,i) in records:continue
        assert j!=54
        jobs[j,i]=[k+"@"+str(i),v.brief[1],v.brief[4],v.summary[1],i,z[18],index[k]]
def review():
    for k in names.values():
        assert sha(Path(index[k]))==current[k].brief[1]
review()
assert len(jobs)==5
events=dest/'events.tsv'
receipt=dest/'verified'
states=dest/'states'
program=dest/'witness.exe'
if assets and not events.exists():
    data="".join("\t".join(map(str,r))+"\n"for r in jobs.values())
    states.mkdir()
    with events.open("xb")as f:
        subprocess.run([program,assets,states],input=data.encode(),stdout=f,check=True,timeout=180)
    with receipt.open("x")as f:print(sha(events),sha(program),file=f)
assert receipt.read_text().split()==[sha(events),sha(program)]
new=extract(events,{a[0]for a in jobs.values()})
for key_,v in jobs.items():
    y=new[v[0]]
    assert y["N"][0].nodes==0
    records[key_]=y,states
refs={}
for (j,i),(y,dir_)in records.items():
    k=names[j];a=y['I'][0];n=y['N'][0]
    v=current[k]
    leader,orders,_=plans[k][i][1]
    assert a.source==v.brief[1]and n.info==int(v.summary[1])and n.choice==i
    assert a[1:]==records[j,panels[j][1]][0]['I'][0][1:]
    assert leader==n.front and n.seat==a.seat
    by_sector={z.sector:z for z in y['D']}
    assert len(by_sector)==len(orders)==len(y['D'])
    for x,units,departure in orders:
        d=by_sector[x[0]]
        assert tuple(d[2:12])==(*x[:3],*x[7:9],*x[3:7],x[9]),(j,i,d[2:12],x)
        assert sorted(units)==sorted(t.uid for t in y["R"]if t.sector==x[0])
    assert sum(r.count for r in y["D"])==len(y['R'])==len({r.uid for r in y['R']})
    assert all(r.sector==r.received and r.eligible and r.authority for r in y['R'])
    f,=y["F"]
    assert f.first==y["J"][0].digest and len(y["A"])==f.applied and not f.rejected
    for p,r in zip((t for t in y["P"]if t.command>=0),y["A"],strict=True):
        assert r.ok and p.tick<r.tick and (p.command,p.src,p.dst,p.card,p.sourceuid)==(r.command,r.src,r.dst,r.card,r.uid)
    save=path(dir_,y)
    assert sha(save)==f.digest
    refs[j,i]=(k,i,a.seat,a.round,0,records[j,panels[j][1]][0]["N"][0].target,f.digest,save)

def get(root,seq,j,slots,add=False):
    rows=[refs[j,i]for i in slots]
    groups=play(root,assets,seq,rows)if add and assets else responses(root,seq,rows)
    for i,p in zip(slots,groups,strict=True):
        y=records[j,i][0]
        assert p["I"][0].rng==y["F"][0].rng and p["F"][0].why=="player"
        assert all(r.seat!=y['I'][0].seat for r in p["B"])
        if __name__=="__main__":
            print(j,i,len(y['R']),len(y['A']),len(p['N']),len(p['A']),flush=True)
        yield i,p
windows={(54,152):dict(get(p152,5,54,[9,10])),(54,164):dict(get(p164,7,54,[10,1]))}
for j in (18,157,305):
    ids=[t[0]for t in panels[j][2]]
    assert len(set(refs[j,i][-2]for i in ids))==len(ids)
    windows[j,186]=dict(get(dest,j,j,ids,True))
review()
