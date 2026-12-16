"""Read the relay_matching event stream, independently reassemble shared prefixes and bills."""
from collections import Counter
from pathlib import Path


def audit(p):
    c = Counter()
    for line in Path(p).read_text("ascii").splitlines():
        t, *z = line.split()
        if t == "I":
            assert int(z[0]) == c["roots"]
            c["roots"] += 1
            docs, arrivals, ends, alias, bids = {}, {}, {}, {}, {}
            branch = None
            continue
        if t == "Q":
            day, k, x, g, first, inc = map(int, z[:6])
            assert x >= first and x+g >= first+inc
            both = z[6:8] == ["accepted"]*2
            if both:
                assert g == inc and x == first
            for code in z[6:8]:
                c[code] += 1
            bids[day, k] = (g, both)
            c.update(quotes=1, certified=int(both), high=int(g > inc), low=int(g < inc),
                     missed=int(g == 0 < inc), extra=int(inc == 0 < g),
                     bids=int(z[8]), redirects=int(z[9]), scans=int(z[10]))
            continue
        vals = list(map(int, z))
        j = vals[0]
        if t == "R":
            _, _, singles, count, legal, opt, chosen = vals
            assert opt >= chosen and count == 216
            c.update(menus=1, singles=singles, actions=count, legal=legal)
        elif t == "B":
            branch = day, actor, k = vals
            assert 4 <= day <= 11 and bids[day, k][1] and bids[day, k][0] > 0
            c.update(pairs=1, booked=bids[day, k][0])
        elif t == "S":
            assert branch and vals[1] == 0 and j in (1, 2)
            alias[j] = 0
            c["shared"] += 1
        elif t == "D":
            scenario, turn, side, *rest = vals
            assert 0 <= rest[-1] <= 96 and (scenario, turn) not in docs
            docs[scenario, turn] = side, tuple(rest[:3]), rest[3], rest[4]
            c.update(steps=1, nodes=rest[-1], policy=int(rest[-1] > 0))
        elif t == "A":
            scenario, side, v, day, job, result, receipt = vals
            assert (scenario, side, job) not in arrivals and (result == 0) == (receipt > 0)
            arrivals[scenario, side, job] = v, day, result, receipt
        elif t == "F":
            _, side, paid, gross, profit, done, late, beaten, cash, calls, nodes = vals
            assert gross-paid == profit and cash >= 0
            assert (j, side) not in ends
            ends[j, side] = vals[2:]
        elif t == "Z":
            assert j == c["roots"]-1
            day = 16 if not branch else branch[0]
            for k in ([0] if not branch else [0, 1, 2]):
                scenario = alias.get(k, k)
                path = [docs[scenario if i >= day else 0, i] for i in range(16)]
                for side in (0, 1):
                    paid, gross, _, done, late, beaten, _, calls, nodes = ends[scenario, side]
                    events = {job: row for (s, owner, job), row in arrivals.items() if owner == side and
                              (s == scenario or scenario and not s and row[1] <= day//2)}
                    loads = {job: v for who, ids, _, _ in path if who == side for v, job in enumerate(ids) if job >= 0}
                    assert loads == {job: row[0] for job, row in events.items()}
                    assert sum(r[2] for r in path if r[0] == side) == paid
                    assert sum(row[3] for row in events.values()) == gross
                    assert [sum(row[2] == i for row in events.values()) for i in range(3)] == [done, late, beaten]
                    suffix = path[day+1:] if scenario else path
                    assert calls == len(suffix) and nodes == sum(r[3] for r in suffix)
            if branch:
                day, actor, k = branch
                off, on = alias.get(1, 1), alias.get(2, 2)
                left, right = [docs[s, day][1] for s in (off, on)]
                assert left[k] == -1 and right[k] >= 0
                c["shifted"] += any(left[t] != right[t] for t in range(3) if t != k)
                c["response"] += any(docs[off, t][1] != docs[on, t][1] for t in range(day+1, 16)
                                     if docs[off, t][0] != actor)
                c["extra_" + ("delivered", "late", "beaten")[arrivals[on, actor, right[k]][2]]] += 1
                for name, side in (("ours", actor), ("other", 1-actor)):
                    profit = ends[on, side][2]-ends[off, side][2]
                    c[name+("_up" if profit > 0 else "_down" if profit < 0 else "_equal")] += 1
                    for label, u, v in zip(("paid", "revenue", "profit", "served", "late", "beaten"),
                                           ends[off, side], ends[on, side]):
                        c[name+"_"+label] += v-u
        else:
            raise ValueError(t)
    assert c["menus"] == c["roots"]*16 and t == "Z"
    return dict(c)


if __name__ == "__main__":
    import json
    import sys
    print(json.dumps(audit(sys.argv[1]), sort_keys=True))
