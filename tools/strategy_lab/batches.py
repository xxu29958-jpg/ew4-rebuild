"""Verify staged search costs and reconstruct the exact common evidence, offline.

Root keys are semantic identities supplied by the adapter. Charges carry the
same fields as search::Trial. Batches mirror search::Panel, including failed
ones. This ledger describes fixed-screen staged selection. With the legacy
variable screen, a failed final upgrade can restrict eligibility to an
unreported subset. Such a fallback requires extra selection evidence.
"""
from collections import Counter
from dataclasses import dataclass
from typing import Hashable, Iterable, Mapping

from .competition import Decision


@dataclass(frozen=True)
class Charge:
    stage: int
    root: Hashable
    draw: int
    before: int
    after: int
    limit: int
    reused: int
    value: int
    complete: bool
    shared_from: Hashable | None = None
    composed_leaves: int = 0
    reused_steps: int = 0

    @property
    def followup_cost(self) -> int:
        """Paid work beyond the initial projection in this trial.

        Use after verifying the trace. A reused prefix costs nothing
        here. A fresh projection consumes the first unit if one was
        available. Partial rows still count toward actual expenditure.
        """
        _ints(self.before, self.after, self.limit, self.reused)
        _check(0 <= self.before <= self.after <= self.limit, "invalid cursor")
        paid = self.after - self.before
        return paid if self.reused else max(0, paid - 1)


@dataclass(frozen=True)
class Batch:
    stage: int
    draw: int
    size: int
    complete: bool


@dataclass(frozen=True)
class Support:
    # Highest comparable row for each root, including eliminated candidates.
    values: dict
    eligible: tuple
    depth: int
    draws: tuple
    limit: int
    incomplete_cost: int
    incomplete_rows: int
    unused_upgrade_cost: int


def _check(ok, why):
    if not ok:
        raise ValueError(why)


def _ints(*fields):
    _check(all(type(v) is int for v in fields), "expected integer accounting")


def integer_risk(values: Iterable[int]) -> tuple[int, int]:
    """Reconstruct the mean and lower quarter, truncating signed values toward zero."""
    sample = sorted(values)
    _check(bool(sample), "empty support")
    _ints(*sample)
    n = len(sample)

    def divide(total):
        return total // n if total >= 0 else -((-total) // n)

    # Give every observation four equal parts and take the n lowest.
    return divide(sum(sample)), divide(sum(sample[i // 4] for i in range(n)))


def ledger(d: Decision, charges: Iterable[Charge], batches: Iterable[Batch], *,
           projections: Mapping[Hashable, Hashable] | None = None, finish_started: bool = False,
           terminal_counts: Mapping[tuple[Hashable, int], int] | None = None,
           response_counts: Mapping[tuple[int, Hashable, int], int] | None = None,
           extend_final_draws: bool = False, resolves_at_limit: bool = False) -> Support:
    """Check screens, nested cohorts, contiguous billing and fixed-stage fallback.

    For shared rows the caller must independently certify equal raw projections
    on every column in this decision. Never infer equality from the scores.
    For composed terminal values, provide the adapter's independently
    checked count by (root, draw) for producers only. These are neither
    fresh transitions nor extra observations. Never estimate them from
    a lower bill or a repeat of the same score.
    A response read requires an adapter receipt keyed by stage, recipient
    and draw. A producer must already have completed this draw. A copied
    result or an upgrade with existing replies cannot claim the read again.
    Paid work on a failed batch includes its completed members. A full fourth
    step can also be unused if it did not upgrade every third-step draw.
    Both remain in total charges. Neither enters the returned values.
    finish_started releases vacant slots for the final panel. Support.limit
    is the earlier admission cap. extend_final_draws declares a fixed
    projection roster and the fresh suffix policy. Its payment caps hold
    room for later producers. With resolves_at_limit, the adapter can return
    an exact answer at zero credit or a distinct failure on the first
    unpaid request. Never infer these policies from the trace.
    A recorded prefix cannot prove why an unattempted draw was skipped.
    """
    _ints(d.budget, d.finalists, d.shared_draws, *d.spent)
    n = len(d.entries)
    _check(len(d.spent) == 3 and d.spent[0] == n and n >= 2, "not a staged decision")
    for e in d.entries:
        _ints(e.stage, e.visits, e.cost)
        _check(type(e.optional) is bool and type(e.selected) is bool, "invalid root flags")
    items = list(charges)
    _check(len(items) >= n, "missing screens")
    available = {e.key for e in d.entries}
    _check(type(finish_started) is bool and type(extend_final_draws) is bool
           and type(resolves_at_limit) is bool and (not resolves_at_limit or extend_final_draws),
           "invalid final-stage policy")
    confirmation = int(not resolves_at_limit)
    limit = items[0].limit
    cursor = 0
    paid, visits, stages = Counter(), Counter(), Counter()
    verified = {} if terminal_counts is None else dict(terminal_counts)
    responses = {} if response_counts is None else dict(response_counts)
    for value in (*verified.values(), *responses.values()):
        _ints(value)
        _check(value > 0, "invalid effect count")
    for t in items:
        _ints(t.stage, t.draw, t.before, t.after, t.limit, t.reused, t.value, t.composed_leaves)
        _ints(t.reused_steps)
        if t.reused_steps:
            _check(t.stage in (3, 4) and t.shared_from is None and t.reused < 3 and
                   responses.pop((t.stage, t.root, t.draw), None) == t.reused_steps,
                   "unproven response transition")
        if t.composed_leaves:
            _check(t.stage == 4 and t.shared_from is None and t.before < t.limit and
                   verified.pop((t.root, t.draw), None) == t.composed_leaves,
                   "unproven terminal effect")
        _check(type(t.complete) is bool and t.root in available and t.stage in (0, 3, 4), "unknown charge")
        cap = d.budget if t.stage == 4 and finish_started else limit
        _check(cursor == t.before <= t.after <= t.limit <= cap <= d.budget, "invalid cursor")
        if not (extend_final_draws and t.stage == 4):
            _check(t.limit == cap, "unexpected local limit")
        _check(t.complete or t.after == t.limit, "unexplained truncation")
        paid[t.root] += t.after - cursor
        stages[t.stage] += t.after - cursor
        visits[t.root] += t.complete
        cursor = t.after
    _check(not responses, "unused response transition")
    _check(not verified, "unused terminal effect")
    _check(tuple(stages[i] for i in (0, 3, 4)) == d.spent, "unbalanced phase costs")
    for e in d.entries:
        _check((paid[e.key], visits[e.key]) == (e.cost, e.visits), "unbalanced root costs or visits")
    order = tuple(t.root for t in items[:n])
    _check(set(order) == available, "repeated or missing screen")
    for t in items[:n]:
        _check(t.shared_from is None, "shared screen")
        _check((t.stage, t.draw, t.reused, t.after - t.before, t.complete) == (0, 0, 0, 1, True),
               "invalid screen")
    base = {t.root: (t.value,) for t in items[:n]}
    positions = {k: i for i, k in enumerate(order)}
    attempt, series, done, rejected = {}, {}, Counter(), set()
    unused = lost = lost_rows = 0
    final_cap = d.budget if finish_started else limit
    final_sources = ()
    last, index = 3, n
    for g in batches:
        _ints(g.stage, g.draw, g.size)
        p = g.stage
        _check(type(g.complete) is bool and last <= p <= 4 and p not in rejected
               and g.draw == done[p] and g.draw < (2 if p == 3 else 64), "unexpected panel")
        parent = order if p == 3 else tuple(series.get(3, ()))
        _check(2 <= g.size <= len(parent), "panel without sufficient parents")
        last = p
        start = index
        keys = []
        producers = {}
        unseen = 0
        if extend_final_draws and p == 4:
            _check(done[3] > 0 and index < len(items), "missing prior comparison")
            if g.draw >= done[3]:
                _check(len(final_sources) == g.size, "missing producer roster")
                width = final_sources.count(None)
                before = items[index].before
                if limit - before < 9 * width:
                    _check(3 not in rejected and final_cap - before >= width + confirmation,
                           "unaffordable or previously attempted extension")
                    unseen = width
        for slot in range(g.size):
            _check(index < len(items), "missing member")
            t = items[index]
            index += 1
            _check((t.stage, t.draw) == (p, g.draw) and t.root in parent, "unknown member")
            _check(not keys or positions[t.root] > positions[keys[-1]], "changed canonical order")
            keys.append(t.root)
            expected = 3 if p == 4 and t.draw < done[3] else 1 if t.draw == 0 else 0
            source = t.shared_from
            _check(not t.reused_steps or producers, "missing complete response producer")
            if extend_final_draws and p == 4:
                if final_sources:
                    _check(slot < len(final_sources) and source == final_sources[slot],
                           "producer changed across draws")
                ceiling = final_cap
                if unseen and source is None:
                    unseen -= 1
                    if unseen:
                        ceiling -= unseen + confirmation
                _check(t.limit == ceiling, "wrong producer reservation")
            if source is None:
                _check(t.reused == expected and (expected or t.after > t.before or not t.complete),
                       "invalid cached prefix")
                if t.complete:
                    producers[t.root] = t.value
            else:
                _check(projections is not None and projections.get(source) is not None and
                       projections.get(t.root) == projections[source] and
                       source in producers and base[source] == base[t.root], "unproven projection")
                _check(t.complete and t.reused == p and t.before == t.after and t.value == producers[source],
                       "invalid shared result")
            if not t.complete:
                break
        _check(g.complete == items[index - 1].complete, "incorrect joint completion")
        if p in attempt:
            _check(g.size == len(attempt[p]) and tuple(keys) == attempt[p][:len(keys)], "changed batch")
        if g.complete:
            attempt[p] = tuple(keys)
            if extend_final_draws and p == 4 and not final_sources:
                final_sources = tuple(t.shared_from for t in items[start:index])
            dest = series.setdefault(p, {k: [] for k in keys})
            done[p] += 1
            for t in items[start:index]:
                dest[t.root].append(t.value)
                if p == 4:
                    unused += t.after - t.before
        else:
            rejected.add(p)
            lost += items[index - 1].after - items[start].before
            lost_rows += index - start
    _check(index == len(items), "trailing charge")
    _check(not 0 < done[4] < done[3] or 4 in rejected, "missing upgrade attempt")
    depth = 1
    eligible = order
    reached = {k: 1 for k in order}
    for p in (3, 4):
        if not done[p] or (p == 4 and done[p] < done[3]):
            continue
        if p == 4:
            unused = 0
        depth, stage = p, p - 1
        eligible = attempt[p]
        for k, values in series[p].items():
            base[k] = tuple(values)
            reached[k] = stage
    _check(all(reached[e.key] == e.stage for e in d.entries), "inconsistent comparable stage")
    _check(d.winner.key in eligible and len(eligible) == d.finalists and
           len(base[d.winner.key]) == d.shared_draws, "inconsistent adjudication")
    return Support(base, eligible, depth, (done[3], done[4]), limit, lost, lost_rows, unused)


@dataclass(frozen=True)
class PanelRun:
    """One set of recorded trials, with the adapter's original policy.

    Decision.case must bind viewpoint, state, rules, random schedule, scoring
    and tie policy. Entries use semantic commitment keys. Projection keys only
    justify reuse within this run and need not have the same names in another.
    """

    decision: Decision
    charges: tuple[Charge, ...]
    batches: tuple[Batch, ...]
    projections: Mapping | None = None
    finish_started: bool = False
    terminal_counts: Mapping | None = None
    extend_final_draws: bool = False
    resolves_at_limit: bool = False
    response_counts: Mapping | None = None

    def support(self) -> Support:
        return ledger(self.decision, self.charges, self.batches, projections=self.projections,
                      finish_started=self.finish_started, terminal_counts=self.terminal_counts,
                      response_counts=self.response_counts,
                      extend_final_draws=self.extend_final_draws, resolves_at_limit=self.resolves_at_limit)


@dataclass(frozen=True)
class ReuseComparison:
    """Evidence and spend, before and after a computation change.

    Prefix costs end at the last common accepted row. Rejected work stays in
    totals. A negative saving is reported, never treated as an extra credit.
    """
    differences: tuple[str, ...]
    accepted: tuple[int, int]
    rounds: tuple[int, int]
    spent: tuple[int, int]
    excluded: tuple[int, int]
    prefix_cost: tuple[int, int] | None
    final_limits: tuple[int, int]
    changed_choice: bool

    @property
    def preserved(self):
        return not self.differences

    @property
    def saved(self):
        if self.prefix_cost is None:
            return None
        return self.prefix_cost[0] - self.prefix_cost[1]


def compare_reuse(control: PanelRun, treatment: PanelRun) -> ReuseComparison:
    """Verify both ledgers and check for preservation or extension of common evidence.

    Detect a change of admission even if a different cutoff yields the same
    winner. A new horizon needs a separate comparison. Extra complete draws
    on the established panel may change the choice. Rejected or incompletely
    upgraded rows confer no evidence. This check covers observed comparisons;
    only the adapter can attest to domain equivalence or execution effects.
    Report changes in final caps even with intact evidence. Isolate those
    independently before attributing gains to sharing.
    """
    a, b = control.decision, treatment.decision
    _check(a.case == b.case and a.budget == b.budget, "unmatched inputs or budgets")

    def review(run):
        _check(isinstance(run.charges, tuple) and isinstance(run.batches, tuple),
               "provide stable tuples of charges and batches")
        support = run.support()
        # The contender values that produced admission matter even for a root
        # whose final score uses only fourth-step values.
        rows = [t for t in run.charges if t.stage == 0 or
                (t.stage == 3 and t.draw < support.draws[0]) or
                (t.stage == 4 and support.depth == 4 and t.draw < support.draws[1])]
        return support, rows

    x, left = review(control)
    y, right = review(treatment)
    names = []
    if {(e.key, e.optional) for e in a.entries} != {(e.key, e.optional) for e in b.entries}:
        names.append("offers")
    if x.limit != y.limit:
        names.append("screen_limit")
    if x.depth != y.depth:
        names.append("horizon")
    if x.eligible != y.eligible:
        names.append("eligible")
    if len(right) < len(left):
        names.append("missing_evidence")
    for old, new in zip(left, right):
        if (old.stage, old.root, old.draw) != (new.stage, new.root, new.draw):
            names.append("schedule")
            break
        if old.value != new.value:
            names.append("value")
            break
    changed = a.winner.key != b.winner.key
    prefix = None if names else (left[-1].after, right[len(left)-1].after)
    if prefix is not None and changed and len(left) == len(right):
        names.append("unexplained_choice")
    return ReuseComparison(tuple(names), (len(left), len(right)), (a.shared_draws, b.shared_draws),
                           (sum(a.spent), sum(b.spent)),
                           (x.incomplete_cost + x.unused_upgrade_cost, y.incomplete_cost + y.unused_upgrade_cost),
                           prefix, (a.budget if control.finish_started else x.limit,
                                    b.budget if treatment.finish_started else y.limit), changed)
