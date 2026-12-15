"""Single-factor and combined interventions at the original 96-node cap."""
from pathlib import Path
import sys
if __name__ == "__main__":
    here = Path(sys.argv.pop(1)).resolve()
    sys.path[:0] = [str(here), str(here.parents[1] / "tools")]
from start145 import table, run
from against153 import reference, load, check_arm
from read149 import read, run as inspect

if not __debug__:
    raise RuntimeError("keep assertions enabled")


def boost(money, industry):
    return min(28, money // 6 + industry // 2)


def screen(base, original, universe):
    fixed = read(original / "corrected", original / "corrected")
    replaced = {r.key for r in fixed}
    rows = [r for r in read(original / "draw", base) if r.key not in replaced] + fixed
    assert {r.key for r in rows} == set(universe)
    cash, thin = set(), set()
    for r in rows:
        value = boost(r.money, r.industry)
        if value != boost(min(r.money, r.funds), min(r.industry, r.ind)):
            cash.add(r.key)
        if value > 0 and r.own_after <= value:
            thin.add(r.key)
    other = set(universe) - cash - thin
    controls = set(sorted(other, key=lambda k: universe[k].brief[1])[:6])
    return cash, thin, controls, rows


def obtain(b, original, rootfile, q, assets=None):
    active, contracts, index = reference(b, original / "corrected", rootfile)
    cash, thin, controls, rows = screen(b, original, active)
    chosen = cash | thin | controls
    order = [k for k in active if k in chosen]
    ref = {k:active[k].brief for k in order}
    inputs = [[k, ref[k][1], index[k]] for k in order]
    old = {k:active[k] for k in order}
    result = {"base":old}
    for label, folder in (("both", q), ("cash", q / "cash"), ("force", q / "force")):
        # Other requests cannot change support under the isolated cash intervention.
        keys = [k for k in order if label != "cash" or k in cash or k in controls]
        entries = [i for i in inputs if i[0] in keys]
        if assets is not None:
            with (folder / "inputs.txt").open("x", encoding="utf-8", newline="\n") as f:
                f.writelines("\t".join(i)+"\n" for i in entries)
            run(folder, assets, "96", folder / "build/probe.exe", 96, 0, entries)
        assert entries == table(folder / "inputs.txt")
        arm = load(folder, "96", keys, ref, 96, 0)
        check_arm(arm)
        for k, x in arm.items():
            a = old[k]
            assert x.pool == a.pool and x.route == a.route, (label,k,"pool")
            assert x.summary[1] == a.summary[1], (label,k,"info")
            assert x.brief[23:25] == a.brief[23:25], (label,k,"decision rng")
            if k in controls:
                assert a.candidates == x.candidates and a.events == x.events
                assert x.brief[:-2] == a.brief[:-2]
        result[label] = {k:arm.get(k,old[k]) for k in order}
        print(label,len(arm),sum(x.chosen != old[k].chosen for k,x in arm.items()),flush=True)
    if assets is not None:
        inspect(q,q,assets)
    return result, cash, thin, controls, rows, read(q,q), contracts


if __name__ == "__main__":
    obtain(*map(Path,sys.argv[1:]))
