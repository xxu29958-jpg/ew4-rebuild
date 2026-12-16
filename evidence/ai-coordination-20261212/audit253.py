"""Reconstruct the observer ledger from a private capture. No raw saves in output."""
import csv
import hashlib
import json
import sys
from collections import Counter
from pathlib import Path

if not __debug__:
    raise RuntimeError("Enable checks")
x = Path(sys.argv[1])


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def bill(path):
    info = json.loads(Path(str(path)+".bill").read_text())
    assert info["sha"]==sha(path) and info["code"]==0 and info["stderr"]==0
    assert not Path(str(path)+".stderr").stat().st_size
    return info

def load_run(path):
    logs={}
    current=None
    for line in path.read_text(encoding="utf8").splitlines():
        t=line.split()
        entry=t[0]
        if entry=="B":
            assert current is None and t[1] not in logs
            current={"B":t[2:],"A":{},"D":{},"C":[]}
            logs[t[1]]=current
        elif entry in ("A","D"):
            assert int(t[1]) not in current[entry]
            current[entry][int(t[1])]=line.split(" ",2)[2]
        elif entry=="Q":
            assert t[1]=="1" and "Q" not in current and len(t)==22
            current["Q"]=list(map(int,t[2:]))
        elif entry=="R":
            assert t[1]=="1" and "R" not in current and 0<=int(t[5])<=96
            current["R"]=list(map(int,t[2:]))
        elif entry=="C":
            current["C"].append(list(map(int,t[1:])))
        elif entry=="E":
            current["E"]=t[1:]
            assert set(current)==set("BRQADCE")
            assert current["B"][:2]==list(map(str,current["R"][:2]))
            assert current["D"].keys()==current["A"].keys()
            assert len(current["D"])==current["R"][-2]
            assert current["R"][-1] in current["D"] or current["R"][-1]==-1
            current=None
        else:
            raise ValueError(entry)
    assert current is None
    return logs


def choice(t):
    return t["D"].get(t["R"][-1])


def ballot(a,b):
    assert a["B"]==b["B"] and a["R"][:3]==b["R"][:3]
    return dict(score_or_trace=a["A"]!=b["A"],menu=a["D"]!=b["D"],winner=a["R"][-1]!=b["R"][-1],
                order=choice(a)!=choice(b),nodes=a["R"][3]!=b["R"][3],state=a["E"][1]!=b["E"][1],
                rng=a["E"][2:]!=b["E"][2:],commands=a["C"]!=b["C"])


def controls(t):
    return {key:value for key,value in t.items() if key!="Q"}


def summarize(a,b,keys):
    hits = [ballot(a[k],b[k]) for k in keys]
    return {q:sum(int(t[q]) for t in hits) for q in hits[0]}


def project(data):
    return {
        "cases":len(data),
        "nodes":sum(t["R"][3] for t in data.values()),
        "offers":sum(t["R"][4] for t in data.values()),
        "capacity":sum(t["R"][3]==96 for t in data.values()),
        "active":sum(t["R"][3]>0 for t in data.values()),
        "counts":[sum(t["Q"][i] for t in data.values()) for i in range(20)],
        "support":[sum(bool(t["Q"][i]) for t in data.values()) for i in range(20)],
    }


def order_diff(a,b):
    def decode(item):
        front, *parts = item.split(" u ")
        head,*lines = front.split(" | ")
        return head, parts, {int(t[0]):t[1:] for t in (s.split() for s in lines)}
    h1,u1,d1 = decode(a)
    h2,u2,d2 = decode(b)
    out=dict(lead=int(h1!=h2),intent=int(u1!=u2),scope=int(d1.keys()!=d2.keys()))
    for name,start,end in (("mission",0,1),("target",1,2),("priority",2,3),("floor",3,6),
                           ("when",6,8),("officer",8,9),("assignment",9,None)):
        out[name]=sum(d1[k][start:end]!=d2[k][start:end] for k in d1.keys() & d2.keys())
    return out


def dispatch(t):
    return [q[1:7] for q in t["C"]]


def prefix(a,b):
    return next((i for i,(x0,y0) in enumerate(zip(a,b)) if x0!=y0),min(len(a),len(b)))


def table(folder,name):
    with (folder/(name+".tsv")).open(encoding="utf8") as f:
        return list(csv.DictReader(f,delimiter="\t"))


def arm(k,mask,decision):
    file=x/"track"/f"{k}-{mask}.log"
    info=bill(file)
    output=file.read_text().splitlines()
    assert list(map(int,output[0].split()[2:]))==decision["Q"] and output[0].startswith("Q 1 ")
    final=json.loads(output[-1])
    folder=file.with_suffix("")
    assert int((folder/"steps.txt").read_text())==final["steps"]
    seat=decision["B"][1]
    start=int(decision["B"][0])
    orders=table(folder,"commands")
    turns=table(folder,"rounds")
    metrics=table(folder,"theater-metrics")
    rows=[q for q in turns if q["seat"]==seat]
    q=[m for m in metrics if m["seat"]==seat]
    ex=table(folder,"experiment")[0]
    assert int(ex["advisor_seed"])==spec[k]["seed"] and ex["tuning"]=="standard"
    assert ex["player_policy"]==ex["enemy_policy"]=="enhanced"
    assert ex["seat"]==rows[0]["focal_seat"]
    assert [int(t["round"]) for t in rows]==list(range(start,start+5)), (k,len(rows),start)
    assert [m["round"] for m in q]==[r["round"] for r in rows]
    assert final["player_won"] is None and final["round"]==start+4
    def integers(row,fields):
        return [int(row[j]) for j in fields.split()]
    head=[integers(t,"step round seat kind source target card") for t in orders[:len(decision["C"])]]
    assert head==[c[:7] for c in decision["C"]], k
    exchanges=[t for t in table(folder,"exchanges") if t["applied"]=="1" and seat in (t["seat"],t["defender"])]
    def combat(role):
        seq=[t for t in exchanges if (t["seat"]==seat)==role]
        return [len(seq)]+[sum(int(t[n+"_loss"]) for t in seq)
                           for n in (("actor","victim") if role else ("victim","actor"))]
    received=Counter()
    inflicted=Counter()
    names={t["seat"]:t["country"] for t in turns}
    for t in exchanges:
        active=t["seat"]==seat
        foe=names[t["defender"] if active else t["seat"]]
        received[foe]+=int(t["actor_loss" if active else "victim_loss"])
        inflicted[foe]+=int(t["victim_loss" if active else "actor_loss"])
    moves=[t for t in orders if t["seat"]==seat]
    peer=set(received)|set(inflicted)
    summary=dict(
        steps=final["steps"],timing=[info["ns"],info["peak"]],
        force=[integers(t,"cities ports units strength") for t in [rows[0],rows[-1]]],
        flow=[sum(integers(t,"units_created units_removed")[i] for t in rows[1:]) for i in range(2)],
        cash=[integers(t,"gold industry food") for t in [rows[0],rows[-1]]],
        orders=[len(moves),len(orders)],
        attack=combat(True),defend=combat(False),
        exchange={z:[received[z],inflicted[z]] for z in sorted(peer)},
        mission=[integers(t,"mission sector target issued") for t in rows[1:]],
        reserves=[integers(t,"assigned_reserves cross_theater_reserves") for t in q[1:]],
        isolated=[int(t["isolated_units"]) for t in q[1:]],
    )
    for j,e in enumerate((received,inflicted)):
        assert sum(e.values())==summary["attack"][1+j]+summary["defend"][1+j]
    return (summary, rows[0]["country"], sha(folder/"initial.ew4save"),
            [tuple(t[h] for h in ["round","seat","kind","source","target","card","offer","delegated"]) for t in orders],
            sha(folder/"final.ew4save"))


def main():
    source=json.loads((x/"cases.json").read_text(encoding="utf8"))
    assert len({v["sha"] for v in source.values()})==len(source)
    names=[f"opening{i}" for i in (0,1,2,3,4,7)]+[f"{kind}{i}" for kind in ("pulse","bare") for i in (0,3)]
    bills={n:bill(x/(n+".tsv")) for n in names}
    bank={n:load_run(x/(n+".tsv")) for n in names}
    old,new=bank["opening0"],bank["opening3"]
    assert source.keys()==old.keys()==new.keys()
    reverse=bank["opening4"],bank["opening7"]
    two={k for k in old if old[k]["Q"][1] or new[k]["Q"][1]}
    impacted={k for k in old if old[k]["Q"][3] or new[k]["Q"][3]}
    assert two==reverse[0].keys()==reverse[1].keys()
    assert impacted==bank["opening1"].keys()==bank["opening2"].keys()
    assert all(controls(new[k])==controls(reverse[1][k]) for k in two)
    assert all(old[k]["D"]==new[k]["D"] for k in old)
    assert all(old[k]["E"][2:]==new[k]["E"][2:] for k in old)
    switch=[k for k in old if choice(old[k])!=choice(new[k])]
    assert list(spec)==switch
    bare=bank["bare0"].keys()
    assert set(switch) <= bare and impacted <= bare
    assert {k for k in two if choice(old[k])!=choice(reverse[0][k])} <= bare
    p,q=bank["pulse0"],bank["pulse3"]
    for m,opening,pulse in ((0,old,p),(3,new,q)):
        native=bank["bare"+str(m)]
        assert bare==native.keys() and set(switch)==pulse.keys()
        for k in bare:
            assert controls(native[k])==controls(opening[k])
        for k in pulse:
            assert all(opening[k][key]==pulse[k][key] for key in ("B","R","D","A","Q"))
        for item in opening.values():
            assert item["E"][0]=="1" and not item["C"]
    sizes=Counter()
    for meta in source.values():
        save=Path(meta["path"])
        assert sha(save)==meta["sha"]
        with save.open("rb") as f:
            sizes[str(f.read(9)[8])]+=1
    evidence=x/"origin.tsv"
    bills["origin"]=bill(evidence)
    matches={}
    for line in evidence.read_text().splitlines():
        k,*items=line.split()
        before,after,same,gen,view=map(int,items)
        assert k not in matches and spec[k]["version"]==before and after==29
        assert same==int(gen and view and before==after)
        matches[k]=[same,gen,view]
    assert list(matches)==switch
    normalized=x/"unique.tsv"
    bills["unique"]=bill(normalized)
    aliases={}
    for line in normalized.read_text().splitlines():
        key,label=line.split()
        assert key not in aliases and (key==label or aliases[label]==label)
        assert old[key]==old[label] and new[key]==new[label]
        aliases[key]=label
    assert aliases.keys()==old.keys()
    # Identical observed work is a sensitivity grouping only, never a proof
    # that the entire state or legal information may be reused.
    states=len(set(aliases.values()))
    seen={}
    for k in old:
        key=tuple(repr(t[k][field]) for t in (old,new) for field in ("B","R","D","A","Q"))
        aliases[k]=seen.setdefault(key,k)
    distinct={k for k,v in aliases.items() if k==v}
    unique={i:{k:rows[k] for k in rows if k in distinct} for i,rows in [("old",old),("new",new)]}
    separate=dict(baseline=project(unique["old"]),revised=project(unique["new"]),full=summarize(old,new,distinct),
                  two=len(distinct&two),split=len(distinct&impacted),
                  reversed_old=summarize(old,reverse[0],distinct&two),
                  reversed_new=summarize(new,reverse[1],distinct&two),
                  pulse=summarize(p,q,distinct&set(switch)))
    results=dict(states=states,info_keys=len({tuple(o["R"][:3]) for o in old.values()}),separate=separate,normalized=[sum(y[i] for y in matches.values()) for i in range(3)],
        source=sizes,baseline=project(old),revised=project(new),full=summarize(old,new,old),
        reversed_old=summarize(old,reverse[0],two),reversed_new=summarize(new,reverse[1],two),
        two=len(two),split=len(impacted),natives=len(bare),bills=bills,
        pressure=summarize(old,bank["opening1"],impacted),
        order=summarize(old,bank["opening2"],impacted),
        pressure_later=summarize(bank["opening2"],new,impacted),
        pulse=summarize(p,q,switch),pairs=[])
    for j,k in enumerate(switch):
        one,two0=p[k],q[k]
        arms=[arm(k,m,h) for m,h in ((0,one),(3,two0))]
        assert arms[0][1:3]==arms[1][1:3]
        assert (arms[0][2]==source[k]["sha"])==bool(matches[k][0])
        for field in ("cash","force"):
            assert arms[0][0][field][0]==arms[1][0][field][0]
        d,e=dispatch(one),dispatch(two0)
        i=prefix(d,e)
        h0,h1=arms[0][3],arms[1][3]
        h=prefix(h0,h1)
        if d!=e:
            assert h==i
        results["pairs"].append(dict(
            index=j+1,representative=switch.index(aliases[k])+1,round=one["R"][0],country=arms[0][1],history=spec[k]["how"],
            changes=order_diff(choice(one),choice(two0)),gates=[one["R"][-1],two0["R"][-1]],
            charge=[one["R"][3],two0["R"][3]],
            first=[len(d),len(e),i,d[i:i+1],e[i:i+1]],random=one["E"][2:]!=two0["E"][2:],
            arms=[a[0] for a in arms],same=h0==h1,identical=arms[0][4]==arms[1][4],prefix=h))
    for pair in results["pairs"]:
        other=results["pairs"][pair["representative"]-1]
        assert all(pair[h]==other[h] for h in pair if h not in ("history","index","arms"))
        for a,b in zip(pair["arms"],other["arms"]):
            assert all(a[h]==b[h] for h in a if h!="timing")
    print(json.dumps(results,sort_keys=True,indent=2))


if __name__=="__main__":
    spec=json.loads((x/"spec.json").read_text(encoding="utf8"))
    main()
