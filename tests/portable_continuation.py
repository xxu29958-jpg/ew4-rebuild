"""Small exact checks of hierarchical choice and observed settlement."""
from dataclasses import replace
from fractions import Fraction as Q
from itertools import permutations
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.batches import integer_risk
from strategy_lab.continuation import (Estimate, Fork, MissingReturn, Objective, Segment, WorldSet,
                                       compare, conditional_values, substitution)
from strategy_lab.commitments import Posting, reconcile


def value(*samples, obj=Objective(Q(1, 2))):
    p = WorldSet("fixture", "current", "same clock", tuple(range(len(samples))))
    return Estimate.evaluate(p, obj, enumerate(samples))


class JointValue(unittest.TestCase):
    def test_clock(self):
        a, b, c = Segment(4, Q(1, 2)), Segment(-2, Q(2, 3)), Segment(3, Q(1, 4))
        self.assertEqual(a.then(b).then(c), a.then(b.then(c)))
        self.assertEqual(a.then(Segment()).then(b), a.then(b))
        self.assertEqual(a.then(b).value(6), 5)
        self.assertEqual(a.innovation(1, 3) + a.discount * b.innovation(3, 6), 4)
        self.assertNotEqual(a.then(b), b.then(a))
        with self.assertRaises(ValueError):
            a.value(None)
        with self.assertRaises(ValueError):
            Segment(0, -1)

    def test_crossing(self):
        a, b = value(0, 4, 4, 4), value(3, -1, 4, 4)
        gap = compare(a, b)
        self.assertEqual((gap.fixed_mass, gap.tail_change, gap.total), (Q(5, 4), -2, -1))
        self.assertEqual(compare(b, a).total, 1)
        self.assertEqual(value(2, 2, 3, 8, 9).mass, (Q(1, 2), Q(1, 2), 0, 0, 0))
        for v in permutations(range(5)):
            item = Estimate.evaluate(replace(a.panel, worlds=v), a.objective,
                                     [(i, [3, 2, 2, 8, 9][i]) for i in v])
            self.assertEqual(compare(item, value(3, 2, 2, 8, 9)).total, 0)

    def test_weight_and_clamp(self):
        a = value(0, 100, 100, 100, obj=Objective(Q(15, 100)))
        b = value(10, 110, 110, 110, obj=Objective(Q(40, 100)))
        gap = compare(a, b)
        self.assertEqual((gap.fixed_mass, gap.preference, gap.total), (10, Q(-75, 4), -9))
        a = value(7, obj=Objective(0, 5, -10, 10))
        b = value(9, obj=Objective(0, 1, -10, 10))
        gap = compare(a, b)
        self.assertEqual((gap.total, gap.saturation, gap.adjustment), (0, 2, -4))
        x, y = value(0, 1, 1, 1, 1), value(-1, 0, 2, 2, 2)
        self.assertGreater(x.raw, y.raw)
        self.assertLess(x.score, y.score)
        self.assertEqual(value(-1, 0, 0, 0).score, -1)
        self.assertEqual(value(0, 0, 1, 2, 2).score, 1)
        self.assertEqual(value(-1, -1, 0, 1, 1).score, -1)
        self.assertEqual(value(-1, 0, 0, 0, 0).score, 0)

    def test_local_preference_can_reverse(self):
        self.assertLess(value(0, 40).score, value(16, 16).score)
        self.assertGreater(value(-100, -100, 0, 40).score, value(-100, -100, 16, 16).score)
        # Mean innovations are not unbiased updates to a risk-adjusted score.
        v = value(0, 0, 10, 10)
        self.assertEqual(v.mean - v.raw, Q(5, 2))

    def test_joint_and_conditional(self):
        keep = value(10, 0, 20, 20)
        left = value(2, 0, 32, 20)
        right = value(2, 0, 20, 32)
        both = value(-6, 0, 32, 32)
        self.assertEqual([compare(keep, p).total for p in (left, right, both)], [1, 1, -2])
        self.assertEqual(compare(keep, left).total + compare(left, both).total, -2)
        opposite = [value(*v).score for v in ((0, 20, 0, 20), (10, 4, 0, 20),
                                              (0, 20, 10, 4), (10, 4, 10, 4))]
        self.assertEqual(opposite, [5, 4, 4, 6])
        rows = [(0, ("stay", "none"), keep), (1, ("go", "a"), left),
                (2, ("go", "b"), right), (3, ("go", "joint"), both)]
        book = conditional_values(rows)
        self.assertEqual(book[()].witnesses, (1, 2))
        self.assertEqual(book[("go",)].score, book[()].score)
        self.assertEqual(book[("go", "joint")].score, 4)
        self.assertIsNone(book.get(("wait",)))
        self.assertEqual(conditional_values([]), {})
        with self.assertRaises(ValueError):
            conditional_values(rows + rows)
        with self.assertRaises(ValueError):
            conditional_values(rows + [(4, ("stay", "x"), value(0, 40))])

    def test_support(self):
        a = value(11, 12, 0)
        b = value(9, 14, 0)
        history = [(0, "seen"), (1, "seen"), (2, None)]
        changes = [(0, Fork(Segment(10, Q(1, 2)), 2, -2, "x", "y")),
                   (1, Fork(Segment(10, Q(1, 2)), 4, 8, "x", "y"))]

        def call(dest=b, rows=changes, unchanged=True):
            return substitution(a, dest, history, "seen", rows, unchanged_policy=unchanged)

        self.assertEqual(call(), compare(a, b))
        for row in (replace(changes[1][1], old_action="z"), replace(changes[1][1], new_action="z"),
                    replace(changes[1][1], original=2), replace(changes[1][1], replacement=6)):
            with self.assertRaises(ValueError):
                call(rows=[changes[0], (1, row)])
        for rows in ([], changes[:-1], changes + [changes[0]]):
            with self.assertRaises(ValueError):
                call(rows=rows)
        for change in (dict(scope="other"), dict(view="other"), dict(protocol="other")):
            with self.assertRaises(ValueError):
                call(replace(b, panel=replace(b.panel, **change)))
        with self.assertRaises(ValueError):
            call(value(9, 14, 1))
        with self.assertRaises(ValueError):
            call(unchanged=False)
        with self.assertRaises(ValueError):
            Estimate.evaluate(a.panel, a.objective, enumerate(a.values), recorded=a.score + 1)
        with self.assertRaises(ValueError):
            Estimate.evaluate(a.panel, a.objective, [(0, 1), (1, 2), (0, 3)])


class Inverse(unittest.TestCase):
    def test_order(self):
        # Compare to complete, freshly sorted panels including equal returns.
        for n in range(1, 17):
            paid = [(i * 31 + n * 5) % 9 - 4 for i in range(n - 1)]
            profile = MissingReturn(iter(paid))
            for w in (Q(0), Q(1, 4), Q(1, 2), Q(1)):
                obj = Objective(w, 1, -2, 3)
                values = {}
                for y in range(-9, 10):
                    full = paid + [y]
                    self.assertEqual(profile.components(y), integer_risk(full))
                    values[y] = value(*full, obj=obj).score
                for target in (-3, -2, -1, 0, 1, 2, 3, 4):
                    for ties in (True, False):
                        first = next((y for y, s in values.items() if s > target or ties and s == target), None)
                        self.assertEqual(profile.first(-9, 9, obj, target, win_ties=ties), first)

    def test_two_moving_scores(self):
        # Both components are monotone in a common return. Their ranking
        # need not be, even with the same weight and no change in membership.
        a, b = MissingReturn([-1]), MissingReturn([0])
        x, y = Objective(Q(1, 4), 1), Objective(Q(1, 4))
        scores = [(x.apply(*a.components(z))[1], y.apply(*b.components(z))[1]) for z in range(1, 5)]
        self.assertEqual(scores, [(1, 0), (1, 1), (2, 1), (2, 2)])
        self.assertEqual([l > r for l, r in scores], [True, False, True, False])

    def test_boundaries(self):
        lo, hi = -(1 << 31), (1 << 31) - 1
        p = MissingReturn([])
        obj = Objective(0)
        self.assertEqual(p.first(lo, hi, obj, lo, win_ties=True), lo)
        self.assertEqual(p.first(lo, hi, obj, hi, win_ties=True), hi)
        self.assertIsNone(p.first(lo, hi, obj, hi, win_ties=False))
        self.assertIsNone(p.first(0, 0, obj, 0, win_ties=False))
        self.assertEqual(MissingReturn([hi, lo, lo]).components(hi), (0, lo))
        for bad in (True, None, 7.5):
            with self.assertRaises(ValueError):
                MissingReturn([bad])
            with self.assertRaises(ValueError):
                p.components(bad)
        with self.assertRaises(ValueError):
            p.first(1, 0, obj, 0, win_ties=True)
        with self.assertRaises(ValueError):
            p.first(0, 1, obj, 0, win_ties=1)


class Resource(unittest.TestCase):
    def test_transit_requires_evidence(self):
        first = Posting(0, 10, "x", "hold", 7, "a")
        sent = Posting(1, 11, "x", "depart", 6, "a")
        stop = Posting(2, 12, "x", "release", 1, "a")
        back = Posting(4, 13, "x", "return", 2, "a")
        done = Posting(5, 14, "x", "deliver", 4, "a")
        away = [first, sent, stop]
        progress = reconcile("x", 7, away)
        self.assertEqual((progress.free, progress.in_transit, progress.held), (1, 6, 0))
        for bad in (replace(stop, amount=6), replace(done, tick=1, amount=7),
                    replace(sent, event=18, tick=3), replace(back, claim="b")):
            with self.assertRaises(ValueError):
                reconcile("x", 7, away + [bad])
        final = reconcile("x", 7, away + [back, done])
        self.assertEqual((final.free, final.in_transit, final.spent), (3, 0, 4))

    def test_reserve_once(self):
        account = (7, "hours")
        request = Posting(0, 1, account, "request", 18)
        reserve = Posting(1, 2, account, "hold", 8, "A")
        spend = Posting(3, 3, account, "settle", 5, "A")
        cancel = Posting(3, 4, account, "release", 3, "A")
        direct = Posting(4, 5, account, "pay", 4)
        incoming = Posting(5, 6, account, "credit", 5)
        self.assertEqual(reconcile(account, 10, [request, reserve]).free, 2)
        self.assertEqual(reconcile(account, 10, [reserve, spend]).free, 2)
        result = reconcile(account, 10, [request, reserve, spend, cancel, direct, incoming])
        self.assertEqual((result.free, result.held, result.spent, result.credited), (6, 0, 9, 5))
        for stream in ([request, replace(direct, amount=11)], [reserve, direct, incoming],
                       [reserve, spend, spend], [reserve, spend, replace(spend, event=9)],
                       [cancel], [incoming, direct], [reserve, replace(cancel, owner=8)],
                       [reserve, spend, cancel, replace(reserve, event=10, tick=3)],
                       [reserve, replace(cancel, amount=-1)]):
            with self.assertRaises(ValueError):
                reconcile(account, 10, stream)


if __name__ == "__main__":
    unittest.main()
