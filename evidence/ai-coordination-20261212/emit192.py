"""Project the correction increment and only paid equal-return pairs. Archives stay immutable."""
from pathlib import Path
from collections import Counter,defaultdict
from itertools import combinations
import sys,json,hashlib
if not __debug__:raise RuntimeError("enable checks")
sys.path[:0]=[str(Path(__file__).resolve().parent),sys.argv[1]]
from run192 import (here,root,cases,selected,controls,trace,paid,res,plans,sha)
from spend192 import (charges,scope,arm,updated,targets,early,actual,later,plain,current,corrected,eligible,seats)
def pack(x):
    return json.dumps(x,separators=(',',':'),sort_keys=True)
def digest(x):
    return hashlib.sha256(pack(x).encode()).hexdigest()
def events(v):
    return [[t.stage,t.root,t.draw,t.before,t.after,t.limit,t.reused,t.value,int(t.complete),t.shared_from] for t in charges(v)]
def compact(v):
    return [*map(int,v.brief[14:20]),sorted(seats(v))]
def funds():
    old=json.loads((here/"admission185.json").read_bytes())
    def file_rows(name,suffix):
        result=[]
        for line in (root/name/"96"/("detail.tsv."+suffix)).read_text().splitlines():
            k,*r=line.split()
            result.append([list(current).index(k),*map(int,r)])
        return result
    data=dict(original=sha(here/"paid190.json"),omitted=[],extra=[],
              cuts=file_rows("exact","cuts"),credit=file_rows("exact","work"))
    assert data['cuts']==file_rows("early","cuts")
    for j,(k,v)in enumerate(updated.items()):
        assert v.brief[1][:16]==old["rows"][j][0]
        if k in scope:continue
        data["omitted"].append([j,events(v)])
        if k not in targets:continue
        steps=(v,early[k],later[k],actual[k],plain[k],res[k])
        for z in steps:
            assert v.brief[:14]==z.brief[:14] and v.brief[18:20]==z.brief[18:20]
            assert v.brief[21:28]==z.brief[21:28] and v.pool==z.pool and v.directives==z.directives
            assert [r[:5]+r[6:]for r in v.candidates]==[r[:5]+r[6:]for r in z.candidates]
        assert list(charges(actual[k]))==list(charges(early[k]))==list(charges(plain[k]))
        assert list(charges(v))==list(charges(later[k]))
        assert current[k].brief[:28]==v.brief[:28]
        data["extra"].append([j,[compact(z)for z in steps],events(actual[k]),digest(v.brief[21:26])])
    return data

def scans():
    typed=defaultdict(dict)
    for k,z in res.items():
        tick=0
        for t in charges(z):
            if t.reused or t.after==t.before:continue
            tick+=1
            value=trace[k,tick]
            assert value['i']==t.root
            r=value['rows']
            assert len(r["T"])==len(r["W"])==1 and r["W"][0][1:3]==[1,0]
            if t.stage==0:assert r['T'][0][2]==t.value
            assert (t.root,t.draw)not in typed[k]
            typed[k][t.root,t.draw]=r
        assert tick==sum(key==k for key,n in trace)
    return typed

def project():
    typed=scans()
    material={}
    records=[]
    extra=Counter()
    for j,spent,winner,a,b,n,d,f,g,x,y in cases:
        k=list(corrected)[j]
        v=corrected[k]
        fields=[(0,3),(3,7),(7,10),(10,11),(11,12)]
        def flat(r):return [*r[0],list(r[1]),list(r[2])]
        diffs=[int(any(flat(f[t])[l:r]!=flat(g[t])[l:r]for t in d))for l,r in fields]
        records.append([j,a,b,sorted(d),diffs])
        for i in (a,b):
            key=(j,i)
            if key in material:continue
            paidrows=[]
            for slot in range(n):
                r=typed[k][i,slot]
                sub=r['S']
                assert sub and len({l[0]for l in sub})==len(sub)
                total=sub[-1][-1]
                coord,fee,base=r['T'][0]
                assert fee==int(v.candidates[i][13])
                assert abs(total-coord-sum(t[-2]for t in sub))<0.0000001
                assert int(total+(.5 if total>=0 else -.5))==base
                paidrows.append([total,base,coord,digest([r['L'],r['S']])[:16]])
                for z in r['M']:
                    if any(u[1]==z[3]and u[0]!=z[0]for u in r['U']):
                        extra.update(left=1,advance=z[1]==0,retarget=z[1]==0 and z[2]!=z[5])
            first=typed[k][i,0]
            material[key]=[j,i,paidrows,first if j==54 else {}]
    print("changes",len(records),len(material),sum(len(r[2])for r in material.values()),extra)
    return dict(records=records,plans=list(material.values()))

def save(name,item):
    with (root/"public"/(name+"192.json")).open("x",encoding="ascii",newline="\n")as f:
        print(pack(item),file=f)

if __name__=="__main__":
    spent=funds()
    items=project()
    save("charges",spent)
    save("draws",items)
