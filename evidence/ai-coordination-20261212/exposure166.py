"""Paired saved-root study. Restrict publication to aggregate and local slot counts."""
from collections import Counter
from pathlib import Path
import json
import sys

here = Path(__file__).resolve().parent
if __name__ == "__main__":
    here = Path(sys.argv.pop(1)).resolve()
    sys.path[:0] = [str(here), str(here.parents[1]/"tools")]
from run164 import obtain
from against153 import reference, classify
from make145 import edit
def gate(build, prior):
    build.mkdir(parents=True)
    path = prior/"joint145.cpp"
    code = edit(path.read_text(encoding="utf8"),
                "if (defs.ai_ablation.operator_trial.surge(country))",
                "if (!audit145::sink.armed && defs.ai_ablation.operator_trial.surge(country))")
    with (build/"joint166.cpp").open("x",encoding="utf8",newline="\n") as f:
        f.write(code)

if not __debug__:
    raise RuntimeError("checks require assertions")


def cohort(b, original, rootfile, q):
    old, roots, index = reference(b, original/"corrected", rootfile)
    branches, *unused = obtain(b, original, rootfile, q)
    return old | branches["both"], roots, index


from start145 import run
from against153 import load,check_arm
def paired(active,index,folder,assets=None):
    keys=[k for k,x in active.items() if x.route[2]>=0]
    ref={k:active[k].brief for k in keys}
    if assets and not (folder/"96").exists():
        run(folder,assets,"96",folder/"build/probe.exe",96,0,[[k,ref[k][1],index[k]] for k in keys])
    off=load(folder,'96',keys,ref,96,0)
    check_arm(off)
    return off

from run145 import load,check_control
def history(base):
    sources,ref=check_control(base)
    ref0=load(base,"96",list(ref),ref,96,0)
    first={k:x for k,x in ref0.items() if x.candidates}
    free=load(base,'192-0',list(first),ref,192,0)
    changed=[k for k,x in first.items() if x.pool!=free[k].pool]
    fixed=free|load(base,'192-1',changed,ref,192,1)
    reroute=[k for k,x in first.items() if x.route!=fixed[k].route]
    lock=fixed|load(base,'192-2',reroute,ref,192,2)
    assert all(x.pool==fixed[k].pool==lock[k].pool and x.route==lock[k].route for k,x in first.items())
    out=[]
    for field in [lambda x:x.chosen,lambda x:x.brief[21]]:
        all4=[{k:field(x) for k,x in data.items()} for data in [first,free,fixed,lock]]
        def mask(k):
            a,b,c,d=[row[k] for row in all4]
            return (int(b!=a),int(d!=a),int(b!=c),int(c!=d),int((b!=a) and b==d))
        out.append(Counter(mask(k) for k in first))
    return out


def cases(active, off, roots):
    out = []
    for k, a in off.items():
        b = active[k]
        t = b.route[2]
        assert b.prefix == a.prefix + 1 and t == a.prefix
        assert a.route == (1,1,-1) and b.route == (1,1,t)
        assert a.summary[1] == b.summary[1] and a.summary[7:9] == ["0","0"] and b.summary[7:9] == ["1","1"]
        assert a.brief[:13] == b.brief[:13] and a.brief[23] == b.brief[23]
        assert len(a.candidates) + 1 == len(b.candidates)

        def legal(z):
            return {c[18]:int(c[1]) for c in z.candidates if c[3]=="1"}

        def values(z, i):
            # Only the accepted final prefix, indexed by draw, never an incomplete attempt.
            offers = [u for u in z.events if u[0]=="E" and u[1]=="4" and int(u[2])==i]
            series = offers[:int(z.brief[18])]
            assert len(series) == int(z.brief[18]) and all(
                u[9]=="1" and int(u[3]) == j for j,u in enumerate(series))
            return [int(u[8]) for u in series]

        left, right = legal(a), legal(b)
        ur = b.candidates[t]
        assert list(left) == [h for h in right if h != ur[18]]
        assert all(a.candidates[i][10] == b.candidates[right[h]][10] for h,i in left.items())

        def report(z):
            s = z.stats
            return dict(costs=list(map(int,z.brief[15:18])), incomplete=s["excluded"],
                        eligible=s["ordinary_adjudicated"], supported=s["ordinary_support"],
                        draws=int(z.brief[18]), winner=int(z.brief[19]))

        equivalent = [i for i,(_,plan) in roots[k].items() if i!=t and plan[:2]==roots[k][t][1][:2]]
        # Validate actual row order separately from sorted commitment keys.
        for i in equivalent:
            def dirs(j):
                return [r[2:] for r in b.directives if int(r[1])==j]
            assert dirs(i)==dirs(t)
        diff = []
        assert a.accepted <= b.accepted and a.eligible <= b.eligible
        for h,i in left.items():
            j = right[h]
            x, y = a.candidates[i], b.candidates[j]
            assert x[7:9] == y[7:9] and x[13] == y[13]
            if h not in a.eligible:
                assert x[5:18] == y[5:18]
                continue
            v, w = values(a,i), values(b,j)
            n = min(len(v),len(w))
            assert v[:n] == w[:n]
            if v != w:
                diff.append(dict(ordinary=i, before=v, after=w))
        assert a.chosen == b.chosen and a.brief[21:28]==b.brief[21:28]
        out.append(dict(seat=a.meta[10], turn=int(a.brief[5]), id=a.brief[1][:12],
                        ordinary=len(left), off=report(a), on=report(b),
                        optional=[t,int(ur[5]),int(ur[8])], same_orders=equivalent,
                        changed_support=diff))
    return out


if __name__ == "__main__":
    if sys.argv[1]=="build":
        gate(*map(Path,sys.argv[2:]))
    else:
        b,o,r,q,p,assets,target = map(Path, sys.argv[1:])
        active,roots,index = cohort(b,o,r,q)
        off = paired(active,index,p,assets)
        counts = [{''.join(map(str,mask)):v for mask,v in sorted(stats.items())}
                  for stats in history(b)]
        stats = {k:len(v) for k,v in classify(active,roots).items()}
        report = dict(history=counts, screens=stats, observations=cases(active,off,roots))
        with target.open('x',encoding="utf8",newline="\n") as f:
            json.dump(report,f,indent=2,sort_keys=True)
            f.write("\n")
        print(counts, stats)
