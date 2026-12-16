"""An independent small-domain enumeration of paired, paid panel logs."""
from collections import defaultdict
from dataclasses import replace
from itertools import product
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.competition import Decision, Entry
from strategy_lab.batches import Batch, Charge, PanelRun, compare_reuse, integer_risk, ledger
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


class StagedEvidence(unittest.TestCase):
    def test_billed_work_after_projection(self):
        # Prussia 26/31. The initial projection is already cached on
        # the first contender draw, so a single charge buys a reply.
        row = Charge(3, 8, 0, 8, 9, 91, 1, 380, True)
        self.assertEqual(row.followup_cost, 1)
        self.assertEqual(replace(row, root=7, before=9).followup_cost, 0)
        self.assertEqual(replace(row, stage=4, reused=3).followup_cost, 1)
        self.assertEqual(replace(row, stage=4, reused=0, draw=1).followup_cost, 0)
        self.assertEqual(replace(row, stage=2, reused=0, after=12).followup_cost, 3)
        self.assertEqual(replace(row, stage=0, reused=0).followup_cost, 0)
        self.assertEqual(replace(row, shared_from=7, reused=3, before=9).followup_cost, 0)
        cut = replace(row, complete=False, limit=9)
        self.assertEqual(cut.followup_cost, 1)
        self.assertEqual(replace(cut, before=9, reused=0).followup_cost, 0)
        with self.assertRaises(ValueError):
            replace(row, after=7).followup_cost

    def setUp(self):
        # Order beta then alpha. Two contender draws, of which one can be
        # upgraded. The next upgrade is cut after beta and invalidates both.
        self.d = Decision("case", 16, (2, 8, 5), 2, 2, (
            Entry("alpha", 2, 4, 7, True), Entry("beta", 2, 5, 8, False)))
        trial = []
        for phase, draw, i, bill, reuse, value, complete in (
                (0, 0, 0, 1, 0, 31, True), (0, 0, 1, 1, 0, 11, True),
                (3, 0, 0, 2, 1, 25, True), (3, 0, 1, 2, 1, 7, True),
                (3, 1, 0, 2, 0, -55, True), (3, 1, 1, 2, 0, 9, True),
                (4, 0, 0, 1, 3, -400, True), (4, 0, 1, 1, 3, 1, True),
                (4, 1, 0, 2, 3, -96, True), (4, 1, 1, 1, 3, 101, False)):
            before = trial[-1].after if trial else 0
            trial.append(Charge(phase, ("beta", "alpha")[i], draw, before, before + bill, 15,
                                reuse, value, complete))
        self.jobs = trial
        self.marks = [Batch(3, 0, 2, True), Batch(3, 1, 2, True), Batch(4, 0, 2, True), Batch(4, 1, 2, False)]

    def test_extra_panel_reserves_cover_checks_and_aliases(self):
        # Two distinct forecasts plus an independent commitment using B.
        # The last opening costs 1 and requires a further free confirmation.
        roots = ("A", "B", "C")
        projections = {"A": 0, "B": 1, "C": 1}
        costs = (3, 3, 1)
        entries = tuple(Entry(i, 3, 4, c, i == "A") for i, c in zip(roots, costs))
        decision = Decision("suffix", 8, (3, 2, 2), 3, 2, entries)
        events = [Charge(0, key, 0, j, j+1, 8, 0, 8, True) for j, key in enumerate(roots)]
        for phase, draw, price, reuse in ((3, 0, 1, 1), (4, 0, 0, 3), (4, 1, 1, 0)):
            for key in roots:
                before = events[-1].after
                cost = 0 if key == "C" else price
                local = 6 if key == "A" and draw == 1 else 8
                events.append(Charge(phase, key, draw, before, before+cost, local,
                                     phase if key == "C" else reuse, 8, True,
                                     "B" if key == "C" else None))
        batches = (Batch(3, 0, 3, True), Batch(4, 0, 3, True), Batch(4, 1, 3, True))
        run = PanelRun(decision, tuple(events), batches, projections, extend_final_draws=True)
        self.assertEqual(run.support().values, {i: (8, 8) for i in roots})
        with self.assertRaises(ValueError):
            replace(run, extend_final_draws=False).support()
        for index, cap in ((-3, 7), (-3, 8), (-2, 7), (-1, 7), (4, 6)):
            changed = events[:]
            changed[index] = replace(events[index], limit=cap)
            with self.assertRaises(ValueError):
                replace(run, charges=tuple(changed)).support()

        # A distinct adapter proves a definitive reply at the real limit.
        # Its live last producer spends the seventh credit, C is still free.
        issued = tuple(replace(r, limit=min(r.limit, 7)) for r in events)
        exact = replace(run, decision=replace(decision, budget=7), charges=issued, resolves_at_limit=True)
        self.assertEqual(exact.support().values, run.support().values)
        for changed in (replace(exact, resolves_at_limit=False), replace(exact, resolves_at_limit=1),
                        replace(exact, extend_final_draws=False), replace(run, resolves_at_limit=True)):
            with self.assertRaises(ValueError):
                changed.support()

        # A fails while holding the final producer's charge and check.
        failed = replace(run, decision=Decision("suffix", 8, (3, 2, 1), 3, 1, (
            Entry("A", 3, 3, 3, True), Entry("B", 3, 3, 2, False), Entry("C", 3, 3, 1, False))),
            charges=tuple(events[:-3]) + (replace(events[-3], complete=False),),
            batches=batches[:2] + (replace(batches[2], complete=False),))
        self.assertEqual(failed.support().incomplete_cost, 1)
        self.assertEqual(failed.support().values["A"], (8,))

    def test_release_is_confined_to_the_entire_final_stage(self):
        a, b = self.d.entries
        plan = replace(self.d, spent=(2, 8, 6), entries=(
            replace(a, stage=3, visits=5, cost=8), replace(b, stage=3)))
        jobs = [replace(t, limit=16) if t.stage == 4 else t for t in self.jobs]
        jobs[-1] = replace(jobs[-1], after=16, complete=True)
        groups = self.marks[:-1] + [replace(self.marks[-1], complete=True)]
        result = ledger(plan, jobs, groups, finish_started=True)
        self.assertEqual((result.limit, result.draws, result.values["alpha"]), (15, (2, 2), (1, 101)))
        with self.assertRaises(ValueError):
            ledger(plan, jobs, groups)
        for i, limit in ((0, 16), (4, 16), (6, 15), (7, 17), (9, 15)):
            broken = jobs[:i] + [replace(jobs[i], limit=limit)] + jobs[i+1:]
            with self.assertRaises(ValueError):
                ledger(plan, broken, groups, finish_started=True)
        with self.assertRaises(ValueError):
            ledger(self.d, self.jobs, self.marks, finish_started=True)
        with self.assertRaises(ValueError):
            ledger(plan, jobs, groups, finish_started=1)
        partial = replace(plan, entries=(replace(a, cost=8), b))
        jobs[-1] = replace(jobs[-1], complete=False)
        result = ledger(partial, jobs, self.marks, finish_started=True)
        self.assertEqual((result.depth, result.incomplete_cost, result.unused_upgrade_cost), (3, 4, 2))

    def test_upgrade_is_all_or_nothing(self):
        out = ledger(self.d, self.jobs, self.marks)
        self.assertEqual((out.depth, out.draws, out.limit), (3, (2, 1), 15))
        baseline = PanelRun(self.d, tuple(self.jobs), tuple(self.marks))
        # Neither a failed trial nor a full but unusable upgrade is evidence.
        changed = tuple(replace(t, value=98) if t.stage == 4 else t for t in self.jobs)
        audit = compare_reuse(baseline, replace(baseline, charges=changed))
        self.assertTrue(audit.preserved)
        self.assertEqual((audit.accepted, audit.prefix_cost, audit.excluded), ((6, 6), (10, 10), (5, 5)))
        self.assertEqual((out.incomplete_cost, out.incomplete_rows, out.unused_upgrade_cost), (3, 2, 2))
        self.assertEqual(out.eligible, ("beta", "alpha"))
        self.assertEqual(out.values, {"beta": (25, -55), "alpha": (7, 9)})
        self.assertEqual(integer_risk(out.values["beta"]), (-15, -55))
        self.assertEqual(integer_risk((-3, 1, 2, 2, 5)), (1, -2))
        for invalid in [(), (True, 3), (1.2, 2)]:
            with self.assertRaises(ValueError):
                integer_risk(invalid)

    def test_full_upgrade_and_zero_charge(self):
        a, b = self.d.entries
        d = replace(self.d, spent=(2, 8, 4), entries=(
            replace(a, stage=3, visits=5), replace(b, stage=3, cost=7)))
        marks = self.marks[:3] + [replace(self.marks[3], complete=True)]
        jobs = self.jobs[:8] + [replace(self.jobs[8], after=13), replace(self.jobs[9], before=13,
                                                                      after=14, complete=True)]
        out = ledger(d, jobs, marks)
        self.assertEqual((out.depth, out.draws, out.incomplete_cost, out.unused_upgrade_cost), (4, (2, 2), 0, 0))
        self.assertEqual(out.values["alpha"], (1, 101))
        free = [replace(j, limit=12) for j in jobs[:6]] + [replace(jobs[6], after=10, limit=12),
            replace(jobs[7], before=10, limit=12), replace(jobs[8], after=12, limit=12, complete=False)]
        out = ledger(replace(d, spent=(2, 8, 2), entries=(
            replace(a, stage=2, cost=7), replace(b, stage=2, visits=4, cost=5))), free, self.marks)
        self.assertEqual(out.depth, 3)
        self.assertEqual(out.unused_upgrade_cost, 2)

    def test_response_receipts_do_not_add_visits(self):
        base = PanelRun(self.d, tuple(self.jobs), tuple(self.marks))
        good = {(3, "alpha", 0): 2}

        def amend(index, receipts):
            rows = list(base.charges)
            rows[index] = replace(rows[index], reused_steps=2)
            return replace(base, charges=tuple(rows), response_counts=receipts).support()

        self.assertEqual(base.support(), amend(3, good))
        for pos, receipt in ((3, {}), (3, {(3, "alpha", 0): 1}), (3, {(4, "alpha", 0): 2}),
                             (2, {(3, "beta", 0): 2}), (7, {(4, "alpha", 0): 2}),
                             (3, good | {(3, "alpha", 1): 2})):
            with self.assertRaises(ValueError):
                amend(pos, receipt)

    def test_producer_must_be_present_on_this_draw(self):
        d = Decision("same-input", 96, (2, 2, 5), 2, 2, (
            Entry("a", 3, 4, 8, False), Entry("b", 3, 4, 1, True, True)))
        charges = [
            Charge(0,"a",0,0,1,96,0,25,True), Charge(0,"b",0,1,2,96,0,25,True),
            Charge(3,"a",0,2,4,96,1,23,True), Charge(3,"b",0,4,4,96,3,23,True,"a"),
            Charge(4,"a",0,4,5,96,3,19,True), Charge(4,"b",0,5,5,96,4,19,True,"a"),
            Charge(4,"a",1,5,9,96,0,18,True), Charge(4,"b",1,9,9,96,4,18,True,"a")]
        panels = [Batch(3,0,2,True), Batch(4,0,2,True), Batch(4,1,2,True)]
        evidence = {"a": (3,7), "b": (3,7)}
        result = ledger(d, charges, panels, projections=evidence)
        self.assertEqual(result.values, {"a": (19,18), "b": (19,18)})
        # Only the producer has a terminal query. Two reads do not give
        # the source or the consumer any extra votes, credit or costs.
        producer = charges[:4] + [replace(charges[4], composed_leaves=2)] + charges[5:]
        run = PanelRun(d, tuple(producer), tuple(panels), evidence, terminal_counts={("a", 0): 2})
        self.assertEqual(run.support(), result)
        for proof in (None, {}, {("a", 0): True}, {("b", 0): 2}, {("a", 1): 2},
                      {("a", 0): 1}, {("a", 0): 2, ("a", 1): 1}):
            with self.assertRaises(ValueError):
                replace(run, terminal_counts=proof).support()
        for i in (0, 2, 5):
            wrong = charges[:i] + [replace(charges[i], composed_leaves=2)] + charges[i+1:]
            with self.assertRaises(ValueError):
                replace(run, charges=tuple(wrong), terminal_counts={(charges[i].root, 0): 2}).support()
        for proof in (None, {}, {"a": 1}, {"a": 1, "b": 2}, {"a": None, "b": None}):
            with self.assertRaises(ValueError):
                ledger(d, charges, panels, projections=proof)
        for i, change in ((0, dict(shared_from="b")), (1, dict(value=24)),
                          (2, dict(shared_from="b")), (3, dict(shared_from="b")),
                          (5, dict(reused=3)), (7, dict(value=19)), (7, dict(shared_from=None)),
                          (7, dict(shared_from="unknown")), (7, dict(draw=2))):
            with self.assertRaises(ValueError):
                broken = charges[:i] + [replace(charges[i], **change)] + charges[i+1:]
                ledger(d, broken, panels, projections=evidence)

    def test_reject_evidence_corruption(self):
        j, m = self.jobs, self.marks
        for i, change in ((0, dict(stage=3)), (1, dict(limit=16)), (2, dict(reused=3)), (2, dict(value=True)),
                          (3, dict(root="beta")), (4, dict(draw=0)), (4, dict(after=11)), (5, dict(root="z")),
                          (6, dict(root="alpha")), (7, dict(reused=1)), (8, dict(before=11)),
                          (9, dict(complete=True)), (9, dict(complete=0))):
            with self.assertRaises(ValueError):
                ledger(self.d, j[:i] + [replace(j[i], **change)] + j[i+1:], m)
        for i, change in ((0, dict(stage=0)), (1, dict(size=1)), (2, dict(draw=1)), (3, dict(complete=True))):
            with self.assertRaises(ValueError):
                ledger(self.d, j, m[:i] + [replace(m[i], **change)] + m[i+1:])
        for jobs, groups in ((j, m[:-1]), (j[:-1], m), (j, m + m[-1:])):
            with self.assertRaises(ValueError):
                ledger(self.d, jobs, groups)


class ReuseTests(unittest.TestCase):
    @staticmethod
    def run_with(names=("send", "delay", "alternate"), share=True, draws=2,
                 winner="delay", changed=(), selected=("send", "delay", "alternate")):
        # Both dispatches have the same forecast. Waiting becomes preferable
        # on the second complete draw. Slot indices are not stable identities.
        costs, batches = [], []

        def cost(p, root, draw, value, bill, cached, source=None):
            before = costs[-1].after if costs else 0
            change = int((p, root, draw) == changed)
            costs.append(Charge(p, root, draw, before, before + bill, 96, cached,
                                value + change, True, source))

        for name in names:
            cost(0, name, 0, 7, 1, 0)
        for p, d, roots in [(3, 0, names)] + [(4, k, selected) for k in range(draws)]:
            batches.append(Batch(p, d, len(roots), True))
            producer = None
            for key in roots:
                value = (14 if key == "delay" else -1) if d else (6 if key == "delay" else 7)
                if share and key != "delay" and producer is not None:
                    cost(p, key, d, value, 0, p, producer)
                else:
                    cached = 0 if d else (3 if p == 4 else 1)
                    cost(p, key, d, value, 4 if d else 2, cached)
                    if key != "delay":
                        producer = key

        def bill(items):
            return sum(t.after - t.before for t in items)

        spent = tuple(bill(t for t in costs if t.stage == p) for p in (0, 3, 4))
        entries = tuple(Entry(k, 3 if k in selected else 2, 2 + draws * (k in selected),
                              bill(t for t in costs if t.root == k), k == winner, k == "alternate")
                        for k in names)
        decision = Decision(("same input", 612), 96, spent, len(selected), draws, entries)
        return PanelRun(decision, tuple(costs), tuple(batches), {k: k == "delay" for k in names})

    def test_more_evidence_can_change_choice(self):
        old = self.run_with(share=False, draws=1, winner="send")
        new = self.run_with()
        result = compare_reuse(old, new)
        self.assertTrue(result.preserved and result.changed_choice)
        self.assertEqual((result.prefix_cost, result.saved, result.spent), ((15, 11), 4, (15, 19)))
        self.assertEqual((result.rounds, result.accepted), ((1, 2), (9, 12)))
        self.assertEqual(compare_reuse(new, self.run_with(share=False)).saved, -8)

    def test_match_by_plan_and_report_any_release(self):
        old = self.run_with()
        shuffled = replace(old.decision, entries=tuple(reversed(old.decision.entries)))
        alternate = replace(old, decision=shuffled)
        self.assertTrue(compare_reuse(old, alternate).preserved)
        earlier = replace(old, charges=tuple(replace(t, limit=92) for t in old.charges))
        released = replace(earlier, finish_started=True, charges=tuple(
            replace(t, limit=96) if t.stage == 4 else t for t in earlier.charges))
        result = compare_reuse(earlier, released)
        self.assertTrue(result.preserved)
        self.assertEqual(result.final_limits, (92, 96))
        self.assertIn("screen_limit", compare_reuse(old, released).differences)

    def test_unchanged_winner_is_insufficient(self):
        old = self.run_with()
        rev = ("alternate", "delay", "send")
        cases = [
            ("offers", self.run_with(names=("send", "delay"), selected=("send", "delay"))),
            ("eligible", self.run_with(selected=("send", "delay"))),
            ("schedule", self.run_with(names=rev, selected=rev)),
            ("value", self.run_with(changed=(3, "delay", 0))),
            ("missing_evidence", self.run_with(draws=1, winner="send")),
            ("unexplained_choice", self.run_with(winner="send")),
        ]
        for name, other in cases:
            result = compare_reuse(old, other)
            self.assertFalse(result.preserved)
            self.assertIn(name, result.differences)
        altered = tuple(replace(e, optional=False) for e in old.decision.entries)
        result = compare_reuse(old, replace(old, decision=replace(old.decision, entries=altered)))
        self.assertIn("offers", result.differences)
        self.assertIsNone(result.saved)

    def test_mismatched_context_and_invalid_sharing(self):
        new = self.run_with()
        for other in (replace(new, decision=replace(new.decision, case=("same input", 613))),
                      replace(new, decision=replace(new.decision, budget=97)),
                      replace(new, projections={}),
                      replace(new, charges=tuple(reversed(new.charges)))):
            with self.assertRaises(ValueError):
                compare_reuse(new, other)


if __name__ == "__main__":
    unittest.main()
