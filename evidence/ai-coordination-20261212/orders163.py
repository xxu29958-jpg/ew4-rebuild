"""Compare the unmodified initial-world switch charge with the nominal scenario."""
from pathlib import Path
from collections import Counter
from against153 import reference, table
from state147 import read
import subprocess
import sys

if not __debug__:
    raise RuntimeError("checks required")


def audit(control, corrected, rootsfile, prior, folder, assets, version):
    active, roots, index = reference(control, corrected, rootsfile)
    past, _ = read(prior, control)
    selected = {}
    batch = []
    for k, x in active.items():
        old = {t.sector: t.mission for t in past[k]["O"]}
        ids = [i for i, (_, plan) in roots[k].items()
               if any(r[1] == 1 and old.get(r[0]) == 0 for r, _, _ in plan[1])]
        if ids:
            selected[k] = ids
            batch.append("\t".join([k, x.brief[1], x.brief[4], index[k]]))
            batch.append(" ".join(map(str, [len(ids), *ids])))
    path = folder / (version + ".tsv")
    if not path.exists():
        with path.open("xb") as out:
            subprocess.run([folder / (version + ".exe"), assets], stdout=out, check=True, timeout=160,
                           input=("\n".join(batch)+"\n").encode())
    counts, diffs, paired = Counter(), [], set()
    for event, k, *r in table(path):
        x = active[k]
        if event == "T":
            assert r == [x.brief[6], x.brief[5], x.summary[1], x.brief[13], str(x.prefix)]
            counts["root"] += 1
        elif event == "C":
            i, first, nominal, initial, _ = map(int, r)
            assert i in selected[k] and (k, i) not in paired
            paired.add((k, i))
            c = x.candidates[i]
            staged = x.summary[3].startswith("staged_")
            counts["panel" if staged else "tree"] += 1
            if staged:
                assert int(c[10]) == first
            if version == "order":
                if staged:
                    assert int(c[13]) == nominal, (k, i, int(c[13]), nominal)
            else:
                assert initial == nominal
            if int(c[13]) != initial:
                diffs.append((k, i, c[8], int(c[13]), initial, staged, int(x.summary[6]) == i))
            counts["nominal_differs"] += nominal != initial
        else:
            assert event == "F" and r == ["1"]
            counts["done"] += 1
    assert counts["done"] == counts["root"] == len(selected)
    assert len(paired) == sum(map(len, selected.values()))
    print(counts, "changed", len(diffs), len(set(row[0] for row in diffs)))
    print(diffs[:15])
    return diffs


if __name__ == "__main__":
    audit(*map(Path, sys.argv[1:7]), sys.argv[7])
