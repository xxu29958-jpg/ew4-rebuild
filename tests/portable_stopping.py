"""Exact stopped comparisons. No rules, external data or model dependencies."""

from dataclasses import replace
from fractions import Fraction as Q
from itertools import combinations
from math import comb
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.continuation import WorldSet
from strategy_lab.stopping import Bill, Exposure, PaidOrder, ordered_bill, safe_weights


def panel(bills, *, available=96, gate=32, stop="gate", limit=12, wasted=0):
    w = WorldSet("paid", "observer", "frozen", tuple(range(len(bills))))
    return PaidOrder(w, available, gate, limit, tuple(bills), stop, wasted)


def exact_example(cheap, costly, gate):
    # Fair successive outcomes. Compute path probabilities directly,
    # including the cost of a failed draw but never taking its return.
    mass = [Q() for _ in range(7)]

    def visit(left, votes, bills, p):
        if left >= gate:
            for val, cost in [(1, cheap), (0, costly)]:
                if cost <= left:
                    visit(left - cost, votes + [val], bills + [Bill(cost)], p / 2)
                else:
                    count(votes, bills, left, True, p / 2)
        else:
            count(votes, bills, left, False, p)

    def count(votes, bills, left, cut, p):
        data = panel(bills, gate=gate, stop="failed" if cut else "gate", wasted=left if cut else 0)
        first = data.exposure(enumerate(votes), 1, ceiling=Bill(costly))
        s, n = sum(votes), len(votes)
        for i, v in enumerate((2 * s - n, Q(s, n), s, n, 2 * s > n, 2 * s < n, first.mean)):
            mass[i] += p * v

    visit(96, [], [], Q(1))
    a, b, c, d, e, f, g = mass
    return a, b, c / d, e, f, g


def dynamic(markov=False):
    b = 12 if markov else 8
    ret = [Q()] * 4

    def visit(credit, x, t, p):
        if credit >= 3:
            good = (Q(1, 2) if not x else Q(9 if x[-1] else 1, 10)) if markov else Q(3, 10)
            for y in [0, 1]:
                w = p * (good if y else 1 - good)
                f = (1 if y else 4) if markov else (1 if y in x else 2 + 2 * y)
                if f <= credit:
                    visit(credit - f, x + [y], t + [f], w)
                else:
                    calc(x, t, w, True)
        else:
            calc(x, t, p, False)

    def calc(x, t, p, fail):
        vs = [y * (1 if markov else 10) for y in x]
        w = safe_weights(b, 3, 16, t, Bill(4))
        a = (
            [Bill(1, once=frozenset((y, j) for j in range(2 * y + 1))) for y in x]
            if not markov
            else [Bill(c) for c in t]
        )

        def rb(fees):
            return (
                PaidOrder(
                    WorldSet("s", "v", "z", tuple(range(len(x)))),
                    b,
                    3,
                    16,
                    tuple(fees),
                    "failed" if fail else "gate",
                )
                .exposure(enumerate(vs), 1)
                .mean
            )

        for i, v in enumerate(
            [sum(u * v for u, v in zip(w, vs)), rb(a), rb([Bill(c) for c in t]), Q(sum(vs[: b // 4]), b // 4)]
        ):
            ret[i] += p * v

    visit(b, [], [], Q(1))
    return tuple(ret)


class OrderAndRisk(unittest.TestCase):
    def test_fresh_openings_and_order(self):
        a, b = Bill(2), Bill(1, 1)
        self.assertEqual(ordered_bill(())[0], Bill(0))
        self.assertEqual(ordered_bill((a, b))[0], Bill(3, 1))
        self.assertEqual(ordered_bill((b, a))[0], Bill(3))
        self.assertEqual(ordered_bill((b, a, Bill(0, 1)))[0], Bill(3, 1))
        self.assertEqual(ordered_bill((b, a, Bill(0)))[0], Bill(3))
        self.assertEqual(ordered_bill((b, b))[0], Bill(2, 1))
        for bad in ([a], {b}, (None,)):
            with self.assertRaises(ValueError):
                ordered_bill(bad)
        with self.assertRaises(ValueError):
            ordered_bill((a,), seen={"mutable"})

    def test_resolve_shared_evidence_at_its_actual_position(self):
        first = Bill(1, 1)
        shared = Bill(0, 0, frozenset({"load"}))
        charged, facts = ordered_bill((first, shared))
        free, after = ordered_bill((first, shared), seen=facts)
        self.assertEqual((charged, free), (Bill(2), Bill(1, 1)))
        self.assertEqual(after, facts)
        self.assertEqual(ordered_bill((shared, first))[0], Bill(2, 1))
        self.assertEqual(ordered_bill((charged, free))[0], ordered_bill((first, shared) * 2)[0])
        self.assertEqual(ordered_bill((shared, shared, shared))[0], Bill(1))

    def test_more_common_draws_can_reverse_tail_preference(self):
        def score(xs):
            n = len(xs)
            return Q(3 * sum(xs) + sum(sorted(xs * 4)[:n]), 4 * n)

        # Even identical future results can change the rank when they
        # differ from the prefix and move the lower-tail cutoff.
        self.assertLess(score([0, 3, 3, 3]), score([2] * 4))
        self.assertGreater(score([0, 3, 3, 3] + [0] * 4), score([2] * 4 + [0] * 4))

        # Two equally likely futures following the same four draws.
        # Both arms have 12 left of 96. The shared baseline is worth 3.
        a = [0, 4, 4, 4]
        cheap = ordered_bill((Bill(1, 1), Bill(1, 1)))[0]
        costly = ordered_bill((Bill(11), Bill(1, 1)))[0]
        self.assertLessEqual(ordered_bill((cheap,) * 4)[0].needs(()), 12)
        self.assertGreater(costly.needs(()), 12)
        true = [score(a + [8] * 4), score(a + [-8] * 4)]
        observed = [true[0], score(a)]
        self.assertEqual(sum(true) / 2, Q(3, 8))
        self.assertEqual(sum(observed) / 2, Q(55, 16))
        self.assertLess(score(a), 3)
        self.assertEqual(sum(v > 3 for v in observed), 1)

    def test_selection_frequency_is_not_monotone(self):
        # Two priced proposals, the second always returning zero.
        def policy(gate, cash=22, history=()):
            def leaf():
                n = len(history)
                self.assertTrue(n)
                total = sum(history)
                risk = 3 * total + sum(sorted(history * 4)[:n])
                self.assertNotEqual(risk, 0)
                return Q(n), Q(risk > 0)
            if cash < gate:
                return leaf()
            high = policy(gate, cash - 14, history + (40,)) if cash >= 14 else leaf()
            low = policy(gate, cash - 4, history + (-20,)) if cash >= 4 else leaf()
            return tuple((x + y) / 2 for x, y in zip(high, low))

        self.assertEqual(policy(18), (Q(3, 2), Q(3, 4)))
        self.assertEqual(policy(3), (Q(75, 32), Q(1, 2)))


class Stopping(unittest.TestCase):
    def test_selection_effects(self):
        self.assertEqual(exact_example(24, 40, 1), (Q(5, 16), Q(1, 2), Q(23, 41), Q(1, 2), Q(1, 4), Q(1, 2)))
        self.assertEqual(exact_example(16, 32, 32), (0, Q(37, 80), Q(1, 2), Q(5, 16), Q(1, 2), Q(1, 2)))
        self.assertEqual(
            exact_example(16, 40, 24), (Q(7, 32), Q(11, 24), Q(53, 99), Q(1, 2), Q(1, 2), Q(1, 2))
        )

    def test_forced_last(self):
        x = panel([Bill(20), Bill(29)], available=54, gate=28)
        self.assertEqual(x.eligible, (1,))
        self.assertEqual(x.first_weights(), (1, 0))
        self.assertEqual(x.guaranteed(Bill(29)), 1)
        self.assertEqual(x.exposure([(1, 455), (0, 344)], 1, ceiling=Bill(29)), Exposure(344, 344))
        self.assertEqual(x.prefix(2), {(0, 1): 1})
        self.assertRaises(ValueError, x.prefix, 2, ceiling=Bill(29))
        self.assertEqual(x.earlier(enumerate([Bill(22), Bill(29)])), {(0, 1): 1})

    def test_shared_fee_and_permutation(self):
        memo = frozenset({"paid absence"})
        a = Bill(10, once=memo)
        x = panel([a, a, Bill(12)], available=40, gate=18)
        self.assertEqual(x.spent, 33)
        self.assertEqual(x.first_weights(), (Q(1, 2), Q(1, 2), 0))
        # Recording actual debits as fixed prices admits an impossible last.
        wrong = panel([Bill(11), Bill(10), Bill(12)], available=40, gate=18)
        self.assertEqual(wrong.first_weights(), (Q(1, 4), Q(1, 2), Q(1, 4)))
        self.assertRaises(ValueError, x.earlier, enumerate(wrong.bills))

    def test_probe_and_zero_support(self):
        x = panel([Bill(4, 1), Bill(2)], available=6, gate=1)
        self.assertEqual(x.eligible, (1,))
        self.assertEqual(x.earlier(enumerate([Bill(6, 1), Bill(3)])), {(): 1})
        self.assertRaises(ValueError, x.earlier, enumerate([Bill(4), Bill(2)]))
        self.assertRaises(ValueError, panel, [Bill(2), Bill(4, 1)], available=6, gate=1)
        self.assertRaises(ValueError, panel, [])
        single = panel([Bill(3)], available=8, gate=2, stop="failed", wasted=4)
        self.assertEqual(single.spent, 7)
        self.assertEqual(single.residual, 5)
        self.assertEqual(single.guaranteed(Bill(12)), 0)
        self.assertRaises(ValueError, single.guaranteed, Bill(5))
        self.assertRaises(ValueError, single.exposure, [(0, 9)], 1, ceiling=Bill(12))
        self.assertRaises(ValueError, replace, single, failed_paid=6)

    def test_duplicate_values_joint_law(self):
        facts = [frozenset((2 * i, 2 * i + 1)) for i in (0, 1, 2, 2, 3, 4)]
        x = panel([Bill(7, once=f) for f in facts], available=75, gate=30)
        old = [Bill(9, once=f) for f in facts]
        self.assertEqual(x.earlier(enumerate(old)), {k: Q(1, 6) for k in combinations(range(6), 5)})
        values = [1, -3, Q(-3, 2), -3, 90, 0]
        for k in range(1, 7):
            weights = x.prefix(k)
            self.assertEqual(len(weights), comb(6, k))
            expected = sum(w * Q(sum(sorted([values[i] for i in s] * 4)[:k]), k) for s, w in weights.items())
            got = x.exposure(enumerate(values), k)
            self.assertEqual(got.lower_quarter, expected)
            self.assertEqual(got.mean, sum(values) / 6)

    def test_all_reachable_bindings_before_maximum(self):
        x = panel([Bill(1), Bill(1)], available=2, gate=1, limit=2, stop="limit")
        both = [(-4, 4), (4, -4)]
        law = x.prefix(1)
        ar = sum(p * max(both[i]) for (i,), p in law.items())
        er = max(x.exposure(enumerate(y), 1).mean for y in zip(*both))
        self.assertEqual((ar, er), (4, 0))

    def test_full_panel_is_not_its_first_observation(self):
        x = panel([Bill(1), Bill(2)], available=3, gate=2, limit=2, stop="limit")
        self.assertEqual(x.first_weights(), (1, 0))
        self.assertEqual(x.exposure(enumerate((0, 10)), 1).mean, 0)
        self.assertEqual(x.exposure(enumerate((0, 10)), 2).mean, 5)
        # At B=2 only AA finishes two with these prices. The mean
        # conditional on seeing two need not estimate the population.
        aa = panel([Bill(1), Bill(1)], available=2, gate=1, limit=2, stop="limit")
        self.assertEqual(aa.guaranteed(Bill(2)), 1)
        self.assertRaises(ValueError, aa.prefix, 2, ceiling=Bill(2))

    def test_zero_charge_and_confirmation(self):
        # If the gate leaves no room, an earlier probe can fail despite
        # passing the last-item check. Reject this unsupported case.
        a, b, c = (Bill(0, 1, frozenset("ab")), Bill(0, 0, frozenset("c")), Bill(0, 0, frozenset("a")))
        self.assertRaises(ValueError, panel, [a, c, b], available=3, gate=0, limit=3, stop="limit")
        self.assertRaises(ValueError, Bill, 1, 2)
        ok = panel([a, c, b], available=3, gate=1, limit=3, stop="limit")
        self.assertEqual(ok.eligible, (2,))
        self.assertEqual(ok.order_count, 2)
        free = panel([Bill(0, 1)] * 3, available=1, gate=1, limit=3, stop="limit")
        self.assertEqual(free.guaranteed(Bill(0, 1)), 3)
        self.assertEqual(free.earlier(enumerate([Bill(1)] * 3)), {(i,): Q(1, 3) for i in range(3)})
        self.assertEqual(safe_weights(1, 1, 3, [0] * 3, Bill(0, 1)), (Q(1, 3),) * 3)

    def test_raw_variance_can_increase(self):
        # A=(return 0, old fee 1), B=(return 1, old fee 2). P(B)=4/5.
        # B=3 and gate=2. The new fee is always 1.
        day = panel([Bill(1), Bill(1)], available=3, gate=2, limit=2, stop="limit")
        old, new = [], []
        for u in (0, 1):
            for v in (0, 1):
                joint = (u, v)
                mass = Q((1 + 3 * u) * (1 + 3 * v), 25)
                seq, before = day.paired_order(1, enumerate([Bill(1 + i) for i in joint]))
                self.assertEqual(seq, (0, 1))
                for ids, results in ((before, old), (seq, new)):
                    results.append((mass, Q(sum(joint[i] for i in ids), len(ids))))

        def moments(results):
            mean = sum(p * v for p, v in results)
            var = sum(p * (v - mean) ** 2 for p, v in results)
            return var, var + (mean - Q(4, 5)) ** 2

        self.assertEqual(moments(old), (Q(41, 625), Q(9, 125)))
        self.assertEqual(moments(new), (Q(2, 25), Q(2, 25)))

    def test_indexed_orders_preserve_replies_and_ties(self):
        x = panel([Bill(1)] * 96, available=96, gate=1, limit=96, stop="limit")
        old = tuple(enumerate([Bill(2)] * 96))
        self.assertRaises(ValueError, x.earlier, old)
        self.assertRaises(ValueError, x.paired_order, x.order_count, old)
        self.assertRaises(ValueError, x.paired_order, -1, old)
        for ticket in (0, x.order_count // 2, x.order_count - 1):
            seq, before = x.paired_order(ticket, old)
            self.assertEqual(sorted(seq), list(range(96)))
            self.assertEqual(seq[:48], before)
        self.assertEqual(x.exposure(enumerate(range(96)), 48).mean, Q(95, 2))

    def test_paired_variance_depends_on_alignment(self):
        # Same fair marginal laws. The paired contrast can be noisier.
        day = panel([Bill(1)] * 4, available=4, gate=1, limit=4, stop="limit")
        a = (1, 1, 0, 0)
        self.assertEqual(day.guaranteed(Bill(1)), 4)

        def variance(other):
            diff = [x - y for x, y in zip(a, other, strict=True)]
            center = day.exposure(enumerate(diff), 1).mean
            return day.exposure(enumerate([v * v for v in diff]), 1).mean - center**2

        self.assertEqual(variance(a), 0)
        self.assertEqual(variance((1, 0, 1, 0)), Q(1, 2))
        self.assertEqual(variance((0, 0, 1, 1)), 1)

    def test_failure_does_not_certify_an_unknown_horizon(self):
        # A known price of 60 at B=96 guarantees exactly one draw. A
        # hidden price can exceed 96, with unknown reward on that event.
        day = panel([Bill(60)], gate=1, limit=2, stop="failed", wasted=36)
        self.assertEqual(day.guaranteed(Bill(60)), 1)
        self.assertEqual(day.guaranteed(Bill(97)), 0)
        self.assertEqual(day.prefix(1, ceiling=Bill(60)), {(0,): 1})
        self.assertRaises(ValueError, day.prefix, 1, ceiling=Bill(97))

    def test_minimal_computation_is_not_statistical_sufficiency(self):
        # In this restricted law the bill and the additive noise are
        # linked. The conditional first mean is not a unique best estimator.
        theta = 8
        variance = 0
        for a in (1, 2):
            for b in (1, 2):
                x = panel([Bill(a), Bill(b)], gate=1, limit=2, stop="limit")
                values = [theta + 2 * c - 3 for c in (a, b)]
                forecast = x.exposure(enumerate(values), 1, ceiling=Bill(2)).mean
                self.assertEqual(values[0] - 2 * a + 3, theta)
                variance += (forecast - theta) ** 2 / 4
        self.assertEqual(variance, Q(1, 2))

    def test_precision_must_compare_the_same_estimand(self):
        # The less expensive arm can always see all three. The previous
        # arm sees one or two depending on the first debit.
        x = panel([Bill(1)] * 3, available=6, gate=3, limit=3, stop="limit")
        prior = [Bill(4), Bill(2), Bill(3)]
        law = x.earlier(enumerate(prior))
        self.assertEqual(law, {(0,): Q(1, 3), (0, 1): Q(1, 6), (1, 2): Q(1, 3), (2,): Q(1, 6)})
        values = [0, 3, 9]
        # The only feasible chronology for {0,1} begins with 1. Both
        # first draws are equally likely in {1,2}.
        conditional = {(0,): 0, (0, 1): 3, (1, 2): 6, (2,): 9}
        new = x.exposure(enumerate(values), 1, ceiling=Bill(4)).mean
        self.assertEqual(sum(w * conditional[s] for s, w in law.items()), new)
        self.assertGreater(sum(w * conditional[s] ** 2 for s, w in law.items()), new**2)

    def test_chronological_safety(self):
        # Identical past, same next weight even when the next payment changes.
        a = safe_weights(12, 3, 8, [1, 1, 4, 4], Bill(4))
        b = safe_weights(12, 3, 8, [1, 1, 1, 4, 4], Bill(4))
        self.assertEqual(a, (Q(1, 3), Q(1, 3), Q(1, 6), Q(1, 6)))
        self.assertEqual(a[:3], b[:3])
        self.assertEqual(sum(b), 1)
        self.assertEqual(safe_weights(9, 3, 3, [1, 4, 3], Bill(4, 1)), (Q(1, 2), Q(1, 2), 0))
        self.assertRaises(ValueError, safe_weights, 8, 1, 4, [2], Bill(4))
        self.assertRaises(ValueError, safe_weights, 8, 1, 4, [2, 6], Bill(4))
        self.assertRaises(ValueError, safe_weights, 8, 1, 4, [2, 2], Bill(8, 1))

    def test_history_and_support(self):
        # Dynamic type prices. Marginal debits alone change the estimate.
        self.assertEqual(dynamic(), (3, 3, Q(321, 100), 3))
        # Equal marginal returns but strong dependence between observations.
        # The fixed prefix still works, neither adaptive estimator does.
        self.assertEqual(dynamic(True), (Q(98017, 200000), Q(1687447, 3500000), Q(1687447, 3500000), Q(1, 2)))

    def test_limits_never_return_partial_probability(self):
        with self.assertRaises(ValueError):
            Bill(True)
        x = panel([Bill(1)] * 48, available=48, gate=1, limit=48, stop="limit")
        self.assertRaises(ValueError, x.prefix, 24)
        self.assertRaises(ValueError, x.earlier, enumerate([Bill(2)] * 48))
        self.assertEqual(x.earlier(enumerate(x.bills), limit=1), {x.panel.worlds: 1})
        self.assertEqual(x.exposure(enumerate([1] * 48), 24), Exposure(1, 1))
        self.assertRaises(ValueError, x.exposure, [(0, 1)] * 48, 1)
        self.assertRaises(ValueError, x.exposure, enumerate([float("nan")] * 48), 1)
        self.assertRaises(ValueError, x.prefix, True)


if __name__ == "__main__":
    unittest.main()
