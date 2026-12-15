"""Audit two paid decisions per input. Keep valuation and actual play separate."""
from collections import Counter
from pathlib import Path
import json
import subprocess
import sys

def prepare():
    if not __debug__:
        raise RuntimeError("checks required")
    if __name__ == "__main__":
        root = Path(sys.argv.pop(1)).resolve()
        sys.path[:0] = [str(Path(__file__).resolve().parent), str(root), str(root.parents[1] / "tools")]


prepare()
from against153 import setup
from compare150 import layers
from strategy_lab.continuation import WorldSet, Estimate
from run164 import obtain
from window164 import cases
from results152 import reduce, command
from state147 import sha


def panel(x, contracts):
    common, _, pool, _ = setup(x, contracts)
    assert common
    for i, value in pool.items():
        r = x.candidates[i]
        n = int(r[21])
        assert n == int(x.summary[4]) and int(r[8]) == 3
        samples = [(int(t[3]),int(t[8])) for t in x.events
                   if t[0] == "E" and t[1] == "4" and int(t[2]) == i and t[9] == "1"][:n]
        ws = WorldSet((x.brief[0], x.brief[1]), (x.summary[1], x.brief[6]),
                      (4, x.summary[3], x.brief[4]), tuple(range(n)))
        Estimate.evaluate(ws, contracts[i][0], samples, recorded=value)
    return pool


def compare(a, b, contracts):
    if not a.summary[3].startswith("staged_"):
        return dict(kind="tree")
    if a.summary[3:5] != b.summary[3:5]:
        return dict(kind="distinct_draws")
    assert a.pool == b.pool and a.summary[1] == b.summary[1] and a.brief[:13] == b.brief[:13]
    assert all(r[13] == s[13] for r,s in zip(a.candidates,b.candidates,strict=True))
    p = panel(a, contracts)
    z = panel(b, contracts)
    i, j = int(a.summary[6]), int(b.summary[6])
    # An absent candidate has no score on this panel. Its contribution,
    # when it enters, references the previous parent directly.
    value, after = p[i], z[j]
    contribution = {k: (z[k]-p[k])-(value-p[k]) if k in p else z[k]-value for k in z}
    assert after-value == max(contribution.values())
    result = dict(kind="same" if i in z and j in p else "composition",
                  old=p,new=z,change=after-value,
                  new_offer=j not in p,removed=i not in z)
    if result["kind"] == "same":
        result["cost"] = p[i]-p[j]
        result["gain"] = z[j]-p[j]
        result["margin"] = z[j]-z[i]
        result["strict"] = int(p[i] > p[j] and z[j] > z[i])
    return result


def propagate(q, compared, active, roots):
    payload, expected, ledger = [], [], {}
    for k,t in compared.items():
        if "old" not in t:
            continue
        x = active[k]
        name = x.brief[1]
        i = int(x.summary[6])
        path = {j:layers(plan) for j,(_,plan) in roots[k].items()}
        codes = [{} for _ in path[i]]
        payload.append(name+" "+str(i))
        p,z = t["old"],t["new"]
        for side in (p,z):
            payload.append(str(len(side)))
            for j,value in side.items():
                ids = [d.setdefault(attr,len(d)) for attr,d in zip(path[j],codes,strict=True)]
                payload.append(" ".join(map(str, (j,value,*ids))))
        result = ledger[k] = []
        for d in range(len(codes)):
            parent = max(z.values()) - max(p.values())
            qa = {j:a for j,a in p.items() if path[j][d] == path[i][d]}
            qb = {j:b for j,b in z.items() if path[j][d] == path[i][d]}
            row = [name,d,parent]
            row += [max(p.values()) - max(qa.values()), max(qb.values()) - max(qa.values())] if qa else ["new"]
            expected.append("\t".join(map(str,row)))
            result.append(row[2:])
            if not qa:
                break
            p,z = qa,qb
    wire = "\n".join(payload)+"\n"
    native = subprocess.run([q / "match164.exe"],input=wire,stdout=subprocess.PIPE,
                            timeout=15,check=True,text=True)
    assert expected == native.stdout.splitlines()
    return ledger, dict(inputs=len(ledger), levels=len(expected),
                        entrants=sum(z[-1][-1]=="new" for z in ledger.values()))


def projection(before, after):
    names = ("key", "id", "sector")
    def index(rows):
        ix = {tuple(getattr(x,n) for n in names):x for x in rows}
        assert len(ix) == len(rows)
        return ix
    p, z = index(before), index(after)
    assert p.keys() == z.keys()
    pairs = [(p[k],z[k]) for k in p]
    for a,b in pairs:
        assert a[:3] == b[:3] and a.id == b.id and a[6:32] == b[6:32] and a[34:39] == b[34:39]
        assert b.keep == b.limited and b.score == b.clipped
    absent = [(a,b) for a,b in pairs if a.own_after and not b.own_after]
    exposed = [(a,b) for a,b in absent if a.danger and a.city >= 0 and a.prior_foe > 0 and not a.prior_allies]
    assert exposed and all(b.keep <= 0.080001 for a,b in exposed)
    examples = [dict(key=a.key,round=a.round,seat=a.country,sector=a.sector,city=a.city,
                     slot=a.id,winner=[a.winner,b.winner],floor=[a.money,a.industry],account=[a.funds,a.ind],
                     own=[a.own_after,b.own_after],hold=[a.keep,b.keep],score=[a.score,b.score])
                for a,b in exposed if a.id == a.winner]
    return dict(orders=len(p), empty=len(absent), threatened=len(exposed), examples=examples,
                different={n:sum(getattr(a,n)!=getattr(b,n) for a,b in pairs)
                           for n in ("own_after","foe_after","keep","held","capture","captured")},
                scored=len({(x.key,x.id) for x in after}),
                change=len({(a.key,a.id) for a,b in pairs if a.score != b.score}))

def metrics(g):
    return [len(g["A"])] + [sum(getattr(a,f) for a in g["A"])
                           for f in "own_loss other_loss side area cities gold ind food".split()]


def counts(base, arm):
    return dict(nodes=sum(int(x.brief[14]) for x in arm.values()),
                peak=max(int(x.brief[14]) for x in arm.values()),
                shift=sum(x.chosen!=base[k].chosen for k,x in arm.items()),
                stages=sum(x.brief[14:19]!=base[k].brief[14:19] for k,x in arm.items()),
                allocation=sum([r[5:9] for r in x.candidates]!=[r[5:9] for r in base[k].candidates]
                               for k,x in arm.items()),
                nominees=sum(x.eligible!=base[k].eligible for k,x in arm.items()),
                settled=sum(x.brief[27]!=base[k].brief[27] for k,x in arm.items()),
                accepted=sum(x.brief[22]=="1" for x in arm.values()),
                commands=sum(x.brief[21]!=base[k].brief[21] for k,x in arm.items()),
                rng=sum(x.brief[23:26]!=base[k].brief[23:26] for k,x in arm.items()))


def render(b,original,rootfile,q,earlier):
    data,cash,thin,controls,prior,post,roots = obtain(b,original,rootfile,q)
    old,new = data["base"],data["both"]
    delta = {k for k in new if old[k].chosen != new[k].chosen}
    n = Counter("".join(str(int(data[label][k].chosen!=a.chosen)) for label in ("cash","force","both"))
                for k,a in old.items())
    assert all((a.brief[26:28]!=new[k].brief[26:28]) == (k in delta) for k,a in old.items())
    cmp = {k:compare(old[k],new[k],roots[k]) for k in old}
    ledger, proof = propagate(q,cmp,new,roots)
    summary = dict(total=len(old), money=len(cash), thin=len(thin), both=len(cash&thin),
                   control=sorted(controls), shifts=n, arms={k:counts(old,a) for k,a in data.items()},
                   projected=projection([r for r in prior if r.key in old],post),
                   classes=Counter(t["kind"] for t in cmp.values()),
                   changes=Counter(cmp[k]["kind"] for k in delta),
                   strict=sum(cmp[k].get("strict",0) for k in delta), checked=proof)
    groups, totals = {},Counter()
    for rows,pair,replies in cases(b,q,earlier):
        key = rows[0][0]
        assert key in delta and key not in groups
        rec = reduce(rows,pair,replies)
        one,two = rec["branches"]
        actions = [[command(a) for a in g["A"]] for g in pair]
        leads = [(g["N"][0].front,g["N"][0].mission,g["N"][0].target) for g in pair]
        for side,g,batch in zip(rec["branches"],pair,replies,strict=True):
            side["first"] = metrics(g)
            side["actual"] = [command(a) for a in g["A"]]
            side["primary"] = [g["N"][0].front, g["N"][0].mission, g["N"][0].target]
            side["directives"] = [list(d[2:13]) for d in g["D"]]
            side["reserves"] = [[r.uid,r.home,r.sector,r.target,r.eta] for r in g["R"]]
            side["arrivals"] = [[r.uid,r.target,r.tile] for r in g["Y"]]
            totals.update(own_orders=len(g["A"]), later=len(batch["A"]),
                          reviews=len(batch["N"]), paid=batch["F"][0].paid)
        totals.update(inputs=1, lead=leads[0]!=leads[1], acting=actions[0]!=actions[1],
                      only_orders=two["state"][0][1], same_board=two["state"][0][3],
                      rng_start=1-two["state"][0][4], rng_stop=1-two["state"][1][4],
                      later_acts=bool(two["changed_orders"]), later_goals=bool(two["changed_leads"]),
                      direct=bool(one["duels"] or two["duels"]), different=one["duels"]!=two["duels"],
                      host=one["stop"][8]!=two["stop"][8], occupant=one["stop"][9]!=two["stop"][9],
                      assets=one["stop"][10:13]!=two["stop"][10:13])
        rec["counterfactual"] = [int(data[f][key].summary[6]) for f in ("cash","force")]
        rec["scores"] = cmp[key]
        rec["upstream"] = ledger.get(key)
        groups[key] = rec
    assert groups.keys() == delta
    return dict(summary=summary, play=totals, detail=groups)


if __name__ == "__main__":
    report = render(*map(Path,sys.argv[1:6]))
    print(report["summary"], report["play"])
    if len(sys.argv) == 7:
        with Path(sys.argv[6]).open("x",encoding="utf-8",newline="\n") as f:
            json.dump(report,f,ensure_ascii=False,indent=2,sort_keys=True)
            f.write("\n")
