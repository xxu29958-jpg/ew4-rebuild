"""Use only original search records. Read their original views without searching."""
from collections import Counter, defaultdict
from itertools import combinations
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("enable checks")
raw = sys.argv
report, dest = Path(raw[1]), Path(raw[22])
assets = Path(raw[23]) if len(raw) > 23 else None
sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(raw[21]) / "public"), str(report)]
sys.argv = raw[:22]
from run194 import current, sequence, index, sha
from inputs193 import levels, plans, projections
from home185 import identify
sys.argv = raw

trees = {j: current[k] for j, k in enumerate(sequence) if current[k].meta[7] == "0"}
suspects = {j: [(i, h) for i, h, stage, _, _ in levels(v, sequence[j]) if stage <= 6]
            for j, v in trees.items()}
suspects = {j: links for j, links in suspects.items() if links}
assert len(trees) == 155 and set(suspects) == {20, 35, 66, 298}
keys = {j: sequence[j] for j in suspects}
script, offers = [], {}
for j, k in keys.items():
    v = trees[j]
    assert sha(Path(index[k])) == v.brief[1] == v.brief[4]
    ids = [int(r[1]) for r in v.candidates if r[3] == "1"]
    assert all(not int(v.candidates[i][4]) and not plans[k][i][1][2] for i in ids)
    routes = projections(v, plans[k])
    offers[j] = {i: routes[i] for i in ids}
    script.append([j, v.brief[1], v.summary[1], len(ids), index[k]])
    for i in ids:
        script.append([i, v.candidates[i][18], len(routes[i])])
        for fields, units, departures in routes[i]:
            script.append([*fields, len(units), len(departures), *units,
                           *(z for item in departures for z in item)])


def receipt(name, binary, rows, params=()):
    path = dest / (name + ".tsv")
    seal = dest / (name + ".ok")
    if assets and not path.exists():
        data = "".join("\t".join(map(str, row)) + "\n" for row in rows)
        with path.open("xb") as f:
            subprocess.run([binary, assets, *params], input=data.encode(), stdout=f,
                           check=True, timeout=120)
        with seal.open("x") as f:
            print(sha(path), sha(binary), file=f)
    assert seal.read_text().split() == [sha(path), sha(binary)]
    return path


sectors, relations = defaultdict(dict), defaultdict(dict)
for line in receipt("context", dest / "context.exe", script).read_text().splitlines():
    key, token, *fields = line.split()
    j = int(key)
    if token == "S":
        sector, *data = map(int, fields)
        assert sector not in sectors[j]
        sectors[j][sector] = data
    else:
        i, h, same = map(int, fields)
        assert token == "P" and (i, h) not in relations[j] and same in (0, 1)
        relations[j][i, h] = same
assert set(relations) == set(sectors) == set(keys)
confirmed = {}
for j, rows in relations.items():
    assert set(rows) == set(combinations(offers[j], 2))
    confirmed[j] = [pair for pair, same in rows.items() if same]
    assert set(confirmed[j]) <= set(suspects[j])

if __name__ == "__main__":
    print("tree projections", confirmed)
    for j, rows in suspects.items():
        print(j, trees[j].meta[10], trees[j].brief[19], sectors[j])
        for i, h in rows:
            print(i, h, relations[j][i, h])
            print([(a[0], b[0]) for a, b in zip(offers[j][i], offers[j][h]) if a != b])
