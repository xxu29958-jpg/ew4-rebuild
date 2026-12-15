"""Check reported, authorized final draws against each original screening budget."""
import sys,json,csv
from pathlib import Path
from collections import Counter
from hashlib import sha256
sys.path.insert(0,str(Path(__file__).resolve().parent))
from scope186 import baseline,current,relevant,controls,index,closed,direct,area,args,table,sha,comparable
from strategy_lab.batches import Batch,Charge,ledger
from strategy_lab.competition import Decision,Entry
history=Path(args[17])
here=Path(args[1])
evidence=json.loads((here/"wide185.json").read_bytes())
base={(evidence['inputs'][k],m,t):v for k,m,t,u,v in evidence['rows'] if m and v[4]}
def raw(paths,want):
    data={}
    for file in paths:
        with file.open(encoding="utf8")as f:
            for x in csv.reader(f,delimiter='\t'):
                if x[0]=='T':
                    k=(x[1],int(x[4]),int(x[5]))
                    active=k in want
                    if active:
                        assert k not in data
                        rows=data[k]=[x,[],[]]
                elif active:rows[1 if x[0]=='E'else 2].append(list(map(int,x[1:])))
    return data

def proof(key,block,finish):
    header,events,groups=block
    slots=[r.split(",")for r in header[13:]]
    ids=[int(r[0])for r in slots]
    spent=tuple(map(int,header[8:11]))
    offers=tuple(Entry(int(i),int(s),int(n),int(p),bool(int(w)),tag=='U')for i,tag,p,n,s,d,x,w in slots)
    d=Decision((*key,*header[2:4]),96,spent,int(header[12]),int(header[11]),offers)
    charges=[Charge(p,ids[i],j,b,a,limit,l,y,bool(ok))for p,i,j,b,a,limit,l,y,ok in events]
    batch=[Batch(p,j,n,bool(ok))for p,j,n,ok in groups]
    result=ledger(d,charges,batch,finish_started=finish)
    assert result.limit==96-13+len(offers)and result.depth==4 and sum(spent)==int(header[7])
    mask=lambda minimum:sum(1<<o.key for o in offers if o.stage>=minimum)
    selected=[int(header[7]),mask(2),mask(3),result.draws[1],result.incomplete_cost,d.winner.key]
    return selected
def digest(r):
    return sha256(json.dumps(r,separators=(",",":")).encode()).hexdigest()

old=raw([history/"panel.tsv",history/"newwide.tsv"],base)
if (area/"all/panel.tsv").is_file():
    files=[area/'all/panel.tsv']
else:
    files=[area/'panel.tsv',area/'extra/panel.tsv']
new=raw(files,base)
direct_panel=raw([area/"plain/panel.tsv"],base)
assert len(direct_panel)==60 and all(z==new[k]for k,z in direct_panel.items())
assert old.keys()==base.keys()==new.keys()
def row(k):
    a,b=old[k],new[k]
    x=proof(k,a,False)
    y=proof(k,b,True)
    assert x==base[k] and x[1:3]==y[1:3] and y[3]==x[3]+1 and not y[4]
    assert x[-1]==y[-1]or k in direct_panel
    assert a[0][:7]==b[0][:7]and a[0][8:10]==b[0][8:10]
    assert [s.split(',')[:2]for s in a[0][13:]]==[s.split(',')[:2]for s in b[0][13:]]
    assert a[2][:-1]==b[2][:-1] and a[2][-1][:-1]==b[2][-1][:-1]and not a[2][-1][-1]and b[2][-1][-1]
    assert a[1][-1][-1]==0 and a[1][-1][4]==a[1][-1][5]
    adjusted=[r[:5]+[96 if r[0]==4 else r[5]]+r[6:]for r in a[1][:-1]]
    assert adjusted==b[1][:len(adjusted)]
    assert a[1][-1][:4]==b[1][len(adjusted)][:4]
    ids=[int(z.split(',')[0])for z in b[0][13:]]
    start=x[0]-x[4]
    tail=[[ids[i],lo,hi,score]for p,i,d,lo,hi,limit,depth,score,ok in b[1] if p==4 and d==x[3]]
    earlier=[int(v.split(',')[6])for v in a[0][13:]if int(v.split(',')[4])==3]
    later=[int(v.split(',')[6])for v in b[0][13:]if int(v.split(',')[4])==3]
    assert tail[0][1]==start
    return [evidence["inputs"].index(k[0]),k[1],k[2],int(k in direct_panel),digest(adjusted),y,tail,earlier,later]
records=[row(k)for k in sorted(base)]
def branch(k):
    a,b=baseline[k],current[k]
    assert a.brief[19]==b.brief[19]and a.brief[21:28]==b.brief[21:28]
    def summary(z):
        return [*map(int,z.brief[14:20]),z.stats["excluded"]]
    return [a.brief[1][:16],int(k in relevant),summary(a),summary(b),digest(b.brief[21:28])]
def record():
    return dict(panels=records,stored=[branch(k)for k in baseline if k in controls|relevant],
                closed=[[v[1][:16],int(v[14]),digest(v[:28])]for v in closed])
if __name__=="__main__":
    data=record()
    print(len(records),Counter((r[2],r[5][0],len(r[6]))for r in records).most_common(6))
    print(Counter((r[0],r[5][-1])for r in records if r[5][5]!=base[evidence['inputs'][r[0]],r[1],r[2]][5]))
    with (area/"public/release186.json").open("x",encoding="ascii",newline="\n")as f:print(json.dumps(data,separators=(",",":")),file=f)
