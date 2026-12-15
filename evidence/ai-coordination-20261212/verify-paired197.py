"""Replay arithmetic on completed panels only. Never change the budget or the selected plans."""
import argparse
from collections import Counter
from fractions import Fraction as Q
from itertools import combinations, product
from math import prod
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("enable checks")
here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("report", type=Path, nargs="?", default=here)
parser.add_argument("--export", type=Path)
parser.add_argument("--exhaustive", action="store_true")
args = parser.parse_args()
report = args.report.resolve()
sys.argv = [sys.argv[0], str(report)]
repo = report.parents[1]
sys.path[:0] = [str(report), str(repo/"tools"), str(repo/"examples/fair")]
from strategy_lab.continuation import Estimate, Objective, WorldSet
from strategy_lab.paired_bounds import PairBand, paired_bounds
from paid192 import panels
from sample import load_days
from market import Market, menu, reserve, reply, assignments

more = json.loads((here / "panels197.json").read_bytes())


def emit(stream, rows, weight, c, result):
    if stream is None:
        return
    n = len(rows)
    print(n, weight.numerator, weight.denominator, c, file=stream)
    for r in rows:
        print(r.a_low, r.a_high, r.b_low, r.b_high, r.delta_low, r.delta_high, file=stream)
    for side, e in ((-1, result.minimum), (1, result.maximum)):
        a, b = e.relaxed.a, e.relaxed.b
        print(side*(sum(a)-sum(b)), side*(sum(sorted(a*4)[:n])-sum(sorted(b*4)[:n])),
              side*(e.outer-c), side*(e.witness.integer-c), len(e.thresholds), file=stream)
        for t, tau in e.thresholds:
            print(t, tau, file=stream)


def evaluate(rows, w, c, scope, stream):
    panel = WorldSet(scope, "recorded viewer", "paid horizon", tuple(range(len(rows))))
    result = paired_bounds(panel, enumerate(rows), w, adjustment=c, split_limit=0)
    emit(stream, rows, w, c, result)
    return result


def native():
    history = runpy.run_path(str(report / "verify-requests194.py"))
    data = history["load"]()
    groups = history["equivalence"](data)
    old = {j: (cost, win, rows) for j, cost, win, rows in panels()}
    for j, tag, turn, seat, *_, arms in data["rows"]:
        cost, win, prior = old.pop(j)
        eligible = {i: (g, Q(w), c, score, tuple(values)) for i, g, w, c, score, values in prior}
        if arms:
            arm = arms[-1]
            receipt = history["check"](j, arm, groups[j], True)[0]
            cost = arm[1][0]
            scores = {r[0]: r[4] for r in arm[2]}
            assert arm[1][-1] == win and set(receipt.eligible) == set(eligible)
        choices = {}
        for i, (g, w, c, score, values) in eligible.items():
            if j in groups:
                g = groups[j][i]
            if arms:
                extended = tuple(receipt.values[i])
                assert extended[:len(values)] == values
                score, values = scores[i], extended
            choices[i] = g, w, c, score, values
        yield ("country", j, tag, turn, seat), cost, win, choices
    assert not old


def shipment():
    for name, seed, view, state, spent, winner, entries in more["dispatch"]:
        choices, physical = {}, {}
        for load, carrier, fee, base, score, freight, after, values in entries:
            assert (load == 0 and carrier == -1 and fee == 0 or
                    load > 0 and carrier in (0, 1) and fee == 1 + (view+load+carrier) % 3)
            assert 0 <= fee <= 3 and after != state
            assert physical.setdefault(load, (base, freight, after)) == (base, freight, after)
            choices[load, carrier] = load, Q(1, 4), -fee, score, tuple(values)
        assert len(entries) == len(choices)
        yield ("ship", name, seed, view, state), spent, tuple(winner), choices


def masked(records, stream):
    stats = Counter()
    examples = []
    for scope, cost, winner, choices in records:
        assert 0 < cost <= 96
        n, = {len(r[-1]) for r in choices.values()}
        w, = {r[1] for r in choices.values()}
        assert choices[winner][3] == max(v[3] for v in choices.values())
        stats.update(decisions=1, nodes=cost, draws=n, entries=len(choices))
        panel = WorldSet(scope, "recorded", "fixed", tuple(range(n)))
        for _, _, c, score, values in choices.values():
            est = Estimate.evaluate(panel, Objective(w, c), enumerate(values), recorded=score)
            assert est.rounded + c == score
        same = True
        for (i, (g, _, c, a, x)), (j, (h, _, d, b, y)) in combinations(choices.items(), 2):
            stats["pairs"] += 1
            fixed = [PairBand(u, u, v, v, u-v, u-v) for u, v in zip(x, y, strict=True)]
            result = evaluate(fixed, w, c-d, scope, stream)
            assert result.minimum.outer == result.maximum.outer == a-b
            if g != h:
                same = False
                stats.update(abstain=1, identical_samples=x == y)
                continue
            assert x == y and a-b == c-d
            # Hide column zero. No right to equality comes from seeing x == y.
            # The domain proof, not the completed samples, supplies the band.
            lo, hi = -(2**31), 2**31-1
            linked = [PairBand(lo, hi, lo, hi, 0, 0), *fixed[1:]]
            apart = [PairBand(lo, hi, lo, hi, lo-hi, hi-lo), *fixed[1:]]
            tight = evaluate(linked, w, c-d, scope, stream)
            loose = evaluate(apart, w, c-d, scope, stream)
            assert loose.minimum.outer < 0 < loose.maximum.outer
            assert tight.minimum.outer == tight.maximum.outer == c-d
            stats.update(certified=1, tie=a == b, involves_winner=winner in (i, j))
        if same:
            examples.append(scope[1:3])
    print("conditional on fixed support", dict(stats), "one projection", len(examples), examples[:4])
    return stats, examples


def plans():
    saved = json.loads((report / "paid190.json").read_bytes())["fair"]
    days = load_days()
    for (scope, cost, winner, offers), (name, wages, cash, actions) in zip(saved, more["fair"], strict=True):
        assert scope == [name, wages, cash] and 0 < cost <= 96
        market = Market(name, cash, tuple(wages), days[name])
        plans = []
        key = (name, tuple(wages), cash)
        for row, arm, offer in zip(offers, actions, menu(market), strict=True):
            i, group, weight, adjustment, score, values = row
            stall, fee, accepted, crew = arm
            assert (i, group, weight, adjustment) == (len(plans), len(plans), "1/4", 0)
            assert (stall, fee) == (offer.stall, offer.fee)
            booking = reserve(market, offer)
            selectors, cases = {}, []
            for day, ok, worker, payoff in zip(market.prior, accepted, crew, values, strict=True):
                notice = reply(booking, day)
                assert ok == notice.accepted and worker in assignments(market, notice)
                assert worker == selectors.setdefault(notice.signal, worker)
                active = {x for x in (stall if ok else 0, worker) if x != 0}
                total = sum(day.sales[x-1] for x in active)
                total -= booking.posting + (fee if ok else 0) + (wages[worker-1] if worker else 0)
                assert total * 24 == payoff
                cases.append((total, active))
            assert fair_score(tuple(t for t, _ in cases)) == score
            plans.append(cases)
        assert offers[winner][4] == max(r[4] for r in offers)
        yield key, cost, winner, market.prior, plans


def fair_score(v):
    # Six equal masses, unit 24, weight 1/4. The lowest two have
    # respective tail mass 2/3 and 1/3. This is exact in the original units.
    x, y = sorted(v)[:2]
    return 3 * sum(v) + 4 * x + 2 * y


def revenues(days, a, b):
    cells, choices = [], []
    for day, (left, first), (right, second) in zip(days, a, b, strict=True):
        # Each stall may face a unit correction of either sign after all
        # choices. The same stall has the same sales under either policy.
        rates = [range(-int(y > 0), 2) for y in day.sales]

        def amount(t, stalls):
            return sum(t[i-1] for i in stalls)

        xy = {(left + amount(z, first), right + amount(z, second)) for z in product(*rates)}
        lo, hi = zip(*xy)
        d = [v-u for v, u in xy]
        col = PairBand(min(lo), max(lo), min(hi), max(hi), min(d), max(d))
        # Check exact realizability, not just containment, for this adapter.
        assert xy == {(x, y) for x in range(col.a_low, col.a_high+1)
                      for y in range(col.b_low, col.b_high+1) if col.delta_low <= x-y <= col.delta_high}
        cells.append(col)
        choices.append(xy)
    return cells, choices


def market(stream, exhaustive):
    stats = Counter()
    examples = []
    for scope, cost, winner, days, policies in plans():
        stats.update(decisions=1, nodes=cost, entries=len(policies))
        for i, j in combinations(range(len(policies)), 2):
            pair = policies[i], policies[j]
            boxes, menus = revenues(days, *pair)
            result = evaluate(boxes, Q(1, 4), 0, scope, stream)
            lower = 24 * result.minimum.relaxed.continuous
            upper = 24 * result.maximum.relaxed.continuous
            # This adapter uses 24 units per coin. The continuous witnesses
            # are integral in coins and the native objective is exact at 24.
            for target, edge in ((lower, result.minimum), (upper, result.maximum)):
                left, right = edge.relaxed.a, edge.relaxed.b
                assert all(uv in menu for uv, menu in zip(zip(left, right), menus, strict=True))
                assert target == fair_score(left) - fair_score(right)
            if exhaustive:
                lo, hi = None, None
                for points in product(*menus):
                    a, b = zip(*points)
                    diff = fair_score(a) - fair_score(b)
                    if lo is None or diff < lo:
                        lo = diff
                    if hi is None or diff > hi:
                        hi = diff
                assert lo == lower and hi == upper
            minus = fair_score([t.a_low for t in boxes]) - fair_score([t.b_high for t in boxes])
            plus = fair_score([t.a_high for t in boxes]) - fair_score([t.b_low for t in boxes])
            assert minus <= lower <= upper <= plus
            was = minus > 0 or plus < 0
            strict = lower > 0 or upper < 0
            nominal = [fair_score(tuple(x for x, _ in p)) for p in pair]
            assert lower <= nominal[0] - nominal[1] <= upper
            if strict and not was:
                examples.append([scope, i, j, nominal, [minus, plus], [int(lower), int(upper)]])
            stats.update(pairs=1, distinct=prod(map(len, menus)), separate_width=plus-minus,
                         paired_width=int(upper-lower), tighter=lower > minus or upper < plus,
                         separate_strict=was, paired_strict=strict, reverse=lower < 0 < upper,
                         tie_only=lower == upper == 0, winner_involved=winner in (i, j) and strict and not was)
    print("fixed policies under revised receipts", dict(stats), "new strict", len(examples))
    print("examples", examples[:2])
    return stats


def check(stream=None, exhaustive=False):
    a, unique = masked(native(), stream)
    b, _ = masked(shipment(), stream)
    c = market(stream, exhaustive)
    assert a["decisions"] == 293 and a["entries"] == 773 and a["nodes"] == 21865 and a["draws"] == 2176
    assert {row[0] for row in unique} == {34, 400, 425}
    assert b["decisions"] == 127 and b["nodes"] == 10496 and b["draws"] == 865
    assert (a["pairs"], a["certified"], a["tie"], a["identical_samples"]) == (667, 33, 33, 71)
    assert (b["pairs"], b["certified"], b["tie"], b["identical_samples"]) == (167, 76, 0, 2)
    assert c["pairs"] == 792 and c["distinct"] == 14851872
    assert (c["separate_strict"], c["paired_strict"], c["tighter"], c["reverse"]) == (372, 622, 594, 138)
    assert (c["separate_width"], c["paired_width"], c["winner_involved"]) == (64068, 23506, 143)


if __name__ == "__main__":
    if args.export:
        with args.export.open("x", encoding="ascii", newline="\n") as f:
            check(f, args.exhaustive)
    else:
        check(exhaustive=args.exhaustive)
