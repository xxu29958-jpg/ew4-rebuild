"""Cross-check shared conditional values against archived root decisions."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import json
import sys
import subprocess
from hashlib import sha256
from run145 import load, check_control, table
from compare150 import layers, read_roots
from audit145 import check_arm

if not __debug__:
    raise RuntimeError("use assertions")


def reference(b, fixed, roots):
    inputs, ref = check_control(b)
    old = load(b, "96", list(ref), ref, 96, 0)
    changed = [r[0] for r in table(fixed / "96/trace.tsv")[1:]]
    new = load(fixed, "96", changed, ref, 96, 0)
    old.update(new)
    active = {k:x for k,x in old.items() if x.candidates}
    check_arm(active)
    contracts = read_roots(active, roots)
    index = {k:path for k,h,path in inputs if k in active and h == active[k].brief[1]}
    assert set(index) == set(active)
    return active, contracts, index


def setup(x, contracts):
    common = x.summary[3].startswith("staged_")
    ranking, pool, paths = {}, {}, {}
    for i,(objective, plan) in contracts.items():
        r = x.candidates[i]
        assert r[3] == "1"
        if common:
            lead, rows, surge = plan
            # The native semantic key sorts the directives before the optional
            # intent and lead. Recreate the exact priority on an integer draw.
            ranking[i] = (-int(r[10]) - objective.adjustment, -int(r[10]), rows, surge, lead)
        if r[18] in x.eligible:
            pool[i] = int(r[14])
        paths[i] = layers(plan)
    assert len(pool) == int(x.summary[5]) and pool[int(x.summary[6])] == max(pool.values())
    return common, min(ranking,key=ranking.get) if common else -1, pool, paths


def levels(pool, paths, slot):
    left = paths[slot]
    for depth in range(len(left)+1):
        same = {i: v for i,v in pool.items() if paths[i][:depth] == left[:depth]}
        value = max(same.values(), default=None)
        yield value, len(same), [i for i,n in same.items() if n==value]


def classify(active, roots):
    families = defaultdict(list)
    for k, x in active.items():
        common, early, pool, paths = setup(x,roots[k])
        chosen = int(x.summary[6])
        if not common:
            families["tree"].append(k)
            continue
        z = list(levels(pool,paths,early))
        families["matched"].append(k)
        if early != chosen:
            families["different"].append(k)
        if early not in pool:
            families["cut"].append(k)
        elif pool[early] < pool[chosen]:
            families["rank_flip"].append(k)
        elif early != chosen:
            families["tied"].append(k)
        for n, (a,b1) in enumerate(zip(z,z[1:]),1):
            if a[0] is not None and b1[0] is None:
                families["missing"+str(n)].append(k)
            if a[0] is not None and b1[0] is not None and a[0]>b1[0]:
                families["cost"+str(n)].append(k)
    return families


def sample(active, roots):
    f = classify(active,roots)
    targeted = {"r66_4","cycle2step405","r31_0","g0027-2-176143643_9"}
    # One per structural change, every case whose leading offer never
    # reached final comparison and every admitted research proposal.
    targeted.update(tags[0] for _,tags in f.items())
    targeted.update(f["cut"])
    targeted.update(k for k,x in active.items() if x.summary[8]=="1")
    return sorted(targeted)


def digest(p):
    return sha256(Path(p).read_bytes()).hexdigest()


def observe(q,exe,assets,active,contracts,index,relay,archive,networks):
    dest = q / "live"
    dest.mkdir()
    chosen = sample(active,contracts)
    request = "".join("\t".join([k,active[k].brief[1],index[k]])+"\n" for k in chosen)
    with (dest / "live.tsv").open("xb") as trace, (dest / "memory.log").open("xb") as log:
        subprocess.run([exe,assets,dest],input=request.encode(),stdout=trace,stderr=log,
                       check=True, timeout=180)
    dispatch(q,exe,relay,archive,networks,chosen)


def dispatch(q,exe,relay,archive,networks,chosen):
    dest = q / "live"
    with (archive / "results.tsv").open(encoding="ascii") as src:
        manifest, = csv.DictReader(src,delimiter="\t")
    spec = " ".join(manifest[x] for x in "network seed first left right".split()) + "\n"
    with (dest / "relay.tsv").open("xb") as out:
        subprocess.run([relay, "values", networks,archive,manifest["source"]],input=spec.encode(),
                       stdout=out,timeout=60,check=True)
    with (dest/"identity.json").open("x",encoding="ascii") as out:
        json.dump({t.name:digest(t) for t in [exe, relay, *dest.glob("*.tsv")]},out,sort_keys=True)
    print(len(chosen), 'and', manifest["steps"])


def dicts(file):
    with file.open(encoding="utf8") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def verify(entries, pool, paths, early, common, winner, total, counts, meta):
    assert len(entries)>0
    groups=defaultdict(list)
    for r in entries:
        assert all(r[k] == v for k,v in meta.items()),(meta,r)
        i=int(r["slot"])
        assert int(r["legal"]) == (i in paths)
        assert int(r["finalist"]) == (i in pool)
        assert r["basis"] == ("shared" if common else "individual")
        assert int(r["screen_leader"]) == early
        assert int(r["winner"]) == winner and int(r["nodes"]) <= 96
        groups[i].append(r)
    assert set(groups) == set(range(total))
    assert pool[winner]==max(pool.values())
    counts["decisions"]+=1
    counts["nodes"]+=int(entries[0]["nodes"])
    counts["staged"]+=common
    counts["slots"]+=len(groups)
    counts["selected"]+=len(pool)
    for i,observed in groups.items():
        if not common or i not in paths:
            r, = observed
            assert r["level"]=="-1" and not r["value"] and not r["cost"]
            assert r["support"]==r["ties"]=="0" and r["witness"]=="-1"
            counts["unmatched"]+=1
            continue
        before=None
        for n, ((value,size,best),r) in enumerate(zip(levels(pool,paths,i), observed, strict=True)):
            assert int(r["level"])==n and int(r["support"])==size and int(r["ties"])==len(best)
            counts["levels"]+=1
            if value is None:
                assert not r["value"] and not r["cost"] and r["witness"]=="-1"
                counts["unknown"]+=1
            else:
                assert int(r["value"])==value and int(r["witness"]) in best
                if n:
                    assert int(r["cost"]) == before-value >= 0
                    counts["positive"]+=before>value
                else:
                    assert r["cost"]=="" and int(r["witness"])==winner
            before=value
        if i in pool:
            counts["completed"]+=1
            assert sum(int(r["cost"]) for r in observed[1:]) == pool[winner]-pool[i]


def audit(q, exe, active, roots, relay, archive):
    dest = q / "live"
    identity=json.loads((dest/"identity.json").read_text(encoding="ascii"))
    assert identity=={t.name:digest(t) for t in [exe, relay, *dest.glob("*.tsv")]}
    trace=table(dest/"live.tsv")[1:]
    chosen=sample(active,roots)
    assert [r[0] for r in trace]==chosen
    stats=Counter()
    def project(key):
        x=active[key]
        c,e,p,h=setup(x,roots[key])
        vals=[v for v,n,z in levels(p,h,e)] if c else []
        return dict(case=key,reference=e,winner=int(x.summary[6]),curve=vals,
                    values=p,mode=x.summary[3],paid=int(x.brief[14]))
    for row in trace:
        k=row[0]
        x=active[k]
        assert row[:28]==x.brief[:28] and row[22] in ("-1","1")
        stats["applied"]+=int(row[22]=="1")
        shared, early, pool, paths=setup(x,roots[k])
        verify(dicts(dest/(k+".tsv")),pool,paths,early,shared,int(row[19]),len(x.candidates),stats,
               dict(view=x.summary[1],turn=row[5],seat=row[6],mode=x.summary[3],
                    nodes=row[14],draws=row[18]))
    other=Counter()
    actions=dicts(archive/"actions.tsv")
    rows=dicts(archive/"roots.tsv")
    view=dicts(dest/"relay.tsv")
    assert set(r["turn"] for r in view)=={r["turn"] for r in actions}
    for a in actions:
        seen=[r for r in view if r["turn"]==a["turn"]]
        shared=a["mode"]=="staged_shared_panel_ply4"
        opts=[r for r in rows if r["turn"]==a["turn"]]
        paths,pool,rank={},{},{}
        for r in opts:
            if not int(r["feasible"]):
                continue
            i=int(r["offer"])
            jobs=tuple(map(int,r["loads"].split(",")))
            paths[i]=(sum(job>=0 for job in jobs), tuple(sorted(jobs)),jobs)
            rank[i]=(-int(r["base"]), jobs)
            if (r["stage"]=="3" if shared else r["effective"]!="0"):
                pool[i]=int(r["total"])
        early=min(rank,key=rank.get) if shared else -1
        verify(seen,pool,paths,early,shared,int(a["winner"]),len(opts),other,
               dict(view=a["view"],turn=a["turn"],seat=a["side"],mode=a["mode"],
                    nodes=a["nodes"],draws=a["draws"]))
    families=classify(active,roots)
    return dict(ew4=stats,relay=other,checked=chosen,screen={t:len(v) for t,v in families.items()},
                changes=[project(k) for k in families["different"]])


if __name__=="__main__":
    mode=sys.argv[1]
    b, fixed, roots_file, q, exe, assets, relay, archive, networks, result=map(Path,sys.argv[2:])
    active, roots, index=reference(b,fixed,roots_file)
    if mode=="observe":
        observe(q,exe,assets,active,roots,index,relay,archive,networks)
    else:
        assert mode=="check"
        report=audit(q,exe,active,roots,relay,archive)
        with result.open("x",encoding="utf8",newline="\n") as out:
            json.dump(report,out,sort_keys=True,indent=2)
            out.write("\n")
        print(report['ew4'],report['relay'],report['screen'])
