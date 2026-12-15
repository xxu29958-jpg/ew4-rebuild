"""Recover draw-dependent switches for previously paid multi-world trials only."""
from collections import Counter, defaultdict
from pathlib import Path
import hashlib
import json
import subprocess
import sys
from against153 import reference, setup, table
from state147 import read

if not __debug__:
    raise RuntimeError("enable checks")


def closed_trials(active, roots, index, past):
    keys = {}
    for k, x in active.items():
        missions = {t.sector:t.mission for t in past[k]["O"]}
        staged = x.summary[3].startswith("staged_")
        draws = {}
        for i, (_,plan) in roots[k].items():
            if not any(r[1] == 1 and missions.get(r[0]) == 0 for r, _, _ in plan[1]):
                continue
            c = x.candidates[i]
            n = int(c[21])
            if n < 2:
                continue
            phase = {"3":4, "2":3}[c[8]] if staged else 2
            series = [int(t[3]) for t in x.events if t[0]=="E" and int(t[1])==phase
                      and int(t[2])==i and int(t[9])][:n]
            assert len(set(series)) == n
            draws[i] = series
        if draws:
            keys[k] = draws
    return keys


def observe(q, assets, active, index, selected):
    batch = []
    for k, items in selected.items():
        x = active[k]
        batch.append("\t".join([k, x.brief[1], x.brief[4], index[k]]))
        batch.append(str(sum(map(len, items.values()))))
        for i, series in items.items():
            batch.extend(f"{i} {j}" for j in series)
    with (q / "probe.tsv").open("xb") as out:
        subprocess.run([q / "cost155.exe", assets], timeout=180, stdout=out,
                       input=("\n".join(batch)+"\n").encode(), check=True)


def analyze(q, active, roots, selected):
    stats = Counter()
    all_rows = defaultdict(list)
    completed = set()
    varied = []
    current = None
    for t,k,*r in table(q / "probe.tsv"):
        x = active[k]
        if t=="T":
            assert current is None and k not in completed
            assert r == [x.brief[6],x.brief[5],x.summary[1],x.brief[13],str(x.prefix)]
            current = k
        elif t=="C":
            assert current == k
            i, d, first, penalty = map(int, r)
            all_rows[k,i].append((d, penalty))
            if x.summary[3].startswith("staged_") and d == 0:
                assert int(x.candidates[i][10]) == first
        else:
            assert t == "F" and current == k and r == ["1"]
            completed.add(k)
            current = None
    assert not current and completed == selected.keys()
    for k, items in selected.items():
        common, _, pool, _ = setup(active[k], roots[k])
        stats["decisions"] += 1
        for i, expected in items.items():
            rows = all_rows[k,i]
            assert [u for u,_ in rows] == expected
            c = active[k].candidates[i]
            assert int(c[13]) == rows[-1][1]
            diff = len(set(a for _,a in rows))>1
            stats["roots"] += 1
            stats["observations"] += len(rows)
            stats["staged"] += common
            stats["differ"] += diff
            stats["first_not_last"] += rows[0][1] != rows[-1][1]
            if diff:
                varied.append((k, i, common, i in pool, int(active[k].summary[6]), int(c[14]), rows))
    assert len(all_rows) == stats["roots"]
    return dict(counts=stats, varied=varied, sha256=hashlib.sha256((q/"probe.tsv").read_bytes()).hexdigest())


if __name__ == "__main__":
    b, fixed, rootsfile, prev, q, assets = map(Path,sys.argv[1:7])
    active, roots, index = reference(b, fixed, rootsfile)
    past, _ = read(prev,b)
    selected = closed_trials(active, roots, index, past)
    if not (q/"probe.tsv").exists():
        observe(q,assets,active,index,selected)
    summary = analyze(q,active,roots,selected)
    print(json.dumps(summary))
