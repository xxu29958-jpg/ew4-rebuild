"""Matched, ordinary options with a strict finalist reversal under a credit-only ablation.

One conditional commitment per case. Reuse the real winner, all original payments
and any previously followed branch. Never launch a new match or play a human seat.
"""
from pathlib import Path
import sys
import subprocess
import json
from state147 import table, sha, read
from against153 import setup, reference
from run147 import source
import pairs152
import respond152
import results152

if not __debug__:
    raise RuntimeError("checks required")


def select(control, fixed, contracts, history):
    active, roots, _ = reference(control, fixed, contracts)
    passed = {t[0] for t in table(fixed/"96/trace.tsv") if t[0]!="key"}
    old, _ = read(history,control)
    selected = {}
    for k, case in sorted(active.items()):
        common, _, pool, _ = setup(case,roots[k])
        if not common:
            continue
        original = int(case.summary[6])
        offsets = {i:roots[k][i][0].adjustment + int(case.candidates[i][13]) for i in pool}
        values = {i:s-offsets[i] for i,s in pool.items()}
        if values[original] == max(values.values()):
            continue
        (other,) = [i for i,v in values.items() if v == max(values.values())]
        assert k not in passed
        assert all(case.candidates[i][3:5] == ["1","0"] for i in (original,other))
        assert old[k]["N"][0].choice == original and int(case.summary[1]) == old[k]["N"][0].info
        assert 0 < int(case.summary[2]) <= 96
        selected[k] = [original, other, case.candidates[other][18], pool, offsets]
    return selected, old


def observe(exe, work, rows, tag, assets, *extra):
    path = work/tag
    receipt = work/(tag+".verified")
    if path.exists():
        assert receipt.read_text().split() == [sha(path),sha(exe), *[str(r[-2]) for r in rows]]
        return
    with path.open("xb") as f:
        data = "".join("\t".join(map(str,row))+"\n" for row in rows)
        subprocess.run([exe,assets,*extra], stdout=f, input=data.encode(), timeout=900, check=True)
    for row in rows:
        assert sha(Path(row[-1])) == row[1 if tag=="events.tsv" else -2]
    with receipt.open("x") as f:
        print(sha(path),sha(exe),*[str(r[-2]) for r in rows],file=f)


def prepare(assets, control, fixed, contracts, history, prior, earlier, out):
    select_cases, old = select(control, fixed, contracts, history)
    assert len(select_cases)==6
    raw = {k:(h,ready,p) for k,h,ready,_,_,p in source(control)}
    linked = prior/"witness.exe"
    window = prior/"window.exe"
    assert sha(linked)=="60ef0abbeb7d2a9d4754e48c77fbe432137f1b80d282b0de9f92444a52027459"
    assert sha(window)=="4682aacd222abaf9428bf9fe0f9b37b4773f8338ebb7b43f882e87cc6cba4235"
    checked = {}
    for i, arms in enumerate(respond152.schedule(prior, history, control, earlier, contracts)):
        if any(r[0] in select_cases and r[1] in select_cases[r[0]][:2] for r in arms):
            for r, response in zip(arms, results152.responses(prior,i,arms), strict=True):
                checked[r[0],r[1]] = (i, r[6], response["F"][0].digest)
    rows = []
    for k, (_,i,term,_,_) in select_cases.items():
        assert (k,i) not in checked
        h, ready, p = raw[k]
        rows.append([f"{k}@{i}", h, ready, old[k]["N"][0].info, i, term, p])
    work = out/"variants"
    save = work/"saves"
    save.mkdir(exist_ok=True, parents=True)
    observe(linked, work, rows, "events.tsv", assets, save)
    print("commitments",len(rows),"reused",len(checked),flush=True)
    get, _, states = pairs152.replay(out,history,control,earlier,contracts)
    sight, schedule = [], []
    for k, args in select_cases.items():
        a,b = args[:2]
        seat = old[k]["I"][0].seat
        turn = old[k]["I"][0].round
        h, _, path = raw[k]
        sight.append([k,-1,seat,h,path])
        common = []
        goal = old[k]["N"][0].target
        for i in (a,b):
            g = get(k,i)
            f = states[k,i]
            end = g["F"][0]
            assert end.digest==sha(f) and g["I"][0].rng==old[k]["I"][0].rng
            sight.append([k,i,seat,end.digest,f])
            if (k,i) in checked:
                assert checked[k,i][1]==end.digest
                print("prior window", k, i, checked[k,i][0], flush=True)
            else:
                common.append([k,i,seat,turn,0,goal,end.digest,f])
        schedule.append(common)
    observe(out/"sight156.exe",out,sight,"views.tsv",assets)
    for i, group in enumerate(schedule):
        assert group
        observe(window,out,group,f"later-{i}.tsv",assets)
        print("after",i,group[0][0],len(group),flush=True)


if __name__=="__main__":
    prepare(*map(Path,sys.argv[1:]))
