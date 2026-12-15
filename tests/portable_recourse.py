"""Decision boundaries, joint risk and exact price ranges without either game."""
from dataclasses import replace
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.continuation import Objective, Segment, WorldSet
from strategy_lab.prices import Exposure, Interval, PriceCurve
from strategy_lab.recourse import (Branch, Decision, Observation, Payoff, RecourseTree, Study,
                                   score_policies, solve_independent)


def scope(n):
    return WorldSet("state", "actor", "clock", tuple(range(n)))


def study(outcomes, masses, signals):
    return Study(scope(len(masses)),
                 tuple(Observation(k, signals[k], p) for k, p in enumerate(masses)),
                 tuple((s, tuple(outcomes)) for s in dict.fromkeys(signals)),
                 tuple(Payoff(i, a, y) for a, row in outcomes.items() for i, y in enumerate(row)))


def direct(outcomes, weight, alpha):
    size = len(outcomes)
    needed = alpha * size
    total = 0
    for y in sorted(outcomes):
        take = min(1, needed)
        total += take * y
        needed -= take
    return (1-weight)*Q(sum(outcomes), size) + weight*total/(alpha*size)


class Recourse(unittest.TestCase):
    def setUp(self):
        self.cross = study({"x": (0, 10), "y": (10, 0)}, (1, 1), ("east", "west"))

    def test_signal_and_commitment(self):
        freely = solve_independent(self.cross)
        self.assertEqual((freely.score, tuple(freely.policies())), (10, (("y", "x"),)))
        blind = solve_independent(self.cross, labels=("one", "one"))
        self.assertEqual(blind.score, Q(15, 4))
        self.assertEqual(set(blind.policies()), {("y", "y"), ("x", "x")})
        # An exclusive contract bought up front forbids one otherwise valid pair.
        feasible = (("x", "x"), ("x", "y"), ("y", "y"))
        restricted = score_policies(self.cross, ((p, Objective(Q(1, 4))) for p in feasible))
        self.assertEqual((restricted.score, restricted.witnesses), (4, (("x", "x"), ("y", "y"))))
        no_common = replace(self.cross, menus=(("east", ("x",)), ("west", ("y",))),
                            outcomes=(Payoff(0, "x", 0), Payoff(1, "y", 0)))
        with self.assertRaises(ValueError):
            solve_independent(no_common, labels=(0, 0))

    def test_discrete_reversal(self):
        data = study({"one": (-10, 38, 38), "two": (34, 34, 38)}, (1, 19, 20), ("s",)*3)
        self.assertEqual(tuple(solve_independent(data).policies()), (("one",),))
        policies = [((a,), Objective(Q(1, 4))) for a in ("one", "two")]
        best = score_policies(data, policies)
        self.assertEqual((best.score, best.witnesses), (36, (("two",),)))
        adjusted = score_policies(data, [policies[0], (("two",), Objective(Q(1, 4), -1))])
        self.assertEqual(adjusted.witnesses, (("one",), ("two",)))

    def test_dual_envelope(self):
        table = {0: (-3, 4, 1, 1), 1: (8, 0, -3, 1), 2: (8, 0, 2, -2)}
        masses, ids = (3, 1, 2, 4), (0, 1, 1, 2)
        data = study(table, masses, ids)
        for w, a in product((Q(0), Q(1, 2), Q(1)), (Q(1, 4), Q(3, 5), Q(1))):
            truth = {p: direct([table[p[j]][i] for i, j in enumerate(ids) for _ in range(masses[i])], w, a)
                     for p in product(table, repeat=3)}
            full = solve_independent(data, weight=w, alpha=a, prune=False)
            fast = solve_independent(data, weight=w, alpha=a)
            self.assertEqual(full.envelopes, fast.envelopes)
            self.assertLessEqual(fast.evaluations, fast.available)
            self.assertEqual(fast.score, max(truth.values()))
            winners = list(fast.policies())
            self.assertEqual(len(set(winners)), len(winners))
            self.assertEqual(set(winners), {p for p, v in truth.items() if v == fast.score})

    def test_reject_missing(self):
        t = self.cross
        for rows in (t.outcomes[:-1], t.outcomes + (t.outcomes[1],), (Payoff(0, "z", 8),)):
            with self.assertRaises(ValueError):
                replace(t, outcomes=rows)
        with self.assertRaises(ValueError):
            replace(t, observations=(Observation(0, "east", 0), t.observations[1]))
        for arg in ({"weight": .25}, {"alpha": 0}, {"alpha": -1}, {"labels": (None, "other")}):
            with self.assertRaises(ValueError):
                solve_independent(t, **arg)
        for keys in ([], [("x", "y"), ("x", "y")], [("x",)], [("missing", "y")]):
            with self.assertRaises(ValueError):
                score_policies(t, ((p, Objective(0)) for p in keys))


class Clock(unittest.TestCase):
    def test_nonconcave(self):
        row = Decision("start", (("x", (Branch(3, 0), Branch(2, 10))),
                                 ("y", (Branch(2, -10), Branch(3, 22)))))
        sweep = RecourseTree(row, weight=Q(1, 2), alpha=Q(1, 2))
        self.assertEqual(sweep.optimum, Q(14, 5))
        loss = sweep.loss({"start": "x"})
        self.assertEqual((loss.threshold, loss.total), (0, Q(4, 5)))
        self.assertEqual(loss.threshold_gap, loss.total)
        self.assertGreater(sweep.loss({"start": "x"}, threshold=22).total, loss.total)
        self.assertEqual(sweep.loss({"start": "y"}).total, 0)

    def test_clock_and_branch_probabilities(self):
        child = Decision("seen", (("go", (Branch(1, 6),)), ("pass", (Branch(1, 14),))))
        row = Decision("before", (("wait", (Branch(1, 5),)), ("pay", (
            Branch(2, child, Segment(-2, Q(1, 2))), Branch(6, 5)))))
        sweep = RecourseTree(row)
        self.assertEqual(sweep.loss({"before": "wait"}).total, 0)
        self.assertEqual(sweep.loss({"before": "pay", "seen": "pass"}).total, 0)
        p = sweep.loss({"before": "pay", "seen": "go"}, threshold=5)
        self.assertEqual((p.optimum, p.total, p.steps[1].reach), (5, Q(7, 4), Q(1, 4)))
        self.assertEqual(p.steps[0].best_actions, ("wait", "pay"))
        self.assertEqual(p.steps[1].best_actions, ("pass",))
        with self.assertRaises(ValueError):
            sweep.loss({"before": "pay"})
        with self.assertRaises(ValueError):
            sweep.loss({"before": "wait", "seen": "unknown"})
        with self.assertRaises(ValueError):
            RecourseTree(Decision("parent", (("a", (Branch(1, child), Branch(1, child))),)))
        for b in (Branch(0, 2), Branch(1, .6)):
            with self.assertRaises(ValueError):
                RecourseTree(Decision("test", (("a", (b,)),)))


class Charges(unittest.TestCase):
    def price(self, outcomes, pays, **options):
        return PriceCurve(scope(len(outcomes)),
                          (Exposure(i, 1, v, i in pays) for i, v in enumerate(outcomes)), **options)

    def test_joint_law(self):
        y = (40, 80, 80, 80)
        for i, limit in ((0, Q(40, 7)), (1, Q(40, 3))):
            f = self.price(y, [i])
            self.assertEqual(f.affordable(60), Interval(0, limit))
            self.assertEqual(f.at(limit), 60)
            self.assertIsNone(f.affordable(63))
        self.assertEqual(self.price(y, [1]).affordable(50).high, Q(360, 7))
        self.assertEqual(self.price(y, []).affordable(60), Interval(0, None))
        self.assertEqual(self.price(y, [1], weight=1).affordable(40), Interval(0, 40))
        self.assertEqual(self.price((10, 10, 0, 100), [0, 1], weight=Q(1, 2),
                                    alpha=Q(1, 2)).affordable(15).high, 5)

    def test_two_payers(self):
        a = self.price((10, 10, 10, 10), [0], weight=Q(4, 5))
        b = self.price((8, 12, 12, 12), [1, 2, 3], weight=Q(4, 5))
        self.assertEqual(a.at_least(b), (Interval(0, 2), Interval(18, None)))
        self.assertEqual(b.at_least(a), (Interval(2, 18),))
        self.assertEqual(a.at_least(a), (Interval(0, None),))
        with self.assertRaises(ValueError):
            a.at_least(self.price((0,)*4, [0]))
        with self.assertRaises(ValueError):
            b.at(-1)

    def test_exact_and_aligned(self):
        p = scope(2)
        law = (Exposure(1, 3, 7, True), Exposure(0, 2, -4, False))
        for w, a in product((0, Q(1, 5), 1), (Q(1, 3), 1)):
            f = PriceCurve(p, law, weight=w, alpha=a)
            for c in (0, Q(4, 3), 11, 49):
                self.assertEqual(f.at(c), direct([7-c]*3 + [-4]*2, Q(w), Q(a)))
        for bad in ((law[0],), (law[0],)*2, (law[0], replace(law[1], mass=0))):
            with self.assertRaises(ValueError):
                PriceCurve(p, bad)
        for other in (PriceCurve(replace(p, view="another"), law),
                      PriceCurve(p, (law[0], replace(law[1], mass=4)))):
            with self.assertRaises(ValueError):
                PriceCurve(p, law).at_least(other)


if __name__ == "__main__":
    unittest.main()
