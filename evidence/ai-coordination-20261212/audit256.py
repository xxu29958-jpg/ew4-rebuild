"""Reconcile national reviews, opportunities, local plans and settled commands from 254."""
import csv
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Enable checks")


def fingerprint(p):
    return sha256(p.read_bytes()).hexdigest()


KEYS={
    "R":"tick round actor info nodes size chosen",
    "A":"tick slot feasible nodes visits horizon stage base mean tail switch total support",
    "S":"tick sector part primary player objective attack home own foe seen supply",
    "F":"tick cities supply enemy origin goal delay unit source dest eta vs kind",
    "M":"tick actor count",
    "P":"tick actor winner via anchor lead directive sector mission site issued reviewed valid source unit kind via_tile target card fronts near routine listed conditional",
    "T":"tick actor anchor lead sector site mission inside assigned outcome tier source unit moves weight",
    "G":"tick actor order slot source unit kind landing target conditional capture choices",
    "O":"tick actor ran routine anchor pivotal active quiet own enemies cells eval replay reused reuse_deep second third baseline first delta gain total initial final selected source picks deferred",
    "C":"tick round actor recorded unit gold ind food paid built ate",
    "K":"tick actor label points"
}
UNIQUE=set("RFMPTOC")


class Entry(dict):
    __getattr__=dict.__getitem__


def auto(s):
    try:
        return int(s)
    except ValueError:
        return s


def money(v):
    return v.gold,v.ind,v.food


def parse(t):
    code=t[0]
    if code in "DBH":
        head="tick actor sector mission site level gold ind food issued reviewed officer".split()
        e=Entry(zip(head,map(int,t[1:13]),strict=True))
        e.units=tuple(int(v)for v in t[13:] if v[:1]!="d")
        e.left={int(v[1:].split("@")[0]):int(v.split("@")[1]) for v in t[13:] if v[:1]=="d"}
        return e
    return Entry(zip(KEYS[code].split(),map(auto,t[1:]),strict=True))


Entry.__setattr__=Entry.__setitem__


def tab(folder,name):
    with (folder/(name+".tsv")).open(encoding="utf8") as stream:
        for v in csv.DictReader(stream,delimiter="\t"):
            yield Entry((k,auto(z))for k,z in v.items())


def load(root,path):
    proof=json.loads(Path(str(path)+".bill").read_text())
    assert proof["sha"]==fingerprint(path) and not proof["code"] and not proof["stderr"]
    events={k:{} if k in UNIQUE else defaultdict(list) for k in KEYS.keys()|set("DBH")}
    for line in path.read_text().splitlines():
        v=line.split()
        k=v[0]
        if k=="L":
            continue
        if k=="Replayed":
            nsteps=int(v[1])
            assert line.endswith("complete state and battle, platform and strategy random states match")
            continue
        e=parse(v)
        if k in UNIQUE:
            assert e.tick not in events[k]
            events[k][e.tick]=e
        else:
            events[k][e.tick].append(e)
    folder=root/"pairs"/path.stem
    actions={v.step:v for v in tab(folder,"commands")}
    assert actions.keys()=={i for i,v in events["C"].items() if v.recorded}
    assert int((folder/"steps.txt").read_text())==nsteps
    for i,c in actions.items():
        receipt=events["C"][i]
        assert (c.seat,c["round"])==(receipt.actor,receipt["round"])
        c.unit=receipt.unit
    return Entry(events=events,path=path,folder=folder,commands=actions,steps=nsteps)


def span(v):
    if not v.valid or (v.kind==65568 and v.via_tile==v.source): return 0
    return 2 if v.kind in (65600,65616) else 1


def plan_key(p):
    if p.kind==65568: return (p.unit,p.source,2*int(p.via_tile!=p.source),p.via_tile,-1)
    if p.kind==65584: return (p.unit,p.source,1,p.source,p.via_tile)
    return (p.unit,p.source,3 if p.kind==65600 else 4,p.via_tile,p.target)


def gene_key(g):
    return (g.unit,g.source,g.kind,g.landing,g.target)


def sig(v):
    return v.sector,v.mission,v.site


def terms(v):
    return sig(v)+(money(v),v.level,v.units,v.issued,v.reviewed,v.officer)


def book(rows):
    b={v.sector:v for v in rows}
    assert len(b)==len(rows)
    return b


def roles(b):
    z={u:d for d in b.values() for u in d.units}
    assert len(z)==sum(len(d.units) for d in b.values()) and 0 not in z
    return z


def charge(n,r,offers):
    assert len(offers)==r.size==len({v.slot for v in offers})
    assert sum(v.nodes for v in offers)==r.nodes<=96
    assert any(v.slot==r.chosen and v.feasible for v in offers)
    n["reviews"]+=1
    n["nodes"]+=r.nodes
    n["offers"]+=r.size
    for v in offers:
        assert bool(v.nodes)==bool(v.visits)==bool(v.support)==bool(v.feasible)
        prefix="chosen" if v.slot==r.chosen else ("other" if v.feasible else "filtered")
        n[prefix]+=1
        n[prefix+"_nodes"]+=v.nodes
        n[prefix+"_visits"]+=v.visits
        n[prefix+"_support"]+=v.support
        if v.feasible:
            n[prefix+"_single"]+=v.support==1


def orders(n,prior,rows,applied,fronts):
    # B at national_review is AFTER commit. M/H is the post-step book, D the proposal.
    selected=book(rows)
    assert selected.keys()==applied.keys()
    n["directives"]+=len(rows)
    n["bindings"]+=len(roles(applied))
    n["line_rows"]+=len(fronts)
    n["other_lines"]+=sum(v.part!=v.primary for v in fronts)
    n["multi_sector"]+=len({v.sector for v in fronts if v.part!=v.primary})
    for d in rows:
        out=applied[d.sector]
        assert terms(d)==terms(out)
        assert d.left.items()<=out.left.items() and out.left.keys()<=set(d.units)
        n["inserted_history"]+=len(out.left)-len(d.left)
        n["changed_history"]+=out.left!=d.left
        n["floor"]+=int(any(money(d)))
        n["with_binding"]+=bool(d.units)
        n["with_lead"]+=d.officer>=0
        line=[v for v in fronts if d.sector==v.sector]
        primary=any(d.site in (v.attack,v.home) and v.part==v.primary for v in line)
        secondary=any(d.site in (v.attack,v.home) and v.part!=v.primary for v in line)
        if len(line)>1:
            n["multi_order"]+=1
            n["multi_"+("both" if primary and secondary else "primary" if primary else
                         "secondary" if secondary else "other")]+=1
    if prior is None:
        n["first"]+=1
        return
    old=roles(prior)
    new=roles(applied)
    for u,d in old.items():
        n["prior_roles"]+=1
        carried=u in new and sig(new[u])==sig(d)
        n["kept" if carried else "redirected" if u in new else "left_list"]+=1
        if u in d.left:
            n["prior_started"]+=1
            n["kept_started" if carried else "redirected_started" if u in new else "left_started"]+=1
        if carried and u in d.left:
            assert new[u].left.get(u)==d.left[u]
    n["new"]+=len(new.keys()-old.keys())
    for d in applied.values():
        if d.sector in prior and sig(prior[d.sector])==sig(d):
            old=prior[d.sector]
            restored={u:s for u,s in old.left.items() if u in d.units}
            # Bindings can also be in the proposal. Preserve the original starting cell.
            assert restored==d.left,(d,old)


def command(p,c,part):
    kind={65552:4,65568:1,65584:3,65600:1,65616:1,65680:13,65696:15,65712:17}[p.kind]
    src,dst=p.source,p.via_tile
    if part:
        kind=3 if p.kind==65600 else 4
        src,dst=p.via_tile,p.target
    assert (p.actor,kind,p.unit,src,dst,p.card)==(c.seat,c.kind,c.unit,c.source,c.target,c.card),(p,c)
    assert c.delegated==1


def classify(n,g,next_plan,root):
    label="missing" if next_plan is None else ("same" if gene_key(g)==plan_key(next_plan) else "different")
    kind="wait" if not g.kind else "conditional" if g.conditional else "active"
    n[root+"_"+kind+"_"+label]+=1
    if label=="different":
        if not span(next_plan):
            n[root+"_"+kind+"_toWait"]+=1
        elif next_plan.source!=g.source:
            n[root+"_"+kind+"_shift"]+=1
        elif next_plan.via_tile==g.landing and g.kind in (2,3):
            n[root+"_"+kind+"_sameLanding"]+=1
    return label


def reconcile(t):
    R,A,D,M,B,H,P,T,O,G,C,K,F,S=map(t.events.get,"RADMBHPTOGCKFS")
    commands=t.commands
    assert R.keys()==F.keys()<=P.keys() and R.keys()<=M.keys()
    assert T.keys()==O.keys()<=P.keys()
    assert {i for i,o in O.items() if o.ran}==set(G)
    assert set(K.keys())<=P.keys()
    counts=defaultdict(Counter)
    indices=defaultdict(list)
    active={}
    live={}
    issued=set()
    for i in sorted(R.keys()|M.keys()|P.keys()):
        if i in R:
            r=R[i]
            actor=r.actor
            charge(counts["national"],r,A[i])
            b=book(B[i])
            orders(counts["handoff"],live.get(actor),D[i],b,S[i])
            live[actor]=b
            active[actor]=i
        if i in M:
            z=M[i].actor
            old=live[z]
            after=book(H[i])
            assert M[i].count==len(after)
            if i not in R and i not in commands:
                # Ending a turn starts the following country, including its diplomacy.
                assert i in P and not P[i].valid and after.keys()<old.keys()
                assert all(terms(old[k])==terms(d) and old[k].left==d.left for k,d in after.items())
                counts["handoff"]["lost_at_boundary"]+=len(old)-len(after)
                old=after
            assert {k:terms(d)for k,d in old.items()}=={k:terms(d)for k,d in after.items()}
            before={(k,u,s) for k,d in old.items() for u,s in d.left.items()}
            now={(k,u,s) for k,d in after.items() for u,s in d.left.items()}
            if i not in commands:
                assert now==before and (i not in R or M[i].actor==R[i].actor)
            else:
                c=commands[i]
                assert c.kind==1 and c.seat==z
                d=roles(old)[c.unit]
                assert now-before=={(d.sector,c.unit,c.source)} and before<=now
                counts["handoff"]["recorded_departures"]+=1
            live[z]=after
        if i not in P: continue
        p=P[i]
        k=active[p.actor]
        b=live[p.actor]
        indices[k].append(i)
        n=counts["settlement"]
        n["opportunities"]+=1
        n[p.via]+=1
        n[p.winner]+=1
        if p.via!="none":
            d=b[p.sector]
            assert sig(d)==sig(p)
            if p.directive:
                assert (p.issued,p.reviewed)==(d.issued,d.reviewed)
            else:
                n["front_age_diff"]+=int((p.issued,p.reviewed)!=(d.issued,d.reviewed))
        if not p.valid:
            n["end"]+=1
        elif not span(p):
            n["wait"]+=1
        for part in range(span(p)):
            j=i+1+2*part
            assert j not in issued and commands[j]["round"]==R[k]["round"]
            issued.add(j)
            command(p,commands[j],part)
            n["follow" if part else "first"]+=1
            if part: n["follow_"+str(commands[j].kind)]+=1
        if i in T:
            d=T[i]
            assert (d.actor,d.anchor,d.lead,sig(d))==(p.actor,p.anchor,p.lead,sig(p))
            assert bool(d.assigned)==(p.lead in b[p.sector].units)
            counts["local"][d.outcome]+=1
            counts["local"]["target_inside"]+=d.inside
            counts["local"]["reserve"]+=d.assigned
        assert p.lead==p.unit or i in G or p.via=="none"
        for v in K.get(i,()):
            if v.label=="g_numerator":
                counts["operators"]["nonzero_G"]+=int(v.points!=0)
            counts["operators"][v.label]+=1
    assert issued=={i for i,c in commands.items()if c.delegated}
    assert all(isinstance(c.kind,int)==bool(c.delegated)for c in commands.values())
    counts["settlement"]["advisor"]=len(commands)-len(issued)
    for i,c in C.items():
        n=counts["balances"]
        kind=str(commands[i].kind) if i in commands else "other"
        if not c.recorded: assert i in P and not P[i].valid
        n[kind+"_count"]+=1
        for a,v in zip(("gold","industry","food"),(c.paid-c.gold,c.built-c.ind,c.ate-c.food)):
            if v: n[kind+"_"+a]+=v

    for k,steps in indices.items():
        assert steps[0]==k and not P[steps[-1]].valid and all(P[i].valid for i in steps[:-1])
        r=R[k]
        b=book(B[k])
        roster=roles(b)
        lines={p.sector for i in steps if (p:=P[i]).directive}
        used=defaultdict(list)
        for i in steps:
            p=P[i]
            if p.valid and p.via!="none": used[p.unit].append(p)
        n=counts["handoff"]
        n["read_sectors"]+=len(lines)
        n["not_observed"]+=len(b)-len(lines)
        for u,d in roster.items():
            plans=used[u]
            n["reserve_planned"]+=bool(plans)
            if plans:
                n["reserve_observed"]+=any(sig(p)==sig(d) for p in plans)
                n["reserve_changed"]+=any(sig(p)!=sig(d) for p in plans)
                n["reserve_active"]+=any(span(p) for p in plans)
                n["reserve_from"]+=int(plans[0].source==d.site)
                n["reserve_moved"]+=any(p.kind in (65568,65600,65616) and span(p) for p in plans)
                n["reserve_landed"]+=any(p.kind in (65568,65600,65616) and span(p)
                                          and p.via_tile==d.site for p in plans)
                n["reserve_attacked"]+=any((p.kind==65584 and p.via_tile==d.site)
                                            or (p.kind==65600 and p.target==d.site) for p in plans)
        f=F[k]
        n=counts["scenarios"]
        n[f.kind]+=1
        n[f.vs]+=1
        if f.unit and f.source!=f.dest:
            plans=used[f.unit]
            n["claims"]+=1
            n["called"]+=bool(plans)
            n["in_roster"]+=f.unit in roster
            n["to_order"]+=any(v.site==f.dest for v in b.values())
            n["in_order"]+=f.unit in roster and roster[f.unit].site==f.dest
            n["active"]+=any(span(v) for v in plans)
            n["hit"]+=any(span(v) and f.dest in (v.target,v.via_tile) for v in plans)
            n["changed_start"]+=int(bool(plans) and plans[0].source!=f.source)
            n["one"]+=f.eta==1
        # Every decision mentions a unit at most once. Only link to that actor's
        # next tactical decision within this review. No matching against a later success.
        following={}
        mentioned=set()
        for i in reversed(steps):
            p=P[i]
            if i in G:
                observe(counts,roster,G[i],O[i],T[i],p,following,mentioned)
            if p.valid and p.via!="none":
                following[p.unit]=p
                mentioned.discard(p.unit)
    return {k:dict(v)for k,v in counts.items()}


def observe(counts,roster,genes,o,d,p,following,mentioned):
    assert p.winner=="oep_tactics" and o.ran and len(genes)==o.own<=8
    assert p.source==o.source==d.source and p.unit==d.unit
    assert sum(g.kind!=0 for g in genes)==o.picks==d.moves
    assert len({g.unit for g in genes})==o.own and all(g.unit for g in genes)
    assert sorted(g.slot for g in genes)==list(range(o.own))
    assert [g.order for g in genes]==list(range(o.own))
    assert o.replay>=o.deferred>=0
    n=counts["cost"]
    for key in ["eval","replay","reused","reuse_deep","second","third","deferred"]:
        n[key]+=o[key]
        n["calls_"+key]+=int(o[key]>0)
        n["max_"+key]=max(n["max_"+key],o[key])
    n["calls"]+=1
    n["earlier_better"]+=o.initial>o.final
    n["late_better"]+=o.selected>max(o.initial,o.final)
    assert o.selected>=max(o.initial,o.final)
    n["delta_nonzero"]+=bool(o.delta)
    n["gain_nonzero"]+=bool(o.gain)
    n["baseline_worse"]+=o.total>o.baseline
    n["baseline_better"]+=o.total<o.baseline
    n=counts["genomes"]
    opener=next(j for j,g in enumerate(genes) if gene_key(g)==plan_key(p))
    assert not genes[opener].conditional
    assert all(not v.kind or v.conditional for v in genes[:opener])
    assert bool(o.picks)==bool(span(p)) or (not span(p) and all(g.conditional or not g.kind for g in genes))
    assert genes[opener].choices==p.listed
    n["slots"]+=len(genes)
    n["moves"]+=o.picks
    n["open"]+=bool(span(p))
    n["hold"]+=not span(p)
    n["hold_blocked"]+=bool(o.picks) and not span(p)
    n["peer"]+=p.unit!=p.lead
    n["other_binding"]+=int(p.unit in roster and sig(roster[p.unit])!=sig(p))
    n["swap_role"]+=int((p.unit in roster)!=(p.lead in roster))
    n["skip"]+=bool(span(p)) and any(v.kind for v in genes[:opener])
    n["cluster_site"]+=d.inside
    all_match=True
    for j,g in enumerate(genes):
        if j==opener: continue
        later=following.get(g.unit)
        result=classify(counts["mentions"],g,later,"any")
        if g.choices==1:
            classify(counts["forced"],g,later,"forced")
        if g.unit not in mentioned:
            classify(counts["last"],g,later,"last")
            if g.choices==1:
                assert not g.kind
                classify(counts["only"],g,later,"only")
            mentioned.add(g.unit)
        if g.kind and j<opener:
            n["skipped_"+result]+=1
        if g.kind and result!="same":
            all_match=False
    if o.picks>1:
        n["multi"]+=1
        n["all_match"]+=all_match


def main(folder,record):
    path=Path(folder).resolve()
    data=json.loads(Path(record).read_text("utf8"))
    offers={a["playback"]["info"]["sha"]:a for case in data["games"]["cases"]
            for a in case["arms"] if a["playback"]}
    assert len(offers)==5
    samples={}
    for item in sorted((path/"readback").glob("*.tsv")):
        a=offers.pop(fingerprint(item))
        t=load(path,item)
        assert t.steps==a["steps"] and len(t.commands)==a["commands"]
        b=reconcile(t)
        assert b["national"]["nodes"]==a["playback"]["nodes"]
        samples[item.stem]=dict(steps=t.steps,proof=fingerprint(item),commands=fingerprint(t.folder/"commands.tsv"),**b)
    assert not offers
    return samples


if __name__=="__main__":
    print(json.dumps(main(sys.argv[1],Path(__file__).with_name("rights254.json")),indent=1,sort_keys=True))
