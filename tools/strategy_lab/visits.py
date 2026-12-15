"""Audit individual UCB visits without resimulating a decision.

Supply semantic root identities and a common draw schedule. A retained response
can be only a prefix, and hitting the limit need not mean any option was missed.
The action keys describe the path in the tree, not global object identities.
"""
from collections import Counter
from dataclasses import dataclass
from typing import Hashable, Iterable

from .competition import Decision, compare


@dataclass(frozen=True)
class Visit:
    root: Hashable
    draw: int
    before: int
    limit: int
    after: int
    value: int
    accepted: bool
    depth: int
    reply_cut: bool
    spent: tuple
    choices: tuple
    keys: tuple
    composed_leaves: int = 0
    extension: bool = False
    pending_layer: int = 0

    def __post_init__(self):
        if any(type(flag) is not bool for flag in (self.accepted, self.reply_cut, self.extension)):
            raise ValueError("bad tree flags")
        if any(not isinstance(t, tuple) or len(t) != 3 for t in (self.spent, self.choices, self.keys)):
            raise ValueError("bad tree dimensions")
        fields = (self.draw, self.before, self.limit, self.after, self.value, self.depth,
                  self.composed_leaves, self.pending_layer)
        if any(type(x) is not int for x in fields + self.spent + self.choices + self.keys):
            raise ValueError("expected integer visit data")
        if self.draw < 0 or not 0 <= self.before < self.after <= self.limit or not 1 <= self.depth <= 4:
            raise ValueError("bad tree interval")
        if min(self.spent + self.choices) < 0 or 1 + sum(self.spent) != self.after - self.before:
            raise ValueError("unbalanced tree path")
        for k, count in enumerate(self.choices):
            if (count > 0) != (k + 1 < self.depth) or (not count and self.keys[k]):
                raise ValueError("inconsistent tree path")
            # A search can pay to discover that there is no next action.
            if k >= self.depth and self.spent[k]:
                raise ValueError("charge after a missing action")
        if self.reply_cut and (self.after != self.limit or any(self.spent[1:])):
            raise ValueError("invalid response cutoff")
        if self.composed_leaves < 0 or (self.composed_leaves and self.depth < 3):
            raise ValueError("invalid paid leaves")
        if self.extension:
            if self.pending_layer not in (0, 2, 3, 4) or self.accepted != (self.pending_layer == 0):
                raise ValueError("invalid extension support")
            if self.reply_cut != (self.pending_layer == 2):
                raise ValueError("mismatched extension cutoff")
            if self.pending_layer:
                if self.after != self.limit or self.pending_layer > self.depth + 1:
                    raise ValueError("impossible pending layer")
                if self.pending_layer < 4 and (self.composed_leaves or self.spent[2] or self.choices[2]):
                    raise ValueError("advanced an incomplete extension")
        elif self.pending_layer or (not self.accepted and (self.depth != 1 or not self.reply_cut)):
            raise ValueError("invalid response rollback")


def ledger(d: Decision, paths: Iterable[Visit]) -> dict:
    """Reconcile a resolved tree decision with one screen per legal root."""
    if any(type(e.optional) is not bool or type(e.selected) is not bool for e in d.entries):
        raise ValueError("invalid root flags")
    keys = {e.key for e in d.entries}
    if (d.shared_draws or len(d.spent) != 3 or d.spent[0] != len(keys) or d.spent[1] or
            any(type(x) is not int for x in (*d.spent, d.finalists, d.budget, d.shared_draws))):
        raise ValueError("not a resolved tree decision")
    cursor = d.spent[0]
    out, paid, used, depth = {}, Counter(), Counter(), Counter()
    released = stopped = False
    savings = 0
    for v in paths:
        if stopped or (released and not v.extension):
            raise ValueError("invalid extension order")
        if v.extension and not released:
            if not savings or cursor + savings < d.budget - 1:
                raise ValueError("extension before the reference boundary")
            released = True
        savings += v.composed_leaves
        stopped = v.pending_layer != 0
        key = v.root, v.draw
        if key in out or v.root not in keys or v.before != cursor or v.limit > d.budget:
            raise ValueError("ambiguous visit, unknown root, or discontinuous cost")
        cursor = v.after
        paid[v.root] += v.after - v.before
        if v.accepted:
            used[v.root] += 1
            depth[v.root] = max(v.depth, depth[v.root])
        out[key] = v
    if cursor != sum(d.spent) or len(used) != d.finalists or not used[d.winner.key]:
        raise ValueError("incomplete visit ledger")
    for e in d.entries:
        stage = 3 if depth[e.key] == 4 else 2 if used[e.key] else 1
        if ((e.stage, e.visits, e.cost) != (stage, used[e.key], paid[e.key] + 1)
                or any(type(x) is not int for x in (e.stage, e.visits, e.cost))):
            raise ValueError("inconsistent per-root accounting")
    return out


def compare_visits(control: Decision, left: Iterable[Visit], treatment: Decision, right: Iterable[Visit]) -> Counter:
    """Align by ordinary action and draw. Count changes even on equal headline totals."""
    comparison = compare(control, treatment)
    roots = tuple(e.key for e in control.entries)
    if comparison.removed or comparison.added or roots != tuple(e.key for e in treatment.entries if not e.optional):
        raise ValueError("ordinary portfolio changed")
    a, b = ledger(control, left), ledger(treatment, right)
    ordinary = {k for k in b if k[0] in roots}
    counts = Counter(removed=len(a.keys() - ordinary), added=len(ordinary - a.keys()))
    old = {e.key: e.stage for e in control.entries}
    new = {e.key: e.stage for e in treatment.entries}
    for key in a.keys() & ordinary:
        x, y = a[key], b[key]
        counts['matched'] += 1
        if not (x.accepted and y.accepted):
            counts['lost_valid'] += x.accepted
            counts['gained_valid'] += y.accepted
            counts['both_invalid'] += not x.accepted and not y.accepted
            continue
        counts['valid'] += 1
        counts['new_cut'] += y.reply_cut and not x.reply_cut
        counts['shallower'] += y.depth < x.depth
        counts['deeper'] += y.depth > x.depth
        counts['fewer_replies'] += y.choices[0] < x.choices[0]
        counts['changed_reply_key'] += min(x.depth, y.depth) > 1 and x.keys[0] != y.keys[0]
        counts['changed_return'] += x.value != y.value
        if key[0] not in comparison.changed_visits and old[key[0]] == new[key[0]]:
            counts['shallower_at_same_stage_and_visits'] += y.depth < x.depth
    return counts


@dataclass(frozen=True)
class CommonOpening:
    """Adapter's proof claim for raw openings only.

    The case binds the view, state, rules, draw stream and response policy.
    For each draw the same raw result and empty-response test must be valid
    for all members, independently of each root's earlier visits. This says
    nothing about bindings, authorizations, execution or future obligations.
    """
    case: Hashable
    members: frozenset[Hashable]


@dataclass(frozen=True)
class OpeningColumn:
    draw: int
    value: int
    sampled_by: tuple[Hashable, ...]


def opening_columns(d: Decision, paths: Iterable[Visit], proof: CommonOpening) -> tuple[OpeningColumn, ...]:
    """Build an offline comparison on the distinct, already observed draws.

    Require the entire history of each member to end at the first step with
    a resolved absence of responses. Never silently discard just the harder
    draws, try to align two adaptive replies, or confer extra visits. The
    pooled schedule can itself have been selected adaptively. This is not
    an independent validation sample or a rule for selecting a winner.
    """
    if not isinstance(proof, CommonOpening) or d.case != proof.case:
        raise ValueError("unmatched opening context")
    members = proof.members
    if not isinstance(members, frozenset) or len(members) < 2:
        raise ValueError("need distinct certified members")
    samples = {}
    used = set()
    for v in ledger(d, paths).values():
        if v.root not in members:
            continue
        if not v.accepted or v.reply_cut or v.depth != 1 or v.after >= v.limit:
            raise ValueError("response history needs a separate proof")
        value, owners = samples.setdefault(v.draw, (v.value, []))
        if value != v.value:
            raise ValueError("inconsistent opening projection")
        owners.append(v.root)
        used.add(v.root)
    if used != members:
        raise ValueError("missing or unvisited member")
    return tuple(OpeningColumn(i, v, tuple(owners)) for i, (v, owners) in sorted(samples.items()))
