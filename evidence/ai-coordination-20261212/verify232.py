import sys
import json
from pathlib import Path
from dataclasses import replace
from collections import Counter, defaultdict
from math import sqrt, log

if not __debug__:
    raise RuntimeError("enable assertions")
# Use existing accepted decision records with their own rule and offer identities.
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parents[1] / "tools")]
from strategy_lab.visits import first_fork
import verify225 as v
import credit224 as c


def trees():
    obs = {tuple(i): data for i, *data in map(json.loads, (here / "visits225.jsonl").read_text().splitlines())}

    def arm(j, mask, label):
        key = j, mask, label
        d, t = v.parse(key, obs.get(key, v.standard(key))[:3])
        return replace(d, case=key[:2]), t

    stats = defaultdict(Counter)
    for j, mask, mode in v.states:
        if mode != 10:
            continue
        x, left = arm(j, mask, 10)
        y, right = arm(j, mask, 11)
        f = first_fork(x, left, y, right)
        reason = f.reason
        if reason == "allocation":
            common = left[:f.common]
            a = f.before.root
            b = f.after.root
            newer = right.index(f.after)
            if b not in {v0.root for v0 in common}:
                assert b > 8 and (f.common, newer) in ((3, 4), (15, 16))
                reason = "widening"
            else:
                def index(series, root, stop):
                    visits = [i for i in range(stop) if series[i].root == root]
                    values = [series[i].value for i in visits if series[i].accepted]
                    available = stop - visits[0] + 1
                    return sum(values) / len(values) + 45 * sqrt(log(available) / len(values))
                assert index(left, a, f.common) >= index(left, b, f.common)
                assert index(right, b, newer) >= index(right, a, newer)
                reason = "availability"
        elif reason in ("path", "support"):
            assert f.after.after == f.after.limit
        costs = sum(e.cost for e in y.entries if e.optional)
        old, new = [e.visits for e in x.entries], [e.visits for e in y.entries if not e.optional]
        stats[reason].update(pairs=1, prefix=f.common, cost=costs, paid=sum(y.spent), control=sum(x.spent),
                             opt_before=f.optional_paid, saved_before=f.prior_paid - f.ordinary_paid,
                             drop=sum(max(0, p-q) for p, q in zip(old, new, strict=True)),
                             gain=sum(max(0, q-p) for p, q in zip(old, new, strict=True)),
                             reallocated=x.winner.key != y.winner.key and not y.winner.optional,
                             elected=y.winner.optional)
    print({k: dict(l) for k, l in stats.items()})
    print("total", sum(stats.values(), Counter()))
    assert {k: r["pairs"] for k, r in stats.items()} == dict(
        widening=51, availability=10, path=9, support=38, stop=24)
    totals = sum(stats.values(), Counter())
    assert [totals[k] for k in ("prefix", "cost", "paid", "control", "drop", "gain", "reallocated", "elected")] == [
        1012, 2093, 12642, 12649, 260, 12, 8, 24]
    return stats


def panels():
    old = {c.key(t): c.base(t) for t in c.lines('draws223.jsonl')}
    active = {t['key']: c.restored(old[t['key']], t['active']) for t in c.lines('credit224.jsonl')}
    a, b = active['omit-8'], active['roots-8']

    source = next(row for row in c.lines('original221.jsonl') if row["index"] == 8)
    assert (source["country"], source["turn"]) == ("rus", 31)
    ids = [{row[0]: row[-1] for row in arm["roots"] if row[2] and not row[3]} for arm in source["arms"]]
    assert len(set(ids[0].values())) == len(ids[0]) == len(ids[1]) == 12
    assert set(ids[0].values()) == set(ids[1].values())

    def identity(q, added):
        phase, root, draw, start, stop, cap, reuse, score, ok, shared, returned = q
        assert shared == -1
        return phase, ids[added][root], draw, stop - start, reuse, score, ok, returned

    before = [identity(q, False) for q in a[2]]
    after = [identity(q, True) for q in b[2] if q[1] != 8]
    assert (a[1], b[1]) == (4, 3)
    assert len(after) == 26 and after[:-1] == before[:25]
    assert all(x[6] for x in after[:-1]) and not after[-1][6]
    assert before[25][:3] == after[-1][:3] and before[25][6]
    extra = [q[4] - q[3] for q in b[2] if q[1] == 8]
    assert extra == [1, 2, 2, 5, 5] and a[2][23][4] == 69 and b[2][-3][4] == 84
    cost = [q[3] for q in before[24:26]]
    assert cost == [9, 6] and 84 + sum(cost) == 99
    print("common prefix before cut", len(after)-1, "optional paid", sum(extra),
          "same observed ordinary charges would require", 84 + sum(cost))


if __name__ == "__main__":
    trees()
    panels()
