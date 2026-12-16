"""Check every tracker receipt using ordinary probability arithmetic.
Input is relay_adaptation stdout. The grouped unit is a fresh market.
"""
from collections import Counter
import csv
import json
import math
from pathlib import Path
import sys


def close(a, b):
    assert abs(a-b) <= 2e-10, (a, b)


def summarize(path):
    p, r, z = {}, {}, {}
    paid = Counter()
    with Path(path).open(encoding="utf8") as f:
        for name, case, style, mask, *data in csv.reader(f, delimiter="\t"):
            side = int(mask)
            assert 1 <= side < 8
            if name == "P":
                n, distinct, signals, work, preds, catalogs, quotes, us = map(int, data[1:9])
                paid.update(panels=1, menu=n, paired=distinct, visible=signals, work=work, estimates=preds,
                            catalogs=catalogs, quotes=quotes, us=us)
                assert 0 <= signals <= distinct <= n <= 9 and work == 3*(n*2+distinct) <= 96
                assert quotes == n*216
                paid["peak"] = max(paid["peak"], work)
            elif name == "R":
                paid["segments"] += 1
            else:
                assert name == "Z"
            for b in (1, 2, 4):
                if side & b:
                    key = (int(case), int(style), b)
                    if name == "Z":
                        assert key not in z
                        z[key] = tuple(map(int, data))
                    else:
                        dest = p if name == "P" else r
                        turn = key+(int(data[0]),)
                        assert turn not in dest
                        dest[turn] = data[1:]
    groups = range(1+max(i for i, _, _ in z))
    assert len(z) == len(groups)*15 and len(p) == len(r) == 8*len(z)
    records = []
    for kind in range(5):
        counts = Counter()
        scored = [Counter(), Counter()]
        for i in groups:
            k = (i, kind)
            counts["markets"] += 1
            for b in (1, 2, 4):
                post = [[1/6, 1/6] for _ in range(3)]
                fixed = [.5, .5]
                live = True
                spent, estimates, quotes, invoices, loads = 0, 0, 0, 0, 0
                any_change = False
                seen_new = False
                for day in range(1, 9):
                    key = k+(b, day)
                    menu = p[key]
                    pred, prior = map(float, menu[8:10])
                    close(pred, .1+.8*sum(x[0] for x in post) if live else .5)
                    close(prior, .1+.8*fixed[0] if live else .5)
                    assert bool(int(menu[-1])) == live
                    sent, rival, visible, y, l, m, bill, jobs = r[key]
                    assert sent == menu[10+{1: 0, 2: 1, 4: 2}[b]]
                    spent += int(menu[3])
                    estimates += int(menu[4])
                    quotes += int(menu[6])
                    invoices += int(bill)
                    loads += int(jobs)
                    base = k+(1, day)
                    if not any_change:
                        assert p[base] == menu
                        any_change = sent != r[base][0]
                        if not any_change:
                            assert r[base] == r[key]
                    visible, y, l, m = int(visible), int(y), float(l), float(m)
                    if b == 1:
                        c = scored[int(day > 4)]
                        c["supported"] += live
                        c["different"] += menu[10] != menu[11]
                        c["vs_fixed"] += menu[11] != menu[12]
                        c["failure"] += live and y == 2
                        c["out"] += y == 2
                        c["eligible"] += 1
                        if kind == 2 and day > 4 and visible:
                            c["later_signals"] += seen_new
                            c["later_right"] += seen_new and pred < .5
                            c["later_static_right"] += seen_new and prior < .5
                            seen_new = True
                    if y == 2 or not live:
                        assert kind == 4 and l == m == -1
                        live = False
                        continue
                    assert y in (0, 1) and (visible or y == 0)
                    prob = (pred if not y else 1-pred) if visible else 1
                    old = (prior if not y else 1-prior) if visible else 1
                    close(l, -math.log(prob))
                    close(m, -math.log(old))
                    if b == 1 and visible:
                        c.update(signals=1, mixed=l, fixed=m, empty=math.log(2))
                    ll = ([.9, .1] if not y else [.1, .9]) if visible else [1, 1]
                    fixed = [v*x/old for v, x in zip(fixed, ll)]
                    for h, row in enumerate(post):
                        rate = (0, .25, 1)[h]
                        v0, v1 = (u*d/prob for u, d in zip(row, ll))
                        post[h] = [v0*(1-rate/2)+v1*rate/2, v1*(1-rate/2)+v0*rate/2]
                result = z[k+(b,)]
                assert tuple(result[11:14]) == (spent, estimates, quotes)
                assert result[10] == invoices and result[4]+result[6]+result[8] == loads
                if b == 1:
                    counts["lost_support"] += not live
                    continue
                control = z[k+(1,)]
                assert control[0] == result[0] and (any_change or control == result)
                name = "adaptive_" if b == 2 else "fixed_"
                counts[name+"fork"] += any_change
                delta = [a-b for a, b in zip(result, control)]
                for j, about in enumerate(("own", "other", "served", "peer_served", "late", "peer_late",
                                           "beaten", "peer_beaten", "cost", "peer_cost"), 1):
                    counts[name+about] += delta[j]
                counts[name+"better"] += delta[1] > delta[2]
                counts[name+"worse"] += delta[1] < delta[2]
        records.append(dict(profile=kind, outcomes=counts, signal=scored))
    return dict(panels=paid, results=records)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    print(json.dumps(summarize(sys.argv[1]), sort_keys=True))
