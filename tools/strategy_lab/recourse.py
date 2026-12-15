"""Finite recourse on declared information sets, using already paid outcomes.

A Study has a single signal and a RecourseTree supports several stages.
World IDs are never observations. The adapter certifies actor,
visibility, joint feasibility, payment, and the externally fixed responses.
"""
from bisect import bisect_left
from dataclasses import dataclass
from fractions import Fraction as Q
from itertools import product
from typing import Hashable, Iterable

from .continuation import Best, Objective, Segment, WorldSet


def _check(ok, reason):
    if not ok:
        raise ValueError(reason)


def _risk(weight, alpha):
    _check(type(weight) in (Q, int) and 0 <= weight <= 1 and type(alpha) in (Q, int) and
           0 < alpha <= 1, "need exact risk parameters")


@dataclass(frozen=True)
class Observation:
    world: Hashable
    signal: Hashable
    mass: int


@dataclass(frozen=True)
class Payoff:
    world: Hashable
    action: Hashable
    total: int


@dataclass(frozen=True)
class Study:
    """The prior and each authorized menu are declared independently of scores.

    The order of menus is the order of a complete policy. Each world belongs
    to one signal. All actions on that signal must cover exactly those worlds.
    Use distinct exogenous atoms for random consequences of the same action.
    """
    scope: WorldSet
    observations: tuple[Observation, ...]
    menus: tuple[tuple[Hashable, tuple], ...]
    outcomes: tuple[Payoff, ...]

    def __post_init__(self):
        _check(isinstance(self.scope, WorldSet) and all(type(v) is tuple
               for v in (self.observations, self.menus, self.outcomes)), "mutable or missing input")
        signals = {}
        for o in self.observations:
            _check(isinstance(o, Observation) and o.world not in signals and
                   o.signal is not None and type(o.mass) is int and o.mass > 0,
                   "invalid world, signal or mass")
            signals[o.world] = o.signal
        _check(signals.keys() == set(self.scope.worlds), "incomplete prior")
        options = {}
        for signal, menu in self.menus:
            _check(signal not in options and type(menu) is tuple and menu and
                   len(set(menu)) == len(menu) and None not in menu, "ambiguous or empty menu")
            options[signal] = menu
        _check(options.keys() == set(signals.values()), "undeclared information set")
        missing = {(k, a) for k, s in signals.items() for a in options[s]}
        for item in self.outcomes:
            _check(isinstance(item, Payoff), "invalid outcome")
            key = (item.world, item.action)
            _check(key in missing and type(item.total) is int, "unexpected or duplicated payoff")
            missing.remove(key)
        _check(not missing, "unsupported continuation")

    def _bundles(self):
        outcomes = {(p.world, p.action): p.total for p in self.outcomes}
        groups = {s: [] for s, _ in self.menus}
        for o in self.observations:
            groups[o.signal].append(o)
        return tuple({a: tuple((outcomes[o.world, a], o.mass) for o in groups[s])
                      for a in menu} for s, menu in self.menus)

    def _partition(self, labels):
        if labels is None:
            labels = tuple(range(len(self.menus)))
        _check(len(labels) == len(self.menus) and None not in labels, "missing compression label")
        groups = {}
        for i, label in enumerate(labels):
            groups.setdefault(label, []).append(i)
        return tuple(tuple(members) for members in groups.values())


@dataclass(frozen=True)
class Envelope:
    threshold: int
    # Exactly one choice per group, shared by all the positions in that group.
    choices: tuple[tuple, ...]


@dataclass(frozen=True)
class Optimum:
    score: Q
    groups: tuple[tuple[int, ...], ...]
    envelopes: tuple[Envelope, ...]
    evaluations: int
    available: int

    def policies(self):
        """Emit each policy once even when optimal at several thresholds."""
        seen = set()
        n = sum(map(len, self.groups))
        for envelope in self.envelopes:
            for chosen in product(*envelope.choices):
                policy = [None] * n
                for indices, choice in zip(self.groups, chosen, strict=True):
                    for i in indices:
                        policy[i] = choice
                key = tuple(policy)
                if key not in seen:
                    seen.add(key)
                    yield key


def solve_independent(study: Study, *, weight=Q(1, 4), alpha=Q(1, 4),
                      labels=None, prune=True) -> Optimum:
    """Continuous fixed root risk on a rectangular family of legal policies.

    Equal labels impose a common complete action. Do not use when switches,
    resources, policy-level preferences or other restrictions couple choices
    across groups. In that case supply whole plans to score_policies.
    """
    _risk(weight, alpha)
    m, n = weight.numerator, weight.denominator
    a, d = alpha.numerator, alpha.denominator
    groups = study._partition(labels)
    options = study._bundles()
    mass = sum(o.mass for o in study.observations)
    tables, levels = [], set()
    for indices in groups:
        table = {}
        for action in options[indices[0]]:
            if not all(action in options[i] for i in indices):
                continue
            values = tuple(e for i in indices for e in options[i][action])
            levels.update(y for y, _ in values)
            table[action] = ((n-m)*a*sum(y*p for y, p in values),
                             a*sum(p for _, p in values), values)
        _check(table, "no common legal action")
        tables.append(table)
    thresholds = sorted(levels)
    best, envelopes, count = None, [], 0

    def trial(i):
        nonlocal best, envelopes, count
        count += 1
        eta = thresholds[i]
        score, choices = 0, []
        for table in tables:
            values = {action: base + m*(p*eta - d*sum((eta-y)*q for y, q in exits if y < eta))
                      for action, (base, p, exits) in table.items()}
            high = max(values.values())
            score += high
            choices.append(tuple(k for k, v in values.items() if v == high))
        if best is None or score > best:
            best, envelopes = score, []
        if score == best:
            envelopes.append(Envelope(eta, tuple(choices)))
        return score

    def scan(l, r, low, high):
        if r - l < 2:
            return
        # V(t) is bounded above by both endpoint cones. The first actual
        # threshold that can reach the incumbent from the left also has the
        # largest right-hand bound among those still eligible. Preserve ties.
        if m:
            slope = m*a*mass
            first = thresholds[l] + (best-low+slope-1)//slope
            j = bisect_left(thresholds, first, l + 1, r)
            if j == r or high + m*(d-a)*mass*(thresholds[r]-thresholds[j]) < best:
                return
        mid = (l + r) // 2
        value = trial(mid)
        scan(mid, r, value, high)
        scan(l, mid, low, value)

    end = len(thresholds)-1
    if prune and end:
        scan(0, end, trial(0), trial(end))
    else:
        for i in range(end+1):
            trial(i)
    return Optimum(Q(best, n*a*mass), groups, tuple(sorted(envelopes, key=lambda e: e.threshold)),
                   count, len(thresholds))


def _totals(values):
    """Integral S and four times the integral of the bottom quarter."""
    mass = sum(p for _, p in values)
    total = sum(p*y for y, p in values)
    remaining, tail = mass, 0
    for y, p in sorted(values):
        take = min(remaining, p*4)
        tail += take*y
        remaining -= take
        if not remaining:
            break
    return mass, total, tail


def score_policies(study: Study, policies: Iterable[tuple[tuple, Objective]]) -> Best:
    """Exact rational audit of the engineering score of complete policies.

    Each supplied policy must be feasible *as a whole*. Additional global
    constraints or fixed observation labels must be applied by the caller.
    Never combines independent local optima. Supply only the net adjustment
    which has not already been paid in the outcomes. Match the native float
    and actual tie-break independently before using any result online.
    """
    menus = study._bundles()
    seen, winners = set(), []
    best = None
    for policy, objective in policies:
        _check(type(policy) is tuple and len(policy) == len(menus) and policy not in seen
               and isinstance(objective, Objective), "missing or duplicate complete policy")
        seen.add(policy)
        values = []
        for table, choice in zip(menus, policy, strict=True):
            _check(choice in table, "illegal continuation")
            values.extend(table[choice])
        mass, s, t = _totals(values)
        mean, tail = int(Q(s, mass)), int(Q(t, mass))
        _, score = objective.apply(mean, tail)
        if best is None or score > best:
            best, winners = score, []
        if score == best:
            winners.append(policy)
    _check(winners, "no certified feasible policy")
    return Best(best, tuple(winners))


@dataclass(frozen=True)
class Decision:
    """One authorized observation history, with actions and conditional branches."""
    history: Hashable
    actions: tuple[tuple[Hashable, tuple["Branch", ...]], ...]


@dataclass(frozen=True)
class Branch:
    mass: int
    end: int | Q | Decision
    interval: Segment = Segment()


@dataclass(frozen=True)
class Step:
    history: Hashable
    reach: Q
    gap: Q
    best_actions: tuple


@dataclass(frozen=True)
class Loss:
    """At a specified threshold this may only be an upper bound on loss."""
    optimum: Q
    threshold: Q
    threshold_gap: Q
    steps: tuple[Step, ...]

    @property
    def total(self):
        return self.threshold_gap + sum(s.reach * s.gap for s in self.steps)


class RecourseTree:
    """Static risk on a small declared single-actor tree. No new draws.

    Actions below distinct observations must be freely combinable. Each
    history occurs once, after actions and observations known to this actor.
    Hidden outcomes need to stay *inside* the same branch as a conditional
    law until observable. A hidden running total cannot create two decisions.
    In that case carry the correlation to the terminal totals in the adapter.
    Use whole policies instead if these requirements cannot be met.

    Pay once for the table of expected root utilities at each terminal
    threshold. Reuse it across policy queries. This is an offline diagnostic,
    not a recursive evaluation of integer scores.
    """

    def __init__(self, root: Decision, *, weight=Q(1, 4), alpha=Q(1, 4)):
        _risk(weight, alpha)
        self._tree = {}
        used, levels = set(), set()

        def prepare(node, prefix):
            _check(isinstance(node, Decision) and node.history is not None and node.history not in used
                   and type(node.actions) is tuple and node.actions, "invalid or repeated history")
            used.add(node.history)
            table = {}
            for action, branches in node.actions:
                _check(action is not None and action not in table and type(branches) is tuple and branches,
                       "invalid or repeated action")
                _check(all(isinstance(b, Branch) and type(b.mass) is int and b.mass > 0 and
                           isinstance(b.interval, Segment) for b in branches), "invalid branch")
                mass = sum(b.mass for b in branches)
                rows = []
                for branch in branches:
                    clock = prefix.then(branch.interval)
                    if isinstance(branch.end, Decision):
                        prepare(branch.end, clock)
                        rows.append((Q(branch.mass, mass), branch.end.history, None))
                    else:
                        value = Q(clock.value(branch.end))
                        levels.add(value)
                        rows.append((Q(branch.mass, mass), None, value))
                table[action] = tuple(rows)
            # Postorder puts every continuation before its parent.
            self._tree[node.history] = table

        prepare(root, Segment())
        self._root = root.history
        self._tables = {}
        for eta in sorted(levels):
            utilities = {y: (1-weight)*y + weight*(eta - max(Q(), eta-y)/alpha) for y in levels}
            table = {}
            for h, menu in self._tree.items():
                scores = {a: sum(p * (utilities[y] if k is None else table[k][0])
                                 for p, k, y in rows) for a, rows in menu.items()}
                table[h] = max(scores.values()), scores
            self._tables[eta] = table
        self.optimum = max(t[self._root][0] for t in self._tables.values())
        self.thresholds = tuple(self._tables)

    def loss(self, policy, *, threshold=None) -> Loss:
        """Minimize the loss expression over thresholds unless one is specified.

        A supplied threshold is one of the tested terminal values. An
        optimal threshold for the *policy* gives its actual loss. An optimal
        threshold for the *tree* need not work. Any extra policy entries for
        unreachable histories must still be legal.
        """
        _check(all(h in self._tree and a in self._tree[h] for h, a in policy.items()),
               "unknown history or action")
        if threshold is not None:
            _check(type(threshold) in (int, Q) and threshold in self._tables, "unknown threshold")
        reach = {self._root: Q(1)}
        for h in reversed(self._tree):
            if h not in reach:
                continue
            _check(h in policy, "missing action for reachable history")
            for p, k, _ in self._tree[h][policy[h]]:
                if k is not None:
                    reach[k] = reach[h] * p

        def at(eta):
            table = self._tables[eta]
            steps = []
            for h, p in reach.items():
                best, values = table[h]
                ties = tuple(a for a, v in values.items() if v == best)
                steps.append(Step(h, p, best - values[policy[h]], ties))
            return Loss(self.optimum, eta, self.optimum - table[self._root][0], tuple(steps))

        if threshold is not None:
            return at(Q(threshold))
        return min(map(at, self.thresholds), key=lambda item: item.total)
