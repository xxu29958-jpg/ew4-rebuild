"""At the original comparison, settle only the legally affordable unmeasured branches."""
from collections import Counter, defaultdict
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from orders198 import (assets, confirmed, dest, identify, index, keys, plans, raw, receipt,
                       sha, trees)
from state147 import layout, text, types, table
from results152 import responses
from window164 import play

previous = dest.parent / "marginal195"
tool = dest / "tree.exe"
assert confirmed == {20: [(1, 2), (0, 4)], 35: [(1, 2), (0, 4)], 66: [(1, 2), (0, 4)], 298: [(2, 3)]}
jobs, records = {}, {}
for j, k in keys.items():
    v = trees[j]
    winner = int(v.brief[19])
    old, where = identify(k, v)
    assert old["N"][0].choice == winner and old["J"][0].digest == v.brief[27]
    assert old["H"][0].digest == v.brief[26]
    records[j, winner] = old, where / "states"
    for i in sorted({slot for pair in confirmed[j] for slot in pair}):
        z = v.candidates[i]
        assert int(z[1]) == i and z[3:5] == ["1", "0"]
        if i != winner:
            jobs[j, i] = [k + "@" + str(i), v.brief[1], v.brief[4], v.summary[1], i, z[18], index[k]]
assert len(jobs) == 10
for p in (previous, dest.parent / "choices191", dest.parent / "paired152" / "variants"):
    prior = {r[1] for r in table(p / "events.tsv") if r[0] == "I"}
    assert prior.isdisjoint(row[0] for row in jobs.values())

states = dest / "tree-states"
if assets and not states.exists():
    states.mkdir()
out = receipt("tree", tool, jobs.values(), (states,))
fresh = defaultdict(lambda: defaultdict(list))
for t, k, tick, *data in table(out):
    fresh[k][t].append(types[t](k, int(tick), *(v if f in text else int(v)
                             for v, f in zip(data, layout[t].split(), strict=True))))
assert len(fresh) == len(jobs)
for key, row in jobs.items():
    y = fresh[row[0]]
    assert y["N"][0].nodes == 0
    records[key] = y, states


def handoff(j, i):
    y, folder = records[j, i]
    k = keys[j]
    v = trees[j]
    a, = y["I"]
    n, = y["N"]
    f, = y["F"]
    assert n.choice == i and a.source == v.brief[1] and n.info == int(v.summary[1])
    assert a[1:] == records[j, int(v.brief[19])][0]["I"][0][1:]
    lead, orders, _ = plans[k][i][1]
    assert lead == n.front and n.seat == a.seat and not f.rejected
    d = {r.sector: r for r in y["D"]}
    assert len(orders) == len(d) == len(y["D"])
    for fields, units, _ in orders:
        sector = fields[0]
        assert tuple(d[sector][2:12]) == (*fields[:3], *fields[7:9], *fields[3:7], fields[9])
        assert sorted(units) == sorted(r.uid for r in y["R"] if r.sector == sector)
    assert len({r.uid for r in y["R"]}) == len(y["R"]) == sum(r.count for r in y["D"])
    assert all(r.authority and r.eligible and r.sector == r.received for r in y["R"])
    assert f.first == y["J"][0].digest and len(y["A"]) == f.applied
    for p, r in zip((p for p in y["P"] if p.command >= 0), y["A"], strict=True):
        assert r.ok and r.tick > p.tick
        assert (p.command, p.src, p.dst, p.card, p.sourceuid) == (r.command, r.src, r.dst, r.card, r.uid)
    path = folder / (f.digest + ".ew4save")
    assert sha(path) == f.digest
    return k, i, a.seat, a.round, 0, n.target, f.digest, path


refs = {idx: handoff(*idx) for idx in records}
requests = []
groups = {}
for j, pairs in confirmed.items():
    for i, h in pairs:
        a, b = refs[j, i], refs[j, h]
        key = 10 * j + i
        requests.append([key, a[2], a[-2], b[-2], a[-1], b[-1]])
        groups[key] = j, i, h
path = receipt("diff", previous / "compare.exe", requests)
differences = {int(r[0]): list(map(int, r[1:])) for r in table(path)}
assert differences.keys() == groups.keys()
if __name__ == "__main__":
    for key, (j, a, b) in groups.items():
        print(key, j, a, b, differences[key], [len(records[j, i][0]["A"]) for i in (a,b)],
              [refs[j, i][5] for i in (a,b)])
