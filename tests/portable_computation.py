"""Computation costs, available information and small, exact policy trees."""
from dataclasses import replace
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.computation import Certificate, Plan, Probe, Reading, audit_certainty, audit_computations
from strategy_lab.continuation import WorldSet


def readings(panel, name, replies, *, fee=48, requires=()):
    return Probe(name, panel, tuple((i, Reading(fee, x))
                                     for i, x in zip(panel.worlds, replies, strict=True)), requires)


class Computation(unittest.TestCase):
    def setUp(self):
        self.states = tuple(product([0, 1], repeat=2))
        self.panel = WorldSet(1, "view", "law", self.states)
        self.mass = tuple((xy, 1) for xy in self.states)
        self.safe = ("stay", tuple((xy, 10) for xy in self.states))
        self.bet = ("try", tuple(((x, y), 16*x*y) for x, y in self.states))
        self.x, self.y = (readings(self.panel, axis, col) for axis, col in
                          zip("xy", zip(*self.states), strict=True))

    def solve(self, tasks, budget=96, **kwargs):
        return audit_computations(self.panel, self.mass, (self.safe, self.bet), tasks, budget, **kwargs)

    def test_complement(self):
        r = self.solve((self.x, self.y))
        self.assertEqual((r.incumbent, r.loss, r.perfect), (10, Q(3, 2), Q(23, 2)))
        self.assertEqual(r.optimal, Plan("x", Q(23, 2), 72, 96))
        self.assertEqual(r.tied, ("x", "y"))
        self.assertEqual(r.ratio, Plan(None, 10, 0, 0))
        self.assertEqual(r.rolling_two, r.optimal)
        self.assertEqual([q.information for q in r.quotes], [0, 0])
        self.assertEqual(self.solve((self.x, self.y), 95).optimal, r.ratio)
        # A repeat is not fresh evidence, even if named differently.
        self.assertEqual(self.solve((self.x, replace(self.x, key="again"))).optimal, r.ratio)

    def test_net_gain_and_prerequisite(self):
        second = replace(self.y, requires=("x",))
        free = self.solve((self.x, second))
        self.assertEqual(free.tied, ("x",))
        tied = self.solve((self.x, second), price=Q(1, 48))
        self.assertEqual((tied.optimal.first, tied.tied), (None, (None, "x")))
        self.assertEqual(self.solve((self.x, second), price=Q(1, 36)).tied, (None,))
        self.assertEqual(self.solve((self.x, second), price=Q(1, 96)).optimal.net, Q(43, 4))

    def test_timeout_cost_and_no_late_signal(self):
        known = self.states[-1]
        slow = Probe("scan", self.panel, tuple((i, Reading(144 if i == known else 48, None))
                                                for i in reversed(self.states)))
        self.assertLess(Q(3*48 + 144, 4), 96)
        self.assertFalse(self.solve((slow,)).quotes)
        # The *event* of a timeout partitions hypotheses; the signal never arrives.
        r = self.solve((slow,), allow_timeout=True)
        self.assertEqual(r.optimal, Plan("scan", Q(23, 2), 60, 96))
        self.assertEqual(r.quotes[0].information, r.loss)
        self.assertEqual(self.solve((slow,), 47, allow_timeout=True).loss, r.loss)
        late = readings(self.panel, "late", self.states, fee=97)
        self.assertEqual(self.solve((late,), allow_timeout=True).quotes[0].information, 0)
        exact = readings(self.panel, "last", self.states, fee=96)
        self.assertEqual(self.solve((exact,)).optimal, Plan("last", r.perfect, 96, 96))
        observed = replace(slow, readings=tuple((i, Reading(96 if i == known else 48, None))
                                                for i in self.states))
        self.assertEqual(self.solve((observed,)).optimal.net, r.perfect)
        self.assertFalse(self.solve((observed,), 0, allow_timeout=True).quotes)

    def test_greedy_distraction_and_two_step_blindness(self):
        atoms = tuple(product((-1, 1), repeat=3))
        panel = WorldSet(2, "view", "law", atoms)
        probes = tuple(readings(panel, axis, v)
                       for axis, v in zip("xyz", zip(*atoms), strict=True))
        prior = [(i, Q(1, 8)) for i in reversed(atoms)]
        safe = ("zero", [(i, 0) for i in atoms])
        mixed = ("risky", [(i, 10*i[0]*i[1]+i[2]) for i in atoms])
        a = audit_computations(panel, prior, [safe, mixed], probes, 96)
        self.assertEqual((a.ratio.net, a.ratio.first, a.optimal.net), (Q(1, 2), "z", 5))
        self.assertEqual(a.rolling_two, a.optimal)
        parity = ("joint", [(i, Q(i[0]*i[1]*i[2], 3)) for i in atoms])
        cheap = tuple(readings(panel, axis, v, fee=32)
                      for axis, v in zip("xyz", zip(*atoms), strict=True))
        b = audit_computations(panel, prior, [safe, parity], cheap, 96)
        self.assertEqual((b.rolling_two.net, b.optimal.net, b.optimal.peak_ticks), (0, Q(1, 6), 96))

    def test_unbalanced_mass_and_common_shift(self):
        prior = list(self.mass)
        prior[-1] = (self.states[-1], 9)
        r = audit_computations(self.panel, prior, (self.safe, self.bet), (self.x, self.y), 96)
        self.assertEqual((r.incumbent, r.perfect), (12, Q(29, 2)))
        values = [(k, [(s, 100*(s[0]-s[1])+k) for s in self.states]) for k in (-1, 0)]
        t = audit_computations(self.panel, prior, values, (self.x, self.y), 96)
        self.assertEqual((t.loss, t.optimal.first, t.tied), (0, None, (None, "x", "y")))

    def test_hard_cap_and_proof_cost(self):
        pair = (self.safe, self.bet)
        blocked = audit_certainty(self.panel, pair, (self.x, self.y), 95)
        self.assertEqual((blocked.best_fixed, blocked.fixed_loss, blocked.loss), ("stay", 6, 6))
        self.assertIsNone(blocked.proof)
        ok = audit_certainty(self.panel, pair, (self.x, self.y), 96)
        self.assertEqual((ok.loss, ok.first, ok.proof), (0, "x", Certificate("x", 96, 96)))
        late = readings(self.panel, "late", self.states, fee=87, requires=("x",))
        self.assertIsNone(audit_certainty(self.panel, pair, (self.x, late), 96).proof)
        direct = replace(late, requires=())
        r = audit_certainty(self.panel, pair, (self.x, self.y, direct), 96)
        self.assertEqual((r.first, r.proof), ("x", Certificate("late", 87, 87)))

    def test_score_safety_is_weaker_than_proving_the_winner(self):
        early = ("first", tuple((s, 10 if s[0] else 8) for s in self.states))
        pair = (early, self.safe)
        r = audit_certainty(self.panel, pair, (self.x,), 96)
        self.assertEqual((r.best_fixed, r.loss, r.first, r.proof), ("stay", 0, None, Certificate("x",48, 48)))
        self.assertIsNone(audit_certainty(self.panel, pair, (), 96).proof)
        self.assertEqual(audit_certainty(self.panel, pair[::-1], (), 0).proof, Certificate(None,0, 0))

    def test_deadline_discloses_only_the_timeout(self):
        late = Probe("sensor",self.panel,tuple((s, Reading(75 if s==(1,1) else 40, s[0]))
                                                for s in self.states))
        pair = (self.safe, self.bet)
        self.assertIsNone(audit_certainty(self.panel, pair, (late,), 48).proof)
        r = audit_certainty(self.panel, pair, (late,), 48, allow_timeout=True)
        self.assertEqual((r.loss, r.proof), (0, Certificate("sensor", 48, 48)))
        r = audit_certainty(self.panel, pair, (late,), 39, allow_timeout=True)
        self.assertEqual((r.loss, r.proof), (6, None))
        with self.assertRaises(ValueError):
            audit_certainty(self.panel, pair, (replace(late, panel=replace(self.panel, view="else")),), 96)

    def test_reservation_and_cost_are_different(self):
        x, y = (replace(readings(self.panel, k, c, fee=3), reserve=10)
                for k,c in zip("xy",zip(*self.states),strict=True))
        pair = self.safe, self.bet
        self.assertIsNone(audit_certainty(self.panel, pair, (x,y), 12, allow_timeout=True).proof)
        self.assertEqual(audit_certainty(self.panel, pair, (x,y), 13).proof, Certificate("x", 6, 13))
        self.assertIsNone(self.solve((x,y), 12).optimal.first)
        self.assertEqual(self.solve((x,y), 13).optimal.peak_ticks, 6)
        for bad in (True, -1, 2, 2.5):
            with self.assertRaises(ValueError):
                self.solve((replace(x, reserve=bad),))

    def test_mandatory_return_to_completed_panel(self):
        safe = ("stay", tuple((s, 4) for s in self.states))
        bet = ("try", tuple((s, 10*s[0]) for s in self.states))
        def choose(history):
            if not history or not history[-1][2]:
                return "stay"
            key, fee, finished, result = history[-1]
            return "try" if result else "stay"

        def check(limit, **kw):
            return audit_certainty(self.panel, (bet,safe), (self.x,), limit, **kw)
        self.assertEqual((check(0).best_fixed, check(0).fixed_loss), ("try", 4))
        r = check(0, panel_choice=choose)
        self.assertEqual((r.best_fixed, r.fixed_loss, r.loss), ("stay", 6, 6))
        self.assertEqual(check(48,panel_choice=choose).proof, Certificate("x",48,48))
        self.assertIsNone(check(48,panel_choice=lambda seen:"stay").proof)
        self.assertIsNone(check(47,allow_timeout=True,panel_choice=choose).proof)
        with self.assertRaises(ValueError):
            check(48, panel_choice=lambda seen:"missing")

    def test_incompatible_inputs(self):
        for tasks in ((replace(self.x, key=None),), (self.x, self.x),
                      (replace(self.y, panel=replace(self.panel, view="other")),),
                      (replace(self.x, requires=("y",)), self.y),
                      (self.x, replace(self.y, requires=("x", "x"))),
                      (replace(self.y, readings=self.y.readings[:-1]),)):
            with self.assertRaises(ValueError):
                self.solve(tasks)
        for key in (dict(price=-1), dict(price=0.5), dict(budget=True), dict(allow_timeout=1)):
            with self.assertRaises(ValueError):
                self.solve((), **key)
        for cost in (True, -1, 0, Q(1, 2)):
            with self.assertRaises(ValueError):
                Reading(cost, None)
        for masses, values in ((self.mass[:-1], [self.safe]), (self.mass, [self.safe]*2),
                               (self.mass, [("a", self.bet[1][:-1])]), (self.mass, [])):
            with self.assertRaises(ValueError):
                audit_computations(self.panel, masses, values, (), 0)


if __name__ == "__main__":
    unittest.main()
