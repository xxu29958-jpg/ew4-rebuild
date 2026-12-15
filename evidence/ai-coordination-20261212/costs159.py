"""Offline cost sensitivity, joint restrictions and root loss on paid panels.

An extra cost hits the selected row in exactly one column at a time.
This is a counterfactual on scores, not a change to play or to the world law.
"""
from collections import Counter
from fractions import Fraction as Q
from itertools import combinations
from pathlib import Path
import json
import subprocess
import sys

from panels157 import saved, fixtures, score
from strategy_lab.continuation import WorldSet
from strategy_lab.prices import PriceCurve, Exposure
from strategy_lab.recourse import Decision, Branch, RecourseTree

if not __debug__:
    raise RuntimeError("checks required")


def interaction(rows, counts):
    # Two equality restrictions applied to a common pool. The full row may
    # change inside each comparison. Do not infer causation from an attribute.
    top = max(r[0] for r in rows.values())
    root = False
    for i, j in combinations(range(5), 2):
        keys = {(r[5][i], r[5][j]) for r in rows.values()}
        for x, y in keys:
            a = {k for k, r in rows.items() if r[5][i] == x}
            b = {k for k, r in rows.items() if r[5][j] == y}
            if len(a) == len(rows) or len(b) == len(rows):
                continue
            def best(group):
                return max(rows[k][0] for k in group)
            conflict = min(best(a), best(b)) - best(a & b)
            excluded = top - best(a | b)
            assert conflict - excluded == best(a) + best(b) - best(a & b) - top
            counts["supported_checks"] += 1
            counts["negative"] += conflict < excluded
            counts["positive"] += conflict > excluded
            counts["both_costs_positive"] += min(conflict, excluded) > 0
            counts["same_subset"] += a == b
            if a != b:
                counts["negative_distinct_sets"] += conflict < excluded
            root |= min(conflict, excluded) > 0
    counts["both_costs_present_cases"] += root


def trial(rows, selected, counts, queries):
    n = len(rows[selected][4])
    w = rows[selected][1]
    assert all(len(row[4]) == n and row[1] == w for row in rows.values())
    # World IDs are only local to this exact immutable candidate table.
    scope = WorldSet(tuple(rows.items()), "fixed-view", ("matched", w), tuple(range(n)))
    units = {i: tuple(y + r[3] - r[2] for y in r[4]) for i, r in rows.items()}
    tree = RecourseTree(Decision("root", tuple((i, tuple(Branch(1, y) for y in members))
                                                for i, members in units.items())), weight=w)
    def exact(v):
        return (1-w)*Q(sum(v), n) + w*Q(sum(sorted(v)[j//4] for j in range(n)), n)
    raw = {i: exact(x) for i, x in units.items()}
    for i in rows:
        assert tree.loss({"root": i}).total == max(raw.values()) - raw[i]
        counts["scalar_losses"] += 1
    if len(rows) < 2:
        counts["single"] += 1
        return
    alt = max(raw[i] for i in rows if i != selected)
    comparator = max(row[0] for i, row in rows.items() if i != selected)
    actual = rows[selected]
    charges = set()
    integer_limits = set()
    for j in range(n):
        def deduct(x, price):
            return tuple(y - price*(i == j) for i, y in enumerate(x))
        def passes(c):
            return score(actual, deduct(actual[4], c)) >= comparator
        # The engine audit uses the original signed truncations and one
        # plan-level adjustment. Bracket the last acceptable integral cost.
        lo, hi = 0, 1
        assert passes(lo)
        while passes(hi):
            hi *= 2
            assert hi < 10**6
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if passes(mid):
                lo = mid
            else:
                hi = mid
        assert passes(lo) and not passes(lo + 1)
        integer_limits.add(lo)
        risk = (Q(1, 4) - w) / Q(45, 1000)
        queries.append((n, comparator, actual[0], risk.numerator, risk.denominator, actual[2],
                        actual[3], j, lo, *actual[4]))
        curve = PriceCurve(scope, (Exposure(k, 1, y, k == j)
                                  for k, y in enumerate(units[selected])), weight=w)
        cap = curve.affordable(alt)
        counts["columns"] += 1
        if cap is None:
            assert raw[selected] < alt
            counts["continuous_already_lost"] += 1
            continue
        t = cap.high
        assert t is not None and t >= 0
        assert exact(deduct(units[selected], t)) == alt == curve.at(t)
        assert exact(deduct(units[selected], t + 1)) < alt
        charges.add(t)
        counts["strict_mismatch"] += int(t) != lo
        counts["fractional_too_high"] += int(t) > lo
        counts["fractional_too_low"] += int(t) < lo
    counts["continuous_variable"] += len(charges) > 1
    counts["integral_variable"] += len(integer_limits) > 1
    counts["unavailable_cap"] += not charges
    counts["root_cases"] += 1


def review(payload):
    queries = []
    counts = Counter()
    for _, selected, rows in payload:
        interaction(rows, counts)
        trial(rows, selected, counts, queries)
    raw = ''.join(' '.join(map(str, row)) + '\n' for row in queries)
    run = subprocess.run([executable], input=raw.encode(), capture_output=True, check=True, timeout=60)
    size, different, ambiguous = map(int, run.stdout.split())
    assert size == len(queries) == counts['columns']
    counts['native_cap_differences'] = different
    counts['unresolved_preference'] = ambiguous
    return dict(counts)


if __name__ == "__main__":
    destination, executable, *paths = map(Path, sys.argv[1:])
    result = {label: review(items) for label, items in saved(*paths[:4])}
    if len(paths) == 5:
        result["external"] = review(fixtures(paths[4]))
    with destination.open("x", encoding="utf8", newline="\n") as f:
        json.dump(result, f, indent=2)
        f.write("\n")
    print(result)
