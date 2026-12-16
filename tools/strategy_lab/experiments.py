"""Value of computation with one static risk objective on joint terminal results.

computation.audit_computations instead takes expectations of already-scored
utilities. Here the ex ante decision maker explicitly wants risk over
(realized results minus path fees). Probes reveal only their authorized
signals, never the row index. Outcomes can include persistent uncertainty
which no probe can resolve. An action must be executable throughout its
declared support. This benchmark assumes a supplied finite joint prior,
passive tests, additive elapsed ticks and no timeout. No new rule calls.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from functools import lru_cache
from typing import Hashable

from .computation import Probe, Reading, _options, _prepare
from .contingent import Preference
from .continuation import WorldSet, _exact, _ordered, _require


@dataclass(frozen=True)
class Step:
    test: bool
    key: Hashable  # Probe if test, otherwise the complete decision.


@dataclass(frozen=True)
class Policy:
    step: Step
    children: tuple[tuple[Reading, "Policy"], ...] = ()

    def after(self, reading: Reading):
        for seen, policy in self.children:
            if reading == seen:
                return policy
        raise ValueError("unmodeled result")


@dataclass(frozen=True)
class Result:
    stop: Q
    value: Q  # Score of the returned executable policy.
    ceiling: Q
    policy: Policy
    witnessed: tuple[Step, ...]  # Tied best witnessed first steps.
    possible: tuple[Step, ...]  # Cannot exclude, including ties.
    expected_ticks: Q
    peak_ticks: int
    states: int
    frontiers: int
    thresholds: int
    edges: int
    evaluations: int

    @property
    def complete(self):
        return self.value == self.ceiling and self.witnessed == self.possible


@dataclass(frozen=True)
class _Plan:
    policy: Policy
    utility: Q  # Unnormalized, at one fixed eta.
    spent: int   # Mass-weighted total future ticks.


def audit_experiments(panel: WorldSet, masses, values, tasks: tuple[Probe, ...], budget: int, *,
                      preference: Preference, price=0, expansions: int, grid: tuple | None = None) -> Result:
    """Arithmetic audit on a finite support, exponential worst case.

    masses are positive integers. Values and probe inputs use the same row
    contracts as audit_computations. All task costs and outcomes are known
    *distributions*, never the actual result before purchase. Test IDs are
    unique and a task may be purchased once. Reservations must fit even if
    actual charge will be smaller. Same signal but different observed costs
    are distinguishable. Retain the original threshold across new receipts.

    expansions limits the number of information states where more probes
    can be proposed, including the root. It is not a rule-transition budget.
    At a frontier the executable policy stops, the upper bound grants all
    remaining readings for free. A supplied grid must cover the whole range
    including all possible fees. None uses all relevant terminal knots.
    """
    rows, tasks, probes = _prepare(panel, values, tasks, budget, False)
    mass = _ordered(panel, masses)
    _require(all(type(n) is int and n > 0 for n in mass)
             and type(expansions) is int and expansions >= 0 and _exact(price) and price >= 0
             and isinstance(preference, Preference) and preference.integer is None, "invalid audit contract")
    weight, alpha = Q(preference.weight), Q(preference.alpha)
    total, atoms = sum(mass), tuple(range(len(mass)))
    tests = tuple(Step(True, q.key) for q in tasks)
    actions = tuple(Step(False, key) for key, _ in rows)
    fixed = tuple(preference.score(v, mass) for _, v in rows)
    root = (atoms, budget, 0)
    # Distinguish hidden terminal variation from observations. Even the
    # relaxed oracle at a frontier must share one action among equal tapes.
    signature = tuple(tuple(col[i] for _, col, _ in probes) for i in atoms)
    moves, cut = {}, {}
    pending = [root]
    seen = {root}
    expanded = edges = 0
    for state in pending:
        ids, credit, done = state
        options = tuple(_options(probes, ids, credit, done, False))
        if not options:
            moves[state] = ()
            continue
        if expanded >= expansions:
            groups = {}
            for i in ids:
                groups.setdefault(signature[i], []).append(i)
            cut[state] = tuple(tuple(g) for g in groups.values())
            moves[state] = ()
            continue
        expanded += 1
        choices = []
        for k, parts in options:
            branches = []
            for (ticks, ok, signal), subset in parts:
                _require(ok, "incomplete test")
                child = (subset, credit - ticks, done | (1 << k))
                branches.append((Reading(ticks, signal), child))
                edges += 1
                if child not in seen:
                    pending.append(child)
                    seen.add(child)
            choices.append((tests[k], tuple(branches)))
        moves[state] = tuple(choices)
    if grid is None:
        # Knots include all feasible leaves and those of the relaxed
        # stopping policies. At a frontier their residual price is zero.
        knots = sorted({v[i] - price * (budget - credit)
                        for ids, credit, _ in pending for i in ids for _, v in rows})
    else:
        low = min(min(v) for _, v in rows) - price * budget
        high = max(max(v) for _, v in rows)
        _require(type(grid) is tuple and grid and all(_exact(x) for x in grid)
                 and grid[0] <= low and grid[-1] >= high and all(a < b for a, b in zip(grid, grid[1:])),
                 "insufficient grid")
        knots = grid
    evaluations = 0
    bounds = {}
    best = {}
    sizes = {ids: sum(mass[i] for i in ids) for ids, _, _ in pending}

    def replay(policy):
        net, used = [], []
        table = {q.key: p[1] for q, p in zip(tasks, probes)}
        actions_by_key = dict(rows)
        for i in atoms:
            branch, spent = policy, 0
            while branch.step.test:
                reading = table[branch.step.key][i]
                spent += reading.ticks
                branch = branch.after(reading)
            net.append(actions_by_key[branch.step.key][i] - spent * price)
            used.append(spent)
        return preference.score(net, mass), max(used)

    for eta in knots:
        # Scores are additive only inside this fixed-threshold pass.
        @lru_cache(None)
        def utility(i, k, credit):
            nonlocal evaluations
            evaluations += 1
            z = rows[k][1][i] - (budget - credit) * price
            return mass[i] * ((1 - weight) * z + weight * (eta - Q(max(eta - z, 0)) / alpha))

        memo = {}
        for state in reversed(pending):
            ids, credit, _ = state
            options = []
            for k, step in enumerate(actions):
                u = sum(utility(i, k, credit) for i in ids)
                options.append((_Plan(Policy(step), u, 0), u))
            for step, branches in moves[state]:
                ancestors = []
                u = paid = upper = 0
                for reading, child in branches:
                    plan, cap = memo[child]
                    u += plan.utility
                    paid += plan.spent + reading.ticks * sizes[child[0]]
                    upper += cap
                    ancestors.append((reading, plan.policy))
                options.append((_Plan(Policy(step, tuple(ancestors)), u, paid), upper))
            chosen = max((p for p, _ in options), key=lambda p: (p.utility, -p.spent))
            ub = max(cap for _, cap in options)
            if state in cut:
                ub = sum(max(sum(utility(i, k, credit) for i in group) for k in range(len(rows)))
                         for group in cut[state])
            memo[state] = chosen, ub
            if state == root:
                for plan, cap in options:
                    key = plan.policy.step
                    score, peak = replay(plan.policy)
                    assert score >= plan.utility / total and peak <= budget
                    if key not in best or (score, -plan.spent) > best[key][:2]:
                        best[key] = score, -plan.spent, peak, plan.policy
                    bounds.setdefault(key, []).append(cap / total)
                if state in cut:
                    for k, _ in _options(probes, ids, credit, 0, False):
                        bounds.setdefault(tests[k], []).append(ub / total)

    def envelope(caps):
        result = max(caps)
        if grid is not None:
            for a, b, l, r in zip(caps, caps[1:], knots, knots[1:]):
                result = max(result, (1-alpha)*a + alpha*b + weight*(1-alpha)*(r-l))
        return result

    # An exact stopping score is available regardless of the grid.
    ceiling = {s: envelope(c) if s.test else best[s][0] for s, c in bounds.items()}
    value, minus_paid, peak, policy = max(best.values(), key=lambda z: z[:2])
    tied = tuple(s for s in bounds if s in best and best[s][0] == value)
    possible = tuple(s for s, z in ceiling.items() if z >= value)
    _require(set(tied) <= set(possible), "invalid certificate")
    return Result(max(fixed), value, max(ceiling.values()), policy, tied, possible,
                  Q(-minus_paid, total), peak, len(pending), len(cut), len(knots), edges, evaluations)
