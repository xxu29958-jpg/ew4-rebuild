import sys,collections,hashlib,subprocess
from pathlib import Path
q=Path(sys.argv[1])
def read(n):
 x=collections.defaultdict(lambda:collections.defaultdict(list))
 for l in (q/(n+'.raw')).read_text('utf8').splitlines():
    a,k,t,*r=l.split('\t');x[k][a].append(r)
 return x
a,b=map(read,['plain','joint'])
fp=q/'responses.raw'

rows=collections.defaultdict(lambda:collections.defaultdict(list))
for l in fp.read_text(encoding='utf8').splitlines():
    t,k,z,i,*rest=l.split('\t')
    rows[k,z][t].append(rest)

import json
out=[]
for k in sorted(a):
    old,new=a[k],b[k]
    x,y=rows[k,"0"],rows[k,"1"]
    assert all(old[t]==new[t]for t in ("I","L","B","R","P","A","Y"))
    assert all(e[4]=="1" for e in new['A'])
    identical=lambda r:[s for s in r["Z"]if len(s)==1]
    assert identical(old)==identical(new)
    assert all(x[t]==y[t] for t in ("B","N","A"))
    assert x['F'][0][:-1]==y['F'][0][:-1] and x['F'][0][0]=='player'
    for t in ("I","E"):
        assert x[t][0][:4]==["1"]*4
        assert y[t][0][:4]==["0","1","1","1"]
        assert x[t][0][-1]==y[t][0][-1]
    def compact(r):
        n,=r["N"]
        return dict(nodes=int(n[3]),choice=int(n[4]),name=n[5],
            aim=list(map(int,n[6:])),orders=[list(map(int,t[:9]))for t in r["D"]],
            scores={s[0]:list(map(int,s[2:13])) for s in r["Q"] if s[0] in {old["N"][0][4],new["N"][0][4]}})
    def digest(v):return hashlib.sha256(json.dumps(v,separators=(',',':')).encode()).hexdigest()
    who=new['N'][0][0]
    freq=lambda events,i:dict(collections.Counter(r[i]for r in events))
    out.append(dict(index=int(k),before=compact(old),after=compact(new),own=freq(new["A"],0),
        accounts=[list(map(int,t[:3]))for t in new["B"]],own_fields=digest(new["A"]),rng=digest(identical(new)),
        own_clashes=[list(map(int,v[1:3]+v[7:8]+v[12:15]))for v in new["A"]if v[0]in("3","10")],
        others=freq(y["A"],2),other_fields=digest(y["A"]),decisions=int(y["F"][0][5]),cost=int(y["F"][0][6]),
        balance=list(map(int,y["F"][0][10:13])),
        attacks=[list(map(int,v[:5]+v[13:16]))for v in y["A"]if v[2]in("3","10") and v[8]==who]))
print(json.dumps(out,indent=2))
