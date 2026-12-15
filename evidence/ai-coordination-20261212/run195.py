"""Continue only the two different ordinary commitments in each shared final comparison."""
from pathlib import Path
from collections import Counter,defaultdict
import sys,subprocess,json
if not __debug__:raise RuntimeError("enable checks")
argv=sys.argv
sys.path[:0]=[str(Path(__file__).resolve().parent),str(Path(argv[21])/"public"),argv[1]]
sys.argv=argv[:22]
from run194 import repaired as current,index,sha,table,seats,sequence
from run193 import pairs,plans
from home185 import identify
from state147 import types,text,layout
from window164 import play
from results152 import responses
sys.argv=argv
dest,p152=map(Path,argv[22:24])
assets=Path(argv[24])if len(argv)>24 else None
duos={}
for k,links in pairs.items():
    v=current[k]
    hits=[(a,b)for (a,b),ok in links.items()if ok and {a,b}<=seats(v)]
    if not hits:continue
    assert len(hits)==1
    i,r=hits[0]
    assert plans[k][i][0]==plans[k][r][0]and v.candidates[i][10:15]==v.candidates[r][10:15]
    if any(v.candidates[u][4]=='1'for u in hits[0]):
        assert k==sequence[388]
        continue
    duos[sequence.index(k)]=hits[0]
assert len(duos)==32
names={j:sequence[j]for j in duos}
def path(dir_,g):return dir_/(g["F"][0].digest+".ew4save")
def extract(file,selected):
    groups=defaultdict(lambda:defaultdict(list))
    for t,k,i,*vals in table(file):
        if k not in selected:continue
        groups[k][t].append(types[t](k,int(i),*(v if f in text else int(v)
                              for v,f in zip(vals,layout[t].split(),strict=True))))
    assert set(groups)==set(selected)
    return groups
records={}
jobs={}
authorities={}
for j,slots in duos.items():
    k=names[j]
    v=current[k]
    winner=int(v.brief[19])
    if winner in slots:
        g,where=identify(k,v)
        assert g["J"][0].digest==v.brief[27]and g["H"][0].digest==v.brief[26]
        assert g["N"][0].choice==winner
        records[j,winner]=(g,where/"states")
    for i in slots:
        z=v.candidates[i]
        assert z[1]==str(i) and z[3:5]==["1","0"]and z[18]in v.eligible
        authorities[j,i]=z[18]
        if (j,i) in records:continue
        jobs[j,i]=[k+"@"+str(i),v.brief[1],v.brief[4],v.summary[1],i,z[18],index[k]]
assert len(records)==13 and len(jobs)==51
old={r[1]for r in table(p152/"variants/events.tsv")if r[0]=="I"}
overlap=old&{r[0]for r in jobs.values()}
assert not overlap,overlap
def review():
    for k in names.values():
        assert sha(Path(index[k]))==current[k].brief[1]
review()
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
    assert a[1:]==records[j,duos[j][0]][0]['I'][0][1:]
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
    refs[j,i]=(k,i,a.seat,a.round,0,records[j,duos[j][0]][0]["N"][0].target,f.digest,save)


def compare(j):
    a,b=(records[j,i][0]for i in duos[j])
    def same(name):
        return [s[2:]for s in a[name]]==[s[2:]for s in b[name]]
    return (same("D"),same("R"),same("A"),a["F"][0].digest==b["F"][0].digest,
            a["F"][0].rng==b["F"][0].rng)
if __name__=="__main__":
    print(Counter(compare(j)for j in duos))
    for j in duos:
        if not compare(j)[2]or j in(34,400,425):
            print(j,names[j],duos[j],compare(j),[len(records[j,i][0]['A'])for i in duos[j]])
