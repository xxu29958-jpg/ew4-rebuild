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


@dataclass(frozen=True)
class DrawContrast:
    """Completed draws only, ordered by version and by absence/presence of an option."""

    prior_control: int
    prior_treatment: int
    current_control: int
    current_treatment: int

    def __post_init__(self):
        if any(type(n) is not int or n < 0 for n in (self.prior_control, self.prior_treatment,
                                                   self.current_control, self.current_treatment)):
            raise ValueError("invalid completed draw count")

    @property
    def change(self):
        return self.current_control - self.prior_control, self.current_treatment - self.prior_treatment

    @property
    def deficit(self):
        # Positive means the optional arm saw less evidence within this version.
        return self.prior_control - self.prior_treatment, self.current_control - self.current_treatment

    @property
    def transition(self):
        a, b = self.deficit
        if a > 0:
            return "remains" if b > 0 else "removed"
        return "introduced" if b > 0 else "neither"

    @property
    def new_deficit(self):
        if self.transition != "introduced":
            return None
        return "absolute_loss" if self.change[1] < 0 else "relative_only"


@dataclass(frozen=True)
class Comparison:
    prior: Opportunity
    current: Opportunity
    draws: DrawContrast
    # These compare the two versions in each arm individually.
    changed_pools: Tuple[bool, bool]
    changed_winners: Tuple[bool, bool]
    changed_optional: bool
    optional_present: Tuple[bool, bool]

    @property
    def common_loss(self):
        # An absent or different offer cannot be reported as a common loss.
        return (all(self.optional_present) and not self.changed_optional
                and not self.prior.optional_won and not self.current.optional_won)

    @property
    def matched_loss(self):
        return self.common_loss and not any(self.changed_pools)


def compare_versions(prior_control: Decision, prior_treatment: Decision,
                     current_control: Decision, current_treatment: Decision) -> Comparison:
    """Assess two paired experiments. The adapter fixes input, order semantics and RNG.

    The case must exclude only the version and intervention being studied. Preserve
    removed ordinary offers in the result. Track cross-version pool changes separately
    before attributing a change to amount of evidence. No ordering by score or slot.
    """
    a, b, c, d = prior_control, prior_treatment, current_control, current_treatment
    if a.case != c.case or a.budget != c.budget:
        raise ValueError("unmatched versions")
    if any(type(e.optional) is not bool or type(e.selected) is not bool
           for trial in (a, b, c, d) for e in trial.entries):
        raise ValueError("invalid offer flags")
    prior, current = compare(a, b), compare(c, d)

    def keys(trial, extra):
        return tuple(e.key for e in trial.entries if e.optional == extra)

    def ordered(trial):
        return tuple((e.key, e.optional) for e in trial.entries)

    old, new = keys(b, True), keys(d, True)
    if set(old).intersection(keys(a, False)) or set(new).intersection(keys(c, False)):
        raise ValueError("ordinary offer relabeled as optional")
    return Comparison(
        prior, current, DrawContrast(*(trial.shared_draws for trial in (a, b, c, d))),
        (ordered(a) != ordered(c), ordered(b) != ordered(d)),
        (a.winner.key != c.winner.key, b.winner.key != d.winner.key),
        old != new, (bool(old), bool(new)),
    )


@dataclass(frozen=True)
class ScoredPool:
    """Finite support for evaluation at one root, in the caller's tie order.

    The scope must bind state, actor, observation, rule version, common units,
    random input and budget. The two score columns may use different forecasts
    of the same objective. Include complete policies, not partial actions.
    """
    scope: Hashable
    keys: Tuple[Hashable, ...]
    chosen: Hashable


@dataclass(frozen=True)
class CrossedValues:
    """Maxima are indexed by pool then evaluator. Costs are in score units."""
    maxima: Tuple[Tuple[int, int], Tuple[int, int]]
    winners: tuple
    selected: Tuple[int, int]
    regrets: Tuple[int, int]

    @property
    def revaluation(self) -> int:
        return self.maxima[0][1] - self.maxima[0][0]

    @property
    def support_change(self) -> int:
        return self.maxima[1][1] - self.maxima[0][1]

    @property
    def interaction(self) -> int:
        # Difference between the two orders of attribution.
        return self.support_change - (self.maxima[1][0] - self.maxima[0][0])

    @property
    def selected_change(self) -> int:
        return self.revaluation + self.support_change + self.regrets[0] - self.regrets[1]


def crossed_values(before: ScoredPool, after: ScoredPool,
                   scores: Iterable[Tuple[Hashable, int, int]]) -> CrossedValues:
    """Cross two recorded pools with both scores of every identity in their union.

    This is a retrospective audit. Charge any missing evaluations separately.
    No implicit zero or imputed value is valid for a missing counterfactual.
    A maximum here refers only to a measured set, never all feasible actions.
    """
    if before.scope is None or before.scope != after.scope:
        raise ValueError("different comparison scopes")
    union = set()
    for pool in (before, after):
        if (type(pool.keys) is not tuple or pool.chosen is None or pool.chosen not in pool.keys
                or None in pool.keys or len(set(pool.keys)) != len(pool.keys)):
            raise ValueError("missing decision or ambiguous support")
        union.update(pool.keys)
    values = {}
    for key, old, new in scores:
        if key not in union or key in values or type(old) is not int or type(new) is not int:
            raise ValueError("unexpected, duplicate or non-integer measurement")
        values[key] = (old, new)
    if len(values) != len(union):
        raise ValueError("incomplete comparison")
    pools = (before, after)
    best = tuple(tuple(max(values[k][j] for k in pool.keys) for j in range(2)) for pool in pools)
    ties = tuple(tuple(tuple(k for k in pool.keys if values[k][j] == best[i][j])
                       for j in range(2)) for i, pool in enumerate(pools))
    selected = (values[before.chosen][0], values[after.chosen][1])
    gaps = (best[0][0] - selected[0], best[1][1] - selected[1])
    return CrossedValues(best, ties, selected, gaps)
