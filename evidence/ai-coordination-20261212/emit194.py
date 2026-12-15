"""Emit only the decision rows needed for the public replay."""
from pathlib import Path
from hashlib import sha256
from collections import Counter
from itertools import combinations
import sys,json
if not __debug__:raise RuntimeError("enable checks")
sys.path[:0]=[str(Path(__file__).resolve().parent),sys.argv[1]]
from run194 import (sequence,data,current,repaired,latest,related,affected,prefix,seats,
                    covered,raw,folder,straight,disabled,arm,guard,sha)
from run193 import pairs,sectors,basis,eligible,record,targets
from load184 import charges
from dataclasses import astuple
report,history=Path(raw[1]),Path(raw[17])
def compare_masks(prior,folder):
    import csv
    def blocks(p,want=None):
        rows={}
        with p.open(encoding="utf8")as f:
            for t in csv.reader(f,delimiter="\t"):
                if t[0]=="T":
                    key=t[1],int(t[4]),int(t[5])
                    if want is None or key in want:
                        assert key not in rows
                        rows[key]=[t]
                elif key in rows:
                    if t[:2]==["E","4"]:
                        expected="96" if want is None or key[1]==0 else "92"
                        assert t[6]==expected
                        t[6]="96"
                    rows[key].append(t)
        return rows
    path=folder/"shared"
    assert (path/"panel.ok").read_text().split()==[sha(path/"panel.tsv"),sha(path/"panel.exe")]
    now=blocks(path/"panel.tsv")
    old=blocks(prior/"newwide.tsv",now)
    same={k for k in now if old.get(k)==now[k]}
    assert len(now)==len(old)==len(same)==331
    return now,old

def digest(x):
    return sha256(json.dumps(x,separators=(",",":")).encode()).hexdigest()
def commitment(v):
    return digest([v.brief[1:14],v.brief[19],v.brief[21:28],v.directives,v.pool])[:24]
def details(v):
    return [[int(e[1]),int(e[8]),int(e[6]),int(e[5]),int(e[14]),
             int(e[10]),int(e[11]),int(e[12]),int(e[4])]for e in v.candidates if e[3]=="1"]
def item(v):
    return [commitment(v),list(map(int,v.brief[14:20])),details(v),
            [astuple(t)for t in charges(v)],
            [[int(x),int(y),int(z),q=="1"]for p,x,y,z,q in (e for e in v.events if e[0]=="P")]]
def groups():
    old,new=compare_masks(history,folder)
    traces={k:row for k,row in new.items() if k[1]}
    cases=json.loads((report/"wide185.json").read_bytes())
    assert {k for k,v in current.items()if v.meta[22]=="1"}==set(cases["inputs"])
    hits=[(k,x,y,n)for k in cases["inputs"]for x,y,n,_,_ in related[k]if n<=6]
    assert hits==[(sequence[388],5,8,0)]
    masks={m:val for j,m,t,_,val in cases["rows"]if cases["inputs"][j]==hits[0][0]and m and t==11
           and val[1]&(1<<5) and val[1]&(1<<8)}
    assert set(masks)=={m for _,m,_ in traces}
    return [[m,digest(old[k]),digest(new[k])] for k in sorted(traces) for m in [k[1]]]
def encoding():
    rows=[]
    for j,k in enumerate(sequence):
        a,b,c=current[k],latest[k],repaired[k]
        if k in related:
            assert covered(a,c)and seats(a)==seats(c)
        assert a.chosen==b.chosen==c.chosen
        assert a.brief[19]==b.brief[19]==c.brief[19]and a.brief[21:28]==b.brief[21:28]==c.brief[21:28]
        if k not in related:continue
        different=k in affected
        rows.append([j,a.meta[10],int(a.brief[5]),int(a.brief[6]),list(map(int,a.brief[14:20])),
                     a.stats['excluded'],len(prefix(a)),[item(a),item(b),item(c)]if different else []])
    proof=[]
    for k,z in arm.items():
        j=sequence.index(k)
        ok=[i for i,c in enumerate(z.candidates)if c[3]=="1"]
        proof.append([j,sorted(sectors[k].items()),
                      [[i,basis[k][i],int(z.candidates[i][10])]for i in ok],
                      [[i,r]for (i,r),valid in sorted(pairs[k].items())if valid]])
    return dict(source=sha(report/"paid190.json"),correction=sha(report/"charges192.json"),
                versions=[sha(Path(raw[i])/"build/probe.exe") for i in(20,21)],
                trials=[len(targets),len(arm),len(affected),len(straight),len(disabled)],
                optional=groups(),orders=proof,rows=rows)
if __name__=="__main__":
    info=encoding()
    with (folder/"public/requests194.json").open("x",encoding="utf8",newline="\n")as f:
        json.dump(info,f,separators=(",",":"))
        f.write("\n")
    print(info["trials"],len(info["rows"]),len(info["optional"]))
