"""Recompute equivalence, cost, accepted samples and advancement per root without game files."""
import hashlib
import json
from collections import Counter
from itertools import combinations
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("enable checks")
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]) if len(sys.argv) > 1 else local
sys.path[:0] = [str(local), str(base), str(base.parents[1] / "tools")]
from paid192 import panels
from strategy_lab.batches import Charge, Batch, integer_risk, ledger
from strategy_lab.competition import Decision, Entry


def load():
    d = json.loads((local / "requests194.json").read_bytes())
    assert d["trials"] == [103, 116, 79, 90, 11]
    for field, source in (("source", "paid190.json"), ("correction", "charges192.json")):
        assert d[field] == hashlib.sha256((base / source).read_bytes()).hexdigest()
    return d


def projected(d, context):
    x, units, _ = d
    s, mission, target, priority, gold, industry = x[:6]
    if s not in context or context[s][-1]:
        return d
    g, i, leader, merit, _ = context[s]
    support = min(28, max(0, min(g, gold)) // 6 + max(0, min(i, industry)) // 2)
    bonus = (merit if leader >= 0 else 0) // (2 if units or priority >= 60 else 4)
    return [s, mission, target, units, support, bonus]


def equivalence(d):
    inputs, stats = {}, Counter()
    for j, officers, orders, links in d["orders"]:
        context = dict(officers)
        assert len(context) == len(officers) and j not in inputs
        groups = {i:[projected(x, context) for x in detail] for i, detail, _ in orders}
        assert len(groups) == len(orders)
        expected = []
        for (a, x, p), (b, y, q) in combinations(orders, 2):
            assert a < b
            stats["pairs"] += 1
            if groups[a] == groups[b]:
                assert p == q
                expected.append([a, b])
                stats.update(aliases=1, new=int(x != y))
            elif (j, a, b) in ((257, 0, 8), (381, 0, 8), (416, 0, 8)):
                assert p != q and [r[:-1] for r in groups[a]] == [r[:-1] for r in groups[b]]
                stats["officer"] += 1
        assert expected == links
        inputs[j] = groups
    assert len(inputs) == 116 and stats == Counter(pairs=5584, aliases=122, new=121, officer=3)
    return inputs


def check(j, arm, inputs, finish):
    signature, metrics, rows, costs, panels = arm
    paid, s, deep, final, count, winner = metrics
    assert paid == s + deep + final <= 96
    entries = tuple(Entry(i, stage, visits, bill, i == winner, bool(probe))
                    for i, stage, visits, bill, *rest, probe in rows)
    records = [Charge(*r) for r in costs]
    batches = [Batch(*b) for b in panels]
    decision = Decision(j, 96, (s, deep, final), sum(t.stage == 3 for t in entries), count, entries)
    assert inputs.keys() == {e.key for e in entries}
    result = ledger(decision, records, batches, projections=inputs, finish_started=finish)
    assert result.depth == 4 and result.draws[1] == count and not result.unused_upgrade_cost
    ratings = {}
    for i, stage, visits, bill, score, first, average, tail, probe in rows:
        assert integer_risk(result.values[i]) == (average, tail)
        if i in result.eligible:
            ratings[i] = score, first
    assert ratings[winner] == max(ratings.values())
    complete = {(b.stage, b.draw) for b in batches if b.complete}
    trace = [(t.stage, t.root, t.draw, t.value) for t in records if t.stage == 0 or (t.stage, t.draw) in complete]
    count_shared = sum(t.shared_from is not None for t in records)
    return result, trace, ratings, count_shared


def optional(d):
    old = json.loads((base / "wide185.json").read_bytes())
    expected = {m for k, m, t, _, r in old["rows"]
                if old["inputs"][k] == "gbr-4225648176-01_r12_s10251" and m and t == 11
                and r[1] & (1 << 5) and r[1] & (1 << 8)}
    assert len(expected) == len(d["optional"]) == 330
    assert {m for m, x, y in d["optional"] if x == y and len(x) == 64} == expected

def audit(d):
    optional(d)
    inputs = equivalence(d)
    previous = {j:(cost, winner, {r[0]:r for r in entries}) for j,cost,winner,entries in panels()}
    corrections = json.loads((base / "release186.json").read_bytes())["stored"]
    released = {r[0] for r in corrections}
    paths = json.loads((base / "admission185.json").read_bytes())["rows"]
    totals = [Counter() for _ in range(3)]
    incomplete = [[], [], []]
    at_prefix = Counter()
    single_group = set()
    assert len(previous) == len(d["rows"]) == 293
    assert set(previous) == {r[0] for r in d["rows"]}
    assert sum(bool(r[-1]) for r in d["rows"]) == d["trials"][2]
    for j, tag, turn, seat, metrics, lost, length, arms in d["rows"]:
        paid, winner, old = previous[j]
        assert paid == metrics[0] == sum(metrics[1:4]) and winner == metrics[5]
        assert all(len(r[-1]) == metrics[4] for r in old.values())
        if arms:
            assert len(arms) == 3 and all(a[0] == arms[0][0] for a in arms)
            assert arms[0][1] == metrics and not lost
            # Keep 185's original cap except for the rows replaced at 186.
            finish = paths[j][0] in released
            a, b, c = [check(j, arm, inputs[j], i != 0 or finish) for i, arm in enumerate(arms)]
            assert {k:list(a[0].values[k]) for k in a[0].eligible} == {k:r[-1] for k,r in old.items()}
            assert {k:t[0] for k,t in a[2].items()} == {k:r[-2] for k,r in old.items()}
            assert len(a[1]) == length and a[1] == c[1][:length]
            assert a[0].eligible == c[0].eligible
            assert all(p == 4 for p,*_ in c[1][length:])
            # No rejected draw precedes this boundary.
            prefix_bill = arms[2][3][length - 1][4]
            assert prefix_bill <= paid
            at_prefix.update(before=paid, after=prefix_bill,
                             additional=arms[2][1][0]-prefix_bill, saved=paid>prefix_bill)
            if all(inputs[j][i] == inputs[j][winner] for i in old):
                single_group.add(j)
        for i, t in enumerate(totals):
            m, unused, n, shared = metrics, lost, length, 0
            finalists = set(old)
            if arms:
                m = arms[i][1]
                assert m[-1] == winner
                log, trace, _, shared = (a, b, c)[i]
                unused, n, finalists = log.incomplete_cost, len(trace), set(log.eligible)
            if unused:
                incomplete[i].append(j)
            t.update(paid=m[0], screen=m[1], deep=m[2], final=m[3], rounds=m[4],
                     longer=m[4] > metrics[4], shorter=m[4] < metrics[4], failed=unused,
                     added=len(finalists-set(old)), removed=len(set(old)-finalists),
                     members=len(finalists), accepted=n, shared=shared)
    assert at_prefix == Counter(before=6009, after=5281, additional=1071, saved=69)
    assert single_group == {34, 400, 425}
    assert [t["accepted"] for t in totals] == [9995, 10606, 10581]
    assert set(incomplete[2])-set(incomplete[0]) == {79, 259}
    assert [len(v) for v in incomplete] == [9, 11, 11]
    assert [t["paid"] for t in totals] == [21522, 21846, 21865]
    assert [t["rounds"] for t in totals] == [1955, 2095, 2176]
    assert [t["members"] for t in totals] == [773, 784, 773]
    assert [t["failed"] for t in totals] == [202, 244, 244]
    assert totals[1]["shorter"] == 3 and not totals[2]["shorter"]
    assert not totals[2]["added"] and not totals[2]["removed"]
    return totals


if __name__ == "__main__":
    for label, result in zip(("baseline", "unguarded", "current"), audit(load()), strict=True):
        print(label, dict(result))
