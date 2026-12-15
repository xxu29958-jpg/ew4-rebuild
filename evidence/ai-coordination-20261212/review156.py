"""Actor-visible observations at recorded turn boundaries. No inferences beyond handoff."""
import json
from pathlib import Path
from collections import Counter, defaultdict
import sys
from state147 import sha, table
from observe156 import select
from results152 import packet, layout, keep, responses, affected, command, reply
from pairs152 import replay
from respond152 import schedule


def read_views(out):
    raw = {}
    rows = list(table(out/"views.tsv"))
    assert (out/"views.tsv.verified").read_text().split() == [
        sha(out/"views.tsv"),sha(out/"sight156.exe"),*[r[2] for r in rows]]
    for k,i,h,n,seen,foes,known in rows:
        cells = {int(t) for t in seen.split(",") if t}
        visible = {int(t[0]):tuple(map(int,t[1:])) for p in foes.split(",") if p
                   for t in [p.split(":")]}
        assert all(0<=i<int(n) for i in cells) and all(t[0] in cells for t in visible.values())
        memory = {int(x) for x in known.split(",") if x}
        assert (k,int(i)) not in raw
        raw[k,int(i)] = h,cells,visible,memory
    return raw


def read_branches(out,i,k,program,hashes):
    src = out/f"later-{i}.tsv"
    assert Path(str(src)+".verified").read_text().split() == [sha(src),sha(program),*hashes]
    groups = {}
    for t,name,slot,tick,*values in table(src):
        assert k==name
        j = int(slot)
        if t=="I":
            assert j not in groups
            current = j
            groups[j] = defaultdict(list)
        assert current==j
        groups[j][t].append(packet[t](int(tick), *(
            val if field in keep else int(val) for field,val in zip(layout[t].split(),values,strict=True))))
    return groups


def summarize(control, fixed, contracts, history, prior, earlier, out):
    active, _ = select(control, fixed, contracts, history)
    get, _, _ = replay(out,history,control,earlier,contracts)
    views = read_views(out)
    old = {}
    for i,arms in enumerate(schedule(prior,history,control,earlier,contracts)):
        if arms[0][0] in active:
            for r,p in zip(arms,responses(prior,i,arms),strict=True):
                old[r[0],r[1]] = r[6], p
    result = []
    tally = Counter()
    for i,(k,(a,b,_,score,info)) in enumerate(active.items()):
        start, seen, foes, memory = views[k,-1]
        slots = a,b
        original, variant = (get(k,j) for j in slots)
        root = original["I"][0]
        assert root.source == start
        req = [get(k,j)["F"][0].digest for j in slots if (k,j) not in old]
        paired = read_branches(out,i,k,prior/"window.exe",req)
        assert set(paired)=={j for j in slots if (k,j) not in old}
        observed = []
        post = []
        for j in slots:
            g = get(k,j)
            (e,) = g["F"]
            assert not e.rejected and e.applied==len(g["A"]) and all(t.ok for t in g["A"])
            assert g["I"][0].rng==root.rng
            h,cells,visible,held = views[k,j]
            assert h==e.digest
            if j in paired:
                p = paired[j]
            else:
                assert old[k,j][0]==h
                p = old[k,j][1]
                tally["reused"]+=1
            post.append(p)
            (stop,) = p["F"]
            assert p["I"][0].rng==e.rng and stop.why=="player"
            assert all(t.seat!=root.seat for t in p["B"])
            assert stop.count==len(p["A"]) and stop.episodes==len(p["B"])
            assert stop.reviews==len(p["N"]) and stop.paid==sum(t.nodes for t in p["N"])
            assert all(0<=t.nodes<=96 for t in p["N"])
            tally.update(orders=len(g["A"]),late=stop.count,decisions=stop.reviews,nodes=stop.paid)
            observed.append(dict(id=j, score=score[j], credit=info[j], paid=g["N"][0].nodes,
                primary=list(g["N"][0][8:11]), directives=[[t.sector,t.mission,t.target] for t in g["D"]],
                actual=[len(g["A"])]+[sum(getattr(t,f) for t in g["A"])
                                       for f in "own_loss other_loss side area cities gold ind food".split()],
                visible=[len(cells),len(cells-seen),len(seen-cells)],
                hostile=[len(visible),len(visible.keys()-foes.keys()),len(foes.keys()-visible.keys())],
                new_ids_not_remembered=len(visible.keys()-(memory|foes.keys())),
                goal_sight=[[d.target,int(d.target in seen),int(d.target in cells)] for d in g["D"]],
                goal_receipts=[[d.target,d.owner,d.holder,d.seen] for d in g["Z"]],
                arriving=[[r.uid,r.target,r.tile,int(r.tile==r.target)] for r in g["Y"]],
                later=[stop.count,stop.reviews,stop.paid],
                duels=[r for t in p["A"] if (r:=reply(root.seat,t))],
                money=[stop.gold,stop.ind,stop.food]))
        left,right=post
        lh,rh=views[k,a],views[k,b]
        item=dict(key=k,nation=root.nation,turn=root.round,branches=observed,
                  same_action=[command(t) for t in original["A"]]==[command(t) for t in variant["A"]],
                  same_receipt=[t[2:] for t in original["A"]]==[t[2:] for t in variant["A"]],
                  cells_delta=[len(lh[1]-rh[1]),len(rh[1]-lh[1])],
                  same_foes=lh[2]==rh[2], same_hostile_ids=lh[2].keys()==rh[2].keys(),
                  same_memory=lh[3]==rh[3],
                  same_rng=original["F"][0].rng==variant["F"][0].rng,
                  other_changes=affected(left,right,"A",lambda t:(t.turn,command(t))),
                  other_lead=affected(left,right,"N",lambda t:t[1:6]),
                  same_last_rng=left["E"][0].rng==right["E"][0].rng,
                  same_last_save=left["F"][0].digest==right["F"][0].digest)
        result.append(item)
    return dict(examples=result,counts=tally)


if __name__=="__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    args=list(map(Path,sys.argv[1:]))
    data=summarize(*args)
    with (args[-1]/"sight156.json").open("x",encoding="utf8",newline="\n")as out:
        json.dump(data,out,sort_keys=True,indent=2)
        out.write("\n")
    print(data["counts"])
