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
    reused_steps: int = 0

    def __post_init__(self):
        if any(type(flag) is not bool for flag in (self.accepted, self.reply_cut, self.extension)):
            raise ValueError("bad tree flags")
        if any(not isinstance(t, tuple) or len(t) != 3 for t in (self.spent, self.choices, self.keys)):
            raise ValueError("bad tree dimensions")
        fields = (self.draw, self.before, self.limit, self.after, self.value, self.depth,
                  self.composed_leaves, self.pending_layer, self.reused_steps)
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
        if self.reused_steps < 0 or (self.reused_steps and self.depth < 2):
            raise ValueError("invalid paired response count")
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


def ledger(d: Decision, paths: Iterable[Visit], *, last_opening: bool = False) -> dict:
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
    sources = {}
    if type(last_opening) is not bool:
        raise ValueError("bad extension policy")
    for v in paths:
        if stopped or (released and not v.extension):
            raise ValueError("invalid extension order")
        if v.extension and not released:
            if (not savings and not (last_opening and cursor == d.budget - 1)) or cursor + savings < d.budget - 1:
                raise ValueError("extension before the reference boundary")
            released = True
        if v.reused_steps:
            source = sources.get(v.draw)
            if (source is None or source.root == v.root or not source.accepted or source.reply_cut
                    or not source.spent[0] or not source.choices[0] or source.reused_steps):
                raise ValueError("missing paid source in this draw")
        # Only two monotone streams can use the same scenario here.
        # A third record would have no unambiguous source.
        sources[v.draw] = None if v.draw in sources else v
        savings += v.composed_leaves + v.reused_steps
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


def check_tree_reuse(control: Decision, left: Iterable[Visit], treatment: Decision,
                     right: Iterable[Visit], *, last_opening: bool = False) -> Counter:
    """Compare one fixed schedule with its compressed run.

    All original accepted events (including historical partial answers)
    must retain their exact order and evidence. A rejected final extension
    may finish. Only its complete levels have committed choices. Inputs
    are ordered by execution, not by score or candidate ID. Rule-specific
    reconstruction and the request stream within a level need an
    independent witness.
    """
    def roots(d):
        return tuple((e.key, e.optional) for e in d.entries)

    if (control.case != treatment.case or control.budget != treatment.budget
            or roots(control) != roots(treatment)):
        raise ValueError("changed decision or portfolio")
    before = list(ledger(control, left).values())
    after = list(ledger(treatment, right, last_opening=last_opening).values())
    if len(after) < len(before):
        raise ValueError("lost attempt")
    if any(t.reused_steps for t in before):
        raise ValueError("expected a control without paired reads")
    counts = Counter(prior=len(before), added=len(after) - len(before),
                     saved=sum(t.reused_steps for t in after))
    for x, y in zip(before, after):
        if (x.root, x.draw, x.extension) != (y.root, y.draw, y.extension):
            raise ValueError("changed tree order")
        steps = y.spent[0] + y.reused_steps, *y.spent[1:]
        if not x.pending_layer:
            if ((x.value, x.accepted, x.depth, x.reply_cut, x.spent, x.choices, x.keys, x.composed_leaves)
                    != (y.value, y.accepted, y.depth, y.reply_cut, steps, y.choices, y.keys, y.composed_leaves)):
                raise ValueError("changed evidence before stop")
            continue
        completed = x.pending_layer - 2
        if (x.keys[:completed] != y.keys[:completed] or x.choices[:completed] != y.choices[:completed]
                or x.spent[:completed] != steps[:completed]
                or (y.pending_layer and y.pending_layer < x.pending_layer)
                or steps[completed] < x.spent[completed]
                or y.composed_leaves < x.composed_leaves):
            raise ValueError("discarded an earlier layer")
        counts["completed"] += y.accepted
    fresh = after[len(before):]
    if any(not y.extension for y in fresh):
        raise ValueError("unmarked additional visit")
    counts["votes"] = counts["completed"] + sum(y.accepted for y in fresh)
    counts["switched"] = int(control.winner.key != treatment.winner.key)
    if counts["switched"] and not counts["votes"]:
        raise ValueError("change without evidence")
    if not counts["saved"] and not last_opening and before != after:
        raise ValueError("changed tree without reuse")
    return counts


def _matched_ledgers(control, left, treatment, right):
    comparison = compare(control, treatment)
    roots = tuple(e.key for e in control.entries)
    if comparison.removed or comparison.added or roots != tuple(e.key for e in treatment.entries if not e.optional):
        raise ValueError("ordinary portfolio changed")
    a, b = ledger(control, left), ledger(treatment, right)
    return comparison, frozenset(roots), a, b


@dataclass(frozen=True)
class FirstFork:
    """First change in ordinary evidence, plus the separate bill at that point.

    The bill is through the matched prefix. It includes intervening optional
    attempts before the next ordinary one, even if that attempt never starts.
    A changed limit alone need not have changed any evidence. Likewise, two
    unchanged recorded paths need not have identical unrecorded requests.
    """
    reason: str
    common: int
    before: Visit | None
    after: Visit | None
    prior_paid: int
    ordinary_paid: int
    optional_paid: int


def first_fork(control: Decision, left: Iterable[Visit], treatment: Decision,
               right: Iterable[Visit]) -> FirstFork:
    """Compare chronological attempts, without aligning away a change of order."""
    _, roots, a, b = _matched_ledgers(control, left, treatment, right)
    prior = iter(a.values())
    current = iter(b.values())
    common = 0
    extra = len(treatment.entries) - len(roots)
    while True:
        x, y = next(prior, None), next(current, None)
        while y is not None and y.root not in roots:
            extra += y.after - y.before
            y = next(current, None)
        if x is None or y is None:
            reason = "same" if x is y else "stop"
        elif x.root != y.root:
            reason = "allocation"
        elif x.draw != y.draw:
            reason = "draw"
        elif x.accepted != y.accepted:
            reason = "support"
        elif ((x.depth, x.choices, x.keys, x.reply_cut, x.pending_layer) !=
              (y.depth, y.choices, y.keys, y.reply_cut, y.pending_layer)):
            reason = "path"
        elif x.value != y.value:
            reason = "value"
        else:
            common += 1
            continue
        return FirstFork(reason, common, x, y, x.before if x else sum(control.spent),
                         (y.before if y else sum(treatment.spent)) - extra, extra)


def compare_visits(control: Decision, left: Iterable[Visit], treatment: Decision, right: Iterable[Visit]) -> Counter:
    """Align by ordinary action and draw. Count changes even on equal headline totals."""
    comparison, roots, a, b = _matched_ledgers(control, left, treatment, right)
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
