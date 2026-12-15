"""Trace only the observed incidental winners and the three horizon drops. No forced choices."""
from collections import defaultdict,Counter
from pathlib import Path
import sys,subprocess,json
if not __debug__:
    raise RuntimeError("assertions required")
here,base,prior,old,released,area=map(Path,sys.argv[1:7])
assets=Path(sys.argv[7])if len(sys.argv)>7 else None
sys.path.insert(0,str(here))
from state147 import table,sha,types,text,layout,read
from window164 import play
from results152 import responses
uk="gbr-4225648176-01_r16_s16036"
def get(name):
    return json.loads((here/name).read_bytes())
wide=get("wide185.json")
tree=get("tree185.json")
update=get("release186.json")
names=wide["inputs"]
assert names[7]==uk
arms={(names[i],m,t):a for i,m,t,last,a in wide['rows'] if m}
change={k for k,a in arms.items() if k[2]==11 and a[5]not in(8,arms[k[0],k[1],10][5])}
flips={m for k,m,t in change}
assert {k for k,m,t in change}=={uk} and len(flips)==18
rev={(names[i],m,t):a for i,m,t,flag,digest,a,*etc in update['panels']if flag}
def best(slots):
    w,=[o[0] for o in slots if o[-1]]
    return w
def convert(z):
    return (z[1],int(z[4]),int(z[5])),(int(z[2]),int(z[7]),[list(map(int,(k,c,v,d,x,w)))
        for k,tag,c,v,s,d,x,w in (a.split(",")for a in z[13:])])
views={}
staged={}
for tag,file in [('before',old/'newwide.tsv'),('after',released/'plain/panel.tsv')]:
    for r in table(file):
        if r[:2]!=['T',uk]:continue
        k,v=convert(r)
        name,m,t=k
        if m==0:
            assert v==views.setdefault(name,v)
            continue
        if m not in flips or (tag=='after'and t==10):continue
        q=arms[k]if tag=='before'else rev[k]
        assert (v[1],best(v[2]))==(q[0],q[-1])
        assert t!=10 or q[4]==0
        staged[tag,name,m,t]=v
assert len(staged)==54
narrow={(k,m,t):(info,paid,slots)for k,info,worlds,m,t,paid,h,f,n,slots,*other in tree}
switch={(k,m)for (k,m,t),v in narrow.items()if t==11 and best(v[2])not in(8,best(narrow[k,m,10][2]))}
drop=set()
for k,m,t in narrow:
    if t!=10:continue
    a,b=({x[0]:x[3]for x in narrow[k,m,arm][2]}for arm in(10,11))
    if any(d==4 and b[i]<4 for i,d in a.items()):drop.add((k,m))
assert drop=={(uk,m)for m in (127,254,508)}and len(switch)==15 and not drop&switch
spec=staged|{("after",k,m,t):v for (k,m,t),v in narrow.items()if (k,m)in drop|switch}
wanted={k for tag,k,m,t in spec}
orig={k:(h,src)for k,h,src in table(base/"inputs.txt") if k in wanted}
gates={v[0]:v[4]for v in table(base/'96/trace.tsv') if v[0]in wanted}
assert len(orig)==len(gates)==len(wanted)==7
def review():
    assert all(sha(Path(src))==h for h,src in orig.values())
review()
ref=read(prior,base)[0][uk]
plain,=[r for r in table(old/'direct/96/trace.tsv')if r[0]==uk]
assert ref["J"][0].digest==plain[27] and ref['H'][0].digest==plain[26]
assert ref['N'][0].choice==best(views[uk][2])==int(plain[19])==7 and int(plain[14])==views[uk][1]==94
assert sha(prior/'states'/(ref['F'][0].digest+'.ew4save'))==ref['F'][0].digest
def run(tag):
    file=area/(tag+".exe")
    out=area/tag
    logs,err,states=out/"events.tsv",out/"choices",out/"states"
    rows=sorted((z for z in spec if z[0]==tag))
    label={z:"trial"+str(i) for i,z in enumerate(rows)}
    proof=out/"proof"
    if assets and not out.exists():
        states.mkdir(parents=True)
        job="".join("\t".join(map(str,(label[z],orig[k][0],gates[k],m,t,orig[k][1])))+"\n"
                    for z in rows for tag,k,m,t in [z])
        with logs.open("xb")as f,err.open("xb")as e:
            subprocess.run([file,assets,states],input=job.encode(),stdout=f,stderr=e,timeout=240,check=True)
        with proof.open("x")as f: print(sha(file),sha(logs),sha(err),file=f)
    assert proof.read_text().split()==[sha(file),sha(logs),sha(err)]
    assert [list(map(int,line.split()))for line in err.read_text().splitlines()]==[o for z in rows for o in spec[z][2]]
    groups={label[z]:defaultdict(list) for z in rows}
    for t,k,i,*values in table(logs):
        groups[k][t].append(types[t](k,int(i),*(v if h in text else int(v)
                     for v,h in zip(values,layout[t].split(),strict=True))))
    for z in rows:
        _,k,m,t=z
        g=groups[label[z]]
        (a,),(n,),(e,)=(g[s]for s in "INF")
        info,cost,slots=spec[z]
        assert a.source==orig[k][0]and a.seat==n.seat and n.info==info and n.nodes==cost<=96
        assert slots[n.choice][0]==best(slots)
        assert not e.rejected and e.applied==len(g["A"])and e.first==g["J"][0].digest
        sent=[q for q in g["P"]if q.command>=0]
        for p,r in zip(sent,g["A"],strict=True):
            assert r.ok and p.tick<r.tick and (p.command,p.src,p.dst,p.card,p.sourceuid)==(r.command,r.src,r.dst,r.card,r.uid)
        assert len({x.uid for x in g["R"]})==len(g["R"])==sum(x.count for x in g["D"])
        path=states/(e.digest+".ew4save")
        assert sha(path)==e.digest
        yield z,g,path
data={}
files=defaultdict(dict)
for tag in ("before","after"):
    for z,g,file in run(tag):
        data[z]=g
        files[z[1]].setdefault(g["F"][0].digest,file)
review()
assert len(data)==90
files[uk].setdefault(ref["F"][0].digest,prior/"states"/(ref["F"][0].digest+".ew4save"))
if __name__=="__main__": print("bound",len(data),len(wanted),sum(map(len,files.values())),flush=True)
window={}
for j,k in enumerate(sorted(wanted)):
    home=[g for z,g in data.items()if z[1]==k]
    a=home[0]['I'][0]
    site=5057 if k==uk else next(h["N"][0].target for h in home if h["N"][0].target>=0)
    assert len({g['I'][0][1:]for g in home})==1
    batch=[(k,i,a.seat,a.round,0,site,code,path)for i,(code,path)in enumerate(files[k].items())]
    post=play(area,assets,j,batch)if assets else responses(area,j,batch)
    for code,p in zip(files[k],post,strict=True):
        assert code not in window
        window[code]=p
    if __name__=="__main__":print(k,len(post),[(p["F"][0].why,len(p["N"]),len(p["A"]))for p in post],flush=True)
for g in [*data.values(),ref]:
    p=window[g["F"][0].digest]
    assert p["I"][0].rng==g["F"][0].rng
    assert p["F"][0].why in ("player","returned","terminal")
review()
