"""Read exact same-root contrasts after the projection-only change."""
from pathlib import Path
import json
import sys
if __name__=="__main__":
    report = Path(sys.argv.pop(1))
    sys.path[:0] = [str(report), str(report.parents[1]/"tools"), str(Path(__file__).resolve().parent)]
from exposure166 import cohort, paired, run, check_arm, load
from against153 import classify

if not __debug__:
    raise RuntimeError("checks require assertions")


def projections(z, plans):
    proof = {}
    for i, (_, (_, ordered, _)) in plans.items():
        # Canonical order stores the full rows, including priorities, floors,
        # assigned reserves and departure history. Restore actual input order.
        rows = [r for r in z.directives if int(r[1]) == i]
        parts = {entry[0][0]: entry for entry in ordered}
        assert len(rows) == len(parts) == len(ordered)
        sectors = tuple(int(r[2]) for r in rows)
        assert set(sectors) == set(parts)
        for r,s in zip(rows,sectors):
            lead, units, _ = parts[s]
            assert tuple(map(int,r[2:])) == lead[:3] + lead[7:9] + units
        proof[i] = tuple(parts[s] for s in sectors)
    return proof


def test(b,orig,r,q,pre,folder,assets):
    live,roots,index = cohort(b,orig,r,q)
    control = paired(live,index,pre)
    dup = set()
    for k,z in live.items():
        keys = projections(z, roots[k])
        if len(set(keys.values())) < len(keys):
            dup.add(k)
    affected, = dup
    subset = [k for k in control if live[k].stats["u_support"]] + [
        "r31_0",classify(live, roots)["cut"][0]]
    assert len(set(subset)) == 5 and affected in subset
    ref = {k:live[k].brief for k in subset}
    if not (folder/"96").exists():
        run(folder,assets,"96",folder/"build/probe.exe",96,0,[[k,ref[k][1],index[k]] for k in subset])
    contrast = load(folder,"96",subset,ref,96,0)
    for k,z in contrast.items():
        z.projections = projections(z,roots[k])
    check_arm(contrast)

    for k,z in contrast.items():
        before = live[k]
        assert before.meta == z.meta and before.pool == z.pool and before.directives == z.directives
        assert before.chosen == z.chosen and before.brief[21:28] == z.brief[21:28]
        print(k, before.brief[14:20], z.brief[14:20], z.stats["shared"])
        if k != affected:
            assert z.brief[:-2] == before.brief[:-2] and z.events == before.events
            assert z.summary == before.summary and z.candidates == before.candidates
    return affected, live[affected], control[affected], contrast[affected]


def publish(prior, off, after, target):
    def extract(x):
        return dict(cost=list(map(int, x.brief[15:18])), draws=int(x.brief[18]), winner=int(x.brief[19]),
                    eligible=int(x.summary[5]), optional=x.route[2],
                    entries=[[int(r[j]) for j in (1,8,6,5,11,12,14)] for r in x.candidates],
                    events=[[v[0]]+list(map(int,v[1:])) for v in x.events])
    assert after.projections[5] == after.projections[8]
    assert after.eligible == prior.eligible and after.accepted == prior.accepted
    ur = after.candidates[8][18]
    assert after.eligible == off.eligible | {ur} and after.accepted == off.accepted | {ur}
    for r in off.candidates:
        z = next(row for row in after.candidates if row[18] == r[18])
        assert z[3:] == r[3:]
    assert after.candidates[5][6:18] == after.candidates[8][6:18]
    assert after.chosen == off.chosen and after.brief[21:28] == off.brief[21:28]
    out = dict(id=prior.brief[1][:12], certified=[[5,8]], off=extract(off),
               before=extract(prior), after=extract(after))
    with target.open("x", encoding="utf8", newline="\n") as f:
        json.dump(out,f,separators=(",",":"))
        f.write("\n")


if __name__=="__main__":
    k,prior,off,after = test(*map(Path,sys.argv[1:-1]))
    publish(prior,off,after,Path(sys.argv[-1]))
