"""Reconcile issued orders with actions. An assignment, label or site request alone is not an outcome."""
from collections import Counter
from pathlib import Path
import sys
import json
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from state147 import read, table, sha


def summarize(data,plans,root):
    tally=Counter()
    totals={}
    moves=Counter()
    for k,g in data.items():
        orders={(d.sector,d.mission,d.target) for d in g["D"]}
        start,plan,end=g["I"][0],g["N"][0],g["F"][0]
        assert start.key==k and end.why=="advanced"
        assert not end.rejected and all(a.ok for a in g["A"])
        assert sha(root/"states"/(end.digest+".ew4save"))==end.digest
        assert orders=={(d.sector,d.mission,d.target)for d in g["Z"]}
        assert len(g["B"])==2
        for b in g["B"]:
            assert 0<=b.claimed<=b.gold and 0<=b.production<=b.ind
            assert b.claimed==sum(l.gold for l in g["L"] if l.tick==b.tick)
            assert b.production==sum(l.ind for l in g["L"] if l.tick==b.tick)
        for p in g["P"]:
            if p.sector>=0:
                assert (p.sector,p.mission,p.target) in orders
                if p.role>=0:
                    assert p.role==p.sector
            elif p.role>=0:
                assert p.planner=="production_or_macro" and p.src==p.dst and p.command not in (-1,1,3)
            assert p.same or (p.command==-1 and p.status==7)
        for r,y in zip(g["R"],g["Y"],strict=True):
            assert (r.uid,r.sector)==(y.uid,y.sector)
            assert r.authority and r.eligible and r.sector==r.received
            assert (r.received,r.mission,r.target) in orders
            moves[r.progress+"->"+y.progress]+=1
            if y.progress!="unavailable":
                assert (y.received,y.mission,y.target)==(r.received,r.mission,r.target)
        tally.update(dict(
            inputs=1,defense_available=int(k in plans),defense=any(d.mission==1 for d in g["D"]),
            multi=len(orders)>1,prior=any(d.committed<d.reviewed for d in g["D"]),
            assignments=len(g["R"]),orders=len(orders),front_plans=sum(p.sector>=0 for p in g["P"]),
            orders_with_ally=sum(d.allied for d in g["D"]),actions=len(g["A"]),
            reserved_waits=sum(p.role>=0 and p.command<0 for p in g["P"]),
            same_site=sum(p.role>=0 and p.sector<0 for p in g["P"])))
        for s in g["S"]:
            if s.goal>=0:
                tally["coalition_goals"]+=1
                if (s.sector,s.task,s.goal) in orders:
                    tally["coalition_aligned"]+=1
        for name,fields in [("national",[plan.mission]), ("theater",[d.mission for d in g["D"]]),
                            ("commands",[a.command for a in g["A"]]),("end",[r.progress for r in g["Y"]])]:
            totals.setdefault(name,Counter()).update(map(str,fields))
    return dict(tally=tally,transitions=moves,**totals)


def results(q,b):
    data,gates=read(q,b)
    available=set()
    for r in table(b/"96/detail.tsv"):
        if r[0]=="I":
            k=r[1]
            legal=set()
        elif r[0]=="R" and r[3]=="1":
            legal.add(r[1])
        elif r[0]=="D" and r[1] in legal and r[3]=="1":
            available.add(k)
    no_lead={k:g for k,g in data.items() if not gates[k][2]}
    return dict(all=summarize(data,available,q),without_u_lead=summarize(no_lead,available,q))


if __name__=="__main__":
    payload=results(*map(Path,sys.argv[1:3]))
    with Path(sys.argv[3]).open("x",encoding="utf-8",newline="\n")as f:
        json.dump(payload,f,sort_keys=True,indent=2)
        f.write("\n")
