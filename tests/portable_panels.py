"""An independent small-domain enumeration of paired, paid panel logs."""
from collections import defaultdict
from dataclasses import replace
from itertools import product
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.panels import Bounds, Panel, Prefix, compare_prefixes


def schedule(remaining, draws, gate):
    for i, (charges, extra) in enumerate(draws):
        if remaining < gate:
            return i, "gate"
        if sum(charges) + extra > remaining:
            return i, "failed"
        remaining -= sum(charges)
    return len(draws), "limit"


class PaidPanels(unittest.TestCase):
    def setUp(self):
        self.fixed = Panel("s", "r", ("x", "y"), 96, 3, 18, "exact", 13)
        self.probe = replace(self.fixed, completion="probe", item_cap=None)

    def test_known_recovery_does_not_predict_the_tail(self):
        one = Prefix(self.fixed, 26, ((5, 5),), "gate")
        two = Prefix(self.fixed, 17, (), "gate")
        self.assertEqual(compare_prefixes(one, two), Bounds(1, (1, 1), (0, 2)))
        seq = (((5, 5), 0), ((5, 5), 0), ((13, 13), 0))
        self.assertEqual((schedule(26, seq, 0)[0], schedule(17, seq, 0)[0]), (2, 1))

    def test_equal_cost_and_probe(self):
        a = Prefix(self.probe, 22, ((8, 8),), "gate")
        b = Prefix(self.probe, 16, (), "gate")
        self.assertEqual(compare_prefixes(a, b), Bounds(1, (0, 1), (0, 3)))
        for model, high in (("probe", 1), ("exact", 1), ("either", 2)):
            p = replace(self.probe, completion=model)
            gap = compare_prefixes(Prefix(p, 4, (), "gate"), Prefix(p, 2, (), "gate"))
            self.assertEqual(gap, Bounds(0, (0, 0), (0, high)))

    def test_failed_attempt_is_paid(self):
        a = Prefix(self.probe, 19, ((9, 9),), "gate")
        b = Prefix(self.probe, 18, (), "failed", 18)
        self.assertEqual((b.before_stop, b.balance), (18, 0))
        self.assertEqual(compare_prefixes(a, b), Bounds(1, (0, 0), (1, 1)))
        with self.assertRaises(ValueError):
            replace(b, stop="gate")
        with self.assertRaises(ValueError):
            compare_prefixes(replace(a, panel=self.fixed), replace(b, panel=self.fixed))
        with self.assertRaises(ValueError):
            Prefix(self.fixed, 26, (), "failed", 26)

    def test_reject_not_comparable(self):
        a = Prefix(self.probe, 29, ((7, 8),), "gate")
        b = replace(a, available=28)
        for changed in (dict(order=("y", "x")), dict(stream="r2"), dict(scenario="t"),
                        dict(gate=20), dict(budget=97), dict(rounds=4), dict(completion="either")):
            with self.assertRaises(ValueError):
                compare_prefixes(a, replace(b, panel=replace(b.panel, **changed)))
        with self.assertRaises(ValueError):
            compare_prefixes(a, replace(b, charges=((8, 7),)))
        for row in ((1, 0), (0, 15), (7,), (7, True)):
            with self.assertRaises(ValueError):
                replace(a, charges=(row,))
        with self.assertRaises(ValueError):
            replace(a, panel=self.fixed, charges=((1, 14),))
        with self.assertRaises(ValueError):
            replace(self.probe, order=("x", "x"))
        with self.assertRaises(ValueError):
            replace(self.probe, stream="")
        with self.assertRaises(ValueError):
            compare_prefixes(b, a)

    def test_gate_can_exceed_price_cap(self):
        p = Panel("input", "seed", ("east", "west"), 96, 4, 18, "probe", 7)
        two = Prefix(p, 17, (), "gate")
        one = Prefix(p, 2, (), "gate")
        # A 14-unit maximum cannot stop an attempt from 17. Two units
        # never suffice for the two cheapest items and their final probe.
        self.assertEqual(compare_prefixes(two, one), Bounds(0, (0, 0), (1, 4)))
        with self.assertRaises(ValueError):
            Prefix(p, 18, (), "failed", 18)
        with self.assertRaises(ValueError):
            replace(p, gate=97)
        fixed = replace(p, item_cap=1, rounds=5, completion="exact")
        self.assertEqual(compare_prefixes(Prefix(fixed, 8, (), "gate"),
                                          Prefix(fixed, 5, (), "gate")).ideal_gap, (2, 2))
        # The short path can finish every unseen round. No difference
        # is possible despite a positive balance offset.
        short = replace(fixed, rounds=2)
        self.assertEqual(compare_prefixes(Prefix(short, 8, (), "gate"),
                                          Prefix(short, 5, (), "gate")).ideal_gap, (0, 0))

    def test_exhaustive_three_draws(self):
        for cap, gate in ((3, 4), (2, 5), (1, 6)):
            self.compare_enumeration(cap, gate)

    def compare_enumeration(self, cap, gate):
        for rule in ("exact", "probe", "either"):
            p = Panel("input", "seed", ("east", "west"), 6, 3, gate, rule, cap)
            prices = [((max(1, c-cap), min(cap, c-1)), g) for c in range(2, 2*cap+1) for g in (0, 1)
                      if not ((rule == "exact" and g) or (rule == "probe" and c == 2 and not g))]
            for a in range(7):
                for b in range(a+1):
                    values = defaultdict(set)
                    for seq in product(prices, repeat=p.rounds):
                        n, x = schedule(a, seq, p.gate)
                        j, y = schedule(b, seq, p.gate)
                        u, _ = schedule(a, seq, 0)
                        v, _ = schedule(b, seq, 0)
                        rows = tuple(row for row, _ in seq[:n])
                        values[rows, j, x, y].add((min(v, n)-j, u-v))
                    for (rows, j, x, y), possible in values.items():
                        out = compare_prefixes(Prefix(p, a, rows, x), Prefix(p, b, rows[:j], y))
                        h, gap = zip(*possible)
                        self.assertEqual(out, Bounds(len(rows)-j, (min(h), max(h)), (min(gap), max(gap))))


if __name__ == "__main__":
    unittest.main()
