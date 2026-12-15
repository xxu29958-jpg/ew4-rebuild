"""Cross-check upward values from common, already-paid decision panels.

Optional external fixtures are supplied by the researcher, never required
by either production adapter. The integer risk oracle here is independent
of the native calculation and is restricted to these observed ranges.
"""
from collections import Counter, defaultdict
from fractions import Fraction as Q
from itertools import permutations
from pathlib import Path
from statistics import median
import csv
import json
import subprocess
import sys

from against153 import reference
from panels154 import strategy, dispatch

if not __debug__:
    raise RuntimeError("checks required")


def fixtures(folder):
    traces = list(csv.reader((folder/"trace.tsv").open(), delimiter="\t"))
    data = defaultdict(dict)
    winner = {}
    with (folder/"panel.tsv").open() as stream:
        for r in csv.DictReader(stream, delimiter="\t"):
            k, slot = int(r["case"]), int(r["id"])
            y = tuple(map(int,r["samples"].rstrip(",").split(",")))
            fields = tuple(r[x] for x in ("primary","mission","target","allocation","budget"))
            assert slot not in data[k]
            assert int(r["paid"])==int(traces[k][4]) and int(r["winner"])==int(traces[k][3])
            assert int(traces[k][6])==len(y)
            assert int(r["mean"])==sum(y)//len(y) and int(r["tail"])==min(y)
            data[k][slot]=(int(r["value"]),Q(r["weight"]),int(r["penalty"]),int(r["info"]),y,fields)
            winner[k]=int(r["winner"])
    for k,t in enumerate(traces):
        assert int(t[0])==k and 0<int(t[4])<=96
        row = [tuple(map(int, s.split(":"))) for s in t[8].rstrip(";").split(";")]
        assert len(row)==int(t[2]) and len({s[0] for s in row})==len(row)
        assert sum(s[2] for s in row)==int(t[4])
        if t[1]=="staged_shared_panel_ply4":
            assert len(data[k])==int(t[5])
            assert set(data[k])=={s[0] for s in row if s[3]==3}
            for r in row:
                if r[0] in data[k]:
                    assert r[1] and (r[4],r[7])==(data[k][r[0]][0],data[k][r[0]][2])
        else:
            assert t[1]=="ismcts_ucb" and k not in data
    return [(k,winner[k],rows) for k,rows in data.items()]


def saved(control,fixed,contracts,relay):
    _, roots, _ = reference(control,fixed,contracts)
    trips = {}
    with (relay/"roots.tsv").open() as f:
        for t in csv.DictReader(f,delimiter="\t"):
            trips[int(t["turn"]),int(t["offer"])]=tuple(map(int,t["loads"].split(",")))
    for name, stream in (("saved",strategy(control,fixed,contracts)),("relay",dispatch(relay))):
        tables = []
        for k,winner,entries,credits,paid in stream:
            if not entries:
                continue
            assert 0<paid<=96
            data={}
            for slot,e in entries.items():
                if name=="saved":
                    lead,directives,special=roots[k][slot][1]
                    fields=(lead,tuple(d[:2] for d,_,_ in directives),
                            tuple(d[2] for d,_,_ in directives),
                            tuple(a for _,a,_ in directives),
                            tuple(d[4:7] for d,_,_ in directives))
                    # Slot retains omitted attributes like priority or departure.
                else:
                    jobs=trips[k,slot]
                    fields=(sum(j>=0 for j in jobs),tuple(sorted(jobs)),*jobs)
                data[slot] = e.score, e.objective.weight, credits[slot]-e.objective.adjustment,credits[slot],e.values,fields
            tables.append((k,winner,data))
        yield name,tables


def score(row,y):
    _, w, charge, credit, _, _ = row
    assert y and max(map(abs,y))<10**6 and 0<=credit<=18
    total=len(y)
    lower=sum(sorted(y)[u//4] for u in range(total))
    x=int(Q(sum(y),total))
    z=int(Q(lower,total))
    v=(1-w)*x+w*z
    return ((1 if v>=0 else -1)*((2*abs(v.numerator)+v.denominator)//(2*v.denominator))
            +credit-charge)


def submit(folder,source,label):
    lines=[]
    for num,(k,win,data) in enumerate(source):
        lines.append((num,len(data),data[win][0]))
        fields=[{} for _ in range(5)]
        for i,(v,w,charge,credit,samples,keys) in data.items():
            risk=(Q(1,4)-w)/Q(45,1000)
            tags=[g.setdefault(t,len(g)) for g,t in zip(fields,keys,strict=True)]
            lines.append((i,v,*tags,i,len(samples),risk.numerator,risk.denominator,charge,credit,*samples))
    raw="".join(" ".join(map(str,r))+"\n" for r in lines).encode()
    with (folder/(label+".txt")).open("xb") as f:
        p=subprocess.run([folder/"transfer157.exe"],input=raw,stdout=f,stderr=subprocess.PIPE,timeout=90)
    assert p.returncode==0,p.stderr
    return p.stderr.decode().strip()


def read(folder,source,label,external=None):
    native={}
    for line in (folder/(label+".txt")).read_text().splitlines():
        n,i,j,*data=map(int,line.split())
        assert (n,i,j) not in native
        native[n,i,j]=data
    if external:
        saved={}
        with (external/"pressure.csv").open() as f:
            for r in csv.DictReader(f):
                z={k:int(v) for k,v in r.items()}
                saved[z["case"],z["id"],z["world"]]=z
        assert len(saved)==len(native)
    c=Counter()
    rank,change,blocked,targets=[],[],[],[]
    examples=[]
    for n,(k,win,rows) in enumerate(source):
        assert len({len(v[4]) for v in rows.values()})==1
        top=max(v[0] for v in rows.values())
        assert rows[win][0]==top
        width=len(rows[win][4])
        codes={i:v[5]+(i,) for i,v in rows.items()}
        def mask(i):
            # One comparison per subset, then reuse across all orders.
            result={}
            for bits in range(32):
                ok=[a for a,key in codes.items() if all(codes[i][j]==key[j] for j in range(5) if (bits>>j)&1)]
                result[bits]=max(rows[a][0] for a in ok)
            return result
        c["panels"]+=1
        c["roots"]+=len(rows)
        c["atoms"]+=width
        c["ties"]+=sum(v[0]==top for v in rows.values())>1
        c["distinct_groups"]+=len({key[:j] for key in codes.values() for j in range(7)})
        fragile=0
        drop=[]
        for j in range(width):
            if width==1:
                drop.append((-1,-1))
                continue
            cut={i:score(v,v[4][:j]+v[4][j+1:]) for i,v in rows.items()}
            drop.append((max(cut.values()),cut[win]))
            c["drop_queries"]+=1
            loses=cut[win]<max(cut.values())
            c["loses"]+=loses
            fragile+=loses
        c["fragile_cases"]+=fragile>0
        for i,row in rows.items():
            old,_,_,_,xs,_=row
            assert score(row,xs)==old
            paths=mask(i)
            chain=[paths[(1<<l)-1] for l in range(6)]+[old]
            gaps=[a-b for a,b in zip(chain,chain[1:])]
            assert sum(gaps)==top-old and min(gaps)>=0
            for l,d in enumerate(gaps):
                c[f"level_{l}"]+=d>0
            critical=set()
            c["below"]+=old<top
            for j,x in enumerate(xs):
                immediate,fall,needed,total,dropped=native.pop((n,i,j))
                def at(move):
                    return score(row,xs[:j]+(x+move,)+xs[j+1:])
                assert 0<needed<10**6
                c["returns"]+=1
                c["rounded_edge_differences"]+=at(needed)!=total or at(needed-1)>top
                c["direction_differences"]+=at(8)!=immediate or at(-min(x-1,8) if x>0 else -8)!=fall
                if width>1:
                    c["drop_round_differences"]+=dropped!=score(row,xs[:j]+xs[j+1:])
                if external:
                    r=saved[k,i,j]
                    assert (x,needed,total,top-old,*drop[j])==tuple(r[t] for t in (
                        "raw","required","new_total","gap","drop_best","drop_winner"))
                    assert gaps==[r[f"p{l}"] for l in range(1,6)]+[r["leaf"]]
                if top==old:
                    continue
                critical.add(needed)
                targets.append(needed)
                c["shocks"]+=1
                c["unchanged_local"]+=immediate==old
                c["new_high"]+=immediate>top
                c["join"]+=immediate==top
                c["still_lower"]+=immediate<top
                if immediate>old and immediate<=top:
                    blocked.append((paths,old,immediate))
                if len(examples)<4 and immediate>top:
                    examples.append([k,win,i,j,old,x,immediate,top,needed])
            c["different_required"]+=len(critical)>1
    assert not native
    out={"counts":dict(c),"median":median(targets) if targets else None,"examples":examples}
    cuts=[set() for _ in blocked]
    stops=[]
    for order in permutations(range(5)):
        counts=[0]*6
        for idx,(p,old,new) in enumerate(blocked):
            # Walk UP from the complete proposal. First constraint whose
            # relaxation restores a competitor at least as good.
            m=31
            cause=5
            if new>p[m]:
                for axis in reversed(order):
                    m ^= 1<<axis
                    if new<=p[m]:
                        cause=axis
                        break
            cuts[idx].add(cause)
            counts[cause]+=1
        stops.append(counts)
    out.update(first=stops[0],low=list(map(min,zip(*stops))),high=list(map(max,zip(*stops))),
               variable=sum(len(s)>1 for s in cuts))
    return out


if __name__=="__main__":
    work, control, fixed, contracts, relay = map(Path,sys.argv[1:6])
    tables = dict(saved(control,fixed,contracts,relay))
    if len(sys.argv)>6:
        external=Path(sys.argv[6])
        tables["supplied"]=fixtures(external)
    for label,payload in tables.items():
        file=work/(label+".txt")
        if not file.exists():
            print(label,submit(work,payload,label),flush=True)
        results=read(work,payload,label,external if label=="supplied" else None)
        with (work/(label+".json")).open("x",encoding="utf8",newline="\n") as f:
            json.dump(results,f,separators=(",",":"))
            f.write("\n")
        print(label,results,flush=True)
