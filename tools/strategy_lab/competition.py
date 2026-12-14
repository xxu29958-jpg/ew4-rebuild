"""Decision opportunity audits. Input adapters must supply semantic keys, not ranks or slots."""
from collections import Counter
from dataclasses import dataclass
from typing import Hashable, Iterable, Tuple


@dataclass(frozen=True)
class Entry:
    key: Hashable
    stage: int
    visits: int
    cost: int
    selected: bool
    optional: bool = False


@dataclass(frozen=True)
class Decision:
    # Include the initial state, solver settings and exogenous random input in this identity.
    case: Hashable
    budget: int
    spent: Tuple[int, ...]
    finalists: int
    shared_draws: int
    entries: Tuple[Entry, ...]

    def __post_init__(self):
        if self.budget <= 0 or not self.spent or min(self.spent) < 0:
            raise ValueError("invalid budget or phase costs")
        if sum(self.spent) > self.budget or sum(r.cost for r in self.entries) != sum(self.spent):
            raise ValueError("budget overrun or inconsistent accounting")
        if len({r.key for r in self.entries}) != len(self.entries):
            raise ValueError("ambiguous decision content")
        if sum(r.selected for r in self.entries) != 1:
            raise ValueError("expected a resolved decision with one winner")
        if not 0 <= self.finalists <= len(self.entries) or self.shared_draws < 0:
            raise ValueError("invalid shared panel")
        if any(min(r.stage, r.visits, r.cost) < 0 for r in self.entries):
            raise ValueError("negative opportunity count")

    @property
    def winner(self):
        return next(r for r in self.entries if r.selected)


@dataclass(frozen=True)
class Opportunity:
    removed: frozenset
    added: frozenset
    demoted: frozenset
    changed_visits: frozenset
    lost_visits: frozenset
    finalist_delta: int
    fewer_draws: int
    changed_choice: bool
    optional_won: bool


def compare(control: Decision, treatment: Decision) -> Opportunity:
    """Compare arms inside one version. Positive fewer_draws means less common evidence."""
    if control.case != treatment.case or control.budget != treatment.budget:
        raise ValueError("unmatched inputs or budgets")
    if any(e.optional for e in control.entries):
        raise ValueError("optional entry in control")
    a = {e.key: e for e in control.entries}
    b = {e.key: e for e in treatment.entries if not e.optional}
    shared = a.keys() & b.keys()
    return Opportunity(
        frozenset(a.keys() - b.keys()), frozenset(b.keys() - a.keys()),
        frozenset(k for k in shared if b[k].stage < a[k].stage),
        frozenset(k for k in shared if b[k].visits != a[k].visits),
        frozenset(k for k in shared if b[k].visits < a[k].visits),
        treatment.finalists - control.finalists, control.shared_draws - treatment.shared_draws,
        control.winner.key != treatment.winner.key, treatment.winner.optional,
    )


def lost_draws(groups: Iterable[Tuple[int, int, int, int]]) -> Counter:
    """Cross-tabulate (last stage, finalist delta, draws lost, frequency), preserving signs."""
    counts = Counter()
    for stage, seats, loss, frequency in groups:
        if min(stage, frequency) < 0:
            raise ValueError("negative stage or frequency")
        if loss > 0 and frequency:
            counts[stage, seats, loss] += frequency
    return counts
