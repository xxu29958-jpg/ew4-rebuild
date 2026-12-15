"""Projection of the first observed commitments and paired command windows. See history178.md."""
from collections import Counter
from contextlib import redirect_stdout
from pathlib import Path
import hashlib
import io
import json
import sys
here,old,tail,inputs=map(Path,sys.argv[1:5])
sys.path.insert(0,str(here))
sys.argv=sys.argv[:1]+sys.argv[5:]
with redirect_stdout(io.StringIO()):
    from home178 import live,new,after,active,arm,order,out,scope,record,changed,diff
    from direct178 import cases as matched
    from results152 import affected,command
    from start145 import table,sha


def save(file,thing):
    with (out/'public'/file).open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(thing,separators=(",",":")),file=f)


def decision(z):
    tree=[e for e in z.events if e[0]=='V']
    facts=[sum(e[3]=='4' for e in tree),sum(e[4]=='1' for e in tree),z.stats["excluded"]]
    seats=[int(c[1])for c in z.candidates if int(c[8])==3] if z.stats['panel'] else []
    return [*map(int,z.brief[14:20]),*facts,len(tree),seats]


def mark(rows):
    return hashlib.sha256(json.dumps(rows,separators=(",",":")).encode()).hexdigest()


def branch(z,g,p):
    nation=g["I"][0]
    assert g['F'][0].rejected==0 and all(t.ok for t in g['A'])
    assert p["F"][0].why=='player' and p["I"][0].rng==g["F"][0].rng
    assert all(t.seat!=nation.seat for t in p["B"])
    head=[list(t[2:])for t in g['A']]
    attack=[t[1:]for t in p["A"] if t.command in(3,10) and t.other==nation.seat]
    forces=[(v.uid,v.sector,v.target,v.tile,v.distance,y.tile,y.distance,y.progress)
            for v,y in zip(g["R"],g["Y"],strict=True)]
    assert all(v.uid==y.uid for v,y in zip(g["R"],g["Y"],strict=True))
    score=[list(map(int,(c[1],c[6],c[7],c[10],c[11],c[12],c[13],c[14])))for c in z.candidates if c[3]=='1']
    return dict(numbers=score,leading=g["N"][0][6:11],orders=[r[2:14]for r in g["D"]],reserves=forces,
                budget=[r[2:]for r in g["B"]],home=head,incoming=attack,battles=sum(t.command in(3,10) for t in p['A']),
                first=z.brief[21:28],end=[g["F"][0].rng,g["F"][0].digest],
                subsequent=mark(p["A"]),plans=mark([x[1:6]for x in p['N']]),
                next=p["F"][0][1:8],observation=p["E"][0][1:],
                fingerprint=p["F"][0].digest)


def turns(h):
    a,b=live[h],new[h]
    p,r=after[h]
    return dict(nation=a["I"][0].nation,seat=a["I"][0].seat,turn=a["I"][0].round,
                options=[branch(active[h],a,p),branch(arm[h],b,r)],
                orders=affected(p,r,"A",lambda t:(t.turn,command(t))),
                settlements=affected(p,r,"A",lambda t:t[1:]),
                tasks=affected(p,r,"N",lambda t:t[1:6]))


def branches(z):
    return [[int(e[i])for i in (1,2,3,4,8)]for e in z.events if e[0]=='V']


def collect():
    seq={k:i for i,k in enumerate(arm)}
    assert len({z.brief[1]for z in arm.values()})==len(seq)
    rows=[]
    for k,v in arm.items():
        start=active[k]
        assert v.brief[22] in ["1","-1"] and start.brief[22] in ["1","-1"]
        assert v.brief[:14]==start.brief[:14] and v.pool==start.pool
        tag=[k in scope,k in diff,k in matched,start.brief[21]!=v.brief[21],
             start.brief[24:26]!=v.brief[24:26],start.brief[27]!=v.brief[27]]
        rows.append([v.brief[1][:16],*map(int,tag),decision(start),decision(v)])
    trees={seq[k]:[branches(active[k]),branches(z)]for k,z in arm.items()if active[k].stats["tree"]}
    return dict(rows=rows,trees=trees,lookups=[(seq[h],*v)for h,*v in record],
                changes={seq[h]:turns(h)for h in order})


def timings():
    sys.argv=sys.argv[:1]+[str(here),str(old),str(inputs)]+sys.argv[1:]
    from meter178 import cases,times,off
    return dict(cases=[list(arm).index(k)for k in cases],bench=times,
                closed=[(r[1][:16],int(r[14]),int(r[22]),mark(r[:7]+r[13:28]))for r in off])


def panel():
    saved=sys.argv
    sys.argv=[saved[0],saved[1],str(tail),saved[12]]
    with redirect_stdout(io.StringIO()):
        import ledger175 as history
    sys.argv=saved
    history.loc=out
    path=history.parse("panel")
    assert history.package()==json.loads((Path(saved[1])/"pressure175.json").read_text())
    return [[m,*[history.selected(path[history.k,m,t])for t in (10,11)]]for m in sorted(history.cases)]


if __name__=="__main__":
    data=collect()
    data["british"]=panel()
    data["runtime"]=timings()
    save("history178.json",data)
