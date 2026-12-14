"""Bounds on completed common draws in a paid, fixed-order, uncached suffix.

These are feasibility bounds, not an estimator of playing strength. The adapter
must certify the same states, samples and order on both sides, including beyond
the observed prefix. No item may be reused for free. No draw may be skipped.
"""
from __future__ import annotations

from dataclasses import dataclass


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _int(value, low, high):
    return type(value) is int and low <= value <= high


@dataclass(frozen=True)
class Panel:
    # Opaque adapter fingerprints: input includes viewpoint, rules and solver
    # settings. Stream includes the sampling seed and offset after all upgrades.
    scenario: str
    stream: str
    order: tuple[str, ...]
    budget: int
    rounds: int
    gate: int
    completion: str
    item_cap: int | None = None

    def __post_init__(self):
        _require(type(self.order) is tuple and len(self.order) >= 2, "invalid panel width")
        _require(all(type(k) is str and k.strip() for k in (self.scenario, self.stream, *self.order))
                 and len(set(self.order)) == self.width, "missing or nonunique semantic key")
        _require(type(self.budget) is int and self.budget >= self.width
                 and type(self.rounds) is int and self.rounds >= 0, "invalid resource limits")
        _require(self.item_cap is None or _int(self.item_cap, 1, self.budget), "invalid item cap")
        _require(_int(self.gate, self.width, self.budget), "invalid gate")
        _require(self.completion in ("exact", "probe", "either"), "invalid completion rule")

    @property
    def width(self):
        return len(self.order)

    @property
    def max_charge(self):
        return self.budget if self.item_cap is None else min(self.budget, self.width * self.item_cap)

    def slack(self, charge):
        # A draw consumes c, but may require c+1 in hand to learn that no
        # response is left. In probe mode every minimum-price draw needs it.
        return (int(self.completion == "probe" and charge == self.width),
                int(self.completion != "exact"))


@dataclass(frozen=True)
class Prefix:
    panel: Panel
    available: int
    charges: tuple[tuple[int, ...], ...]
    stop: str  # limit, gate, failed
    failed_spent: int = 0

    def __post_init__(self):
        p = self.panel
        _require(isinstance(p, Panel) and _int(self.available, 0, p.budget), "invalid opening balance")
        _require(type(self.charges) is tuple and len(self.charges) <= p.rounds, "invalid draw count")
        left = self.available
        for row in self.charges:
            _require(type(row) is tuple and len(row) == p.width
                     and all(_int(x, 1, p.item_cap or p.budget) for x in row), "incomplete or cached draw")
            charge = sum(row)
            _require(left >= p.gate and left >= charge + p.slack(charge)[0], "impossible completed draw")
            left -= charge
        reason = "limit" if len(self.charges) == p.rounds else "gate" if left < p.gate else "failed"
        _require(self.stop == reason, "stop contradicts pre-attempt balance or round limit")
        _require(_int(self.failed_spent, 0, left if self.stop == "failed" else 0), "invalid partial charge")
        if self.stop == "failed":
            _require(left < p.max_charge + p.slack(p.max_charge)[1], "failure impossible at this balance")

    @property
    def before_stop(self):
        """Balance before the last failed attempt, or before deciding not to start."""
        return self.available - sum(map(sum, self.charges))

    @property
    def balance(self):
        return self.before_stop - self.failed_spent


@dataclass(frozen=True)
class Bounds:
    observed_gap: int
    recoverable: tuple[int, int]
    ideal_gap: tuple[int, int]


def compare_prefixes(control: Prefix, treatment: Prefix) -> Bounds:
    """Tight marginal intervals, conditional on the Panel contract.

    recoverable counts extra successes of treatment inside the observed
    control prefix if the gate is removed. ideal_gap compares both paths
    without the gate, allowing unknown tail costs. No failed work is refunded.
    Counterfactual execution starts from each path's original balance.
    """
    p = control.panel
    _require(p == treatment.panel, "different scenario, stream, order, budget or cost model")
    n, j = len(control.charges), len(treatment.charges)
    d = control.available - treatment.available
    _require(d >= 0 and j <= n and treatment.charges == control.charges[:j],
             "not a common paid prefix")
    if not d:
        _require(n == j and control.stop == treatment.stop and control.failed_spent == treatment.failed_spent,
                 "equal balances cannot diverge")
        return Bounds(0, (0, 0), (0, 0))

    # Strictly increasing prefix requirements: width >= 2 and slack in {0,1}.
    # Only equality at the final affordable cost can be ambiguous.
    lo = hi = 0
    rem = treatment.before_stop
    for i in range(j, n):
        cost = sum(control.charges[i])
        least, most = p.slack(cost)
        if i == j and treatment.stop == "failed":
            _require(rem < cost + most, "claimed failure would have completed")
            break
        rem -= cost
        if rem < least:
            break
        hi += 1
        lo += int(rem >= most)

    gap = n - j
    if control.stop != "gate":
        return Bounds(gap, (lo, hi), (gap - hi, gap - lo))

    # The unseen suffix may contain mandatory successes even after the
    # gate stopped both logs. Keep the cost cap separate from the gate.
    left, rounds = control.before_stop, p.rounds - n
    k, cap = p.width, p.max_charge
    least, most = p.slack(k)

    def possible(balance):
        return min(rounds, max(0, (balance - least) // k))

    def forced(balance):
        return min(rounds, max(0, (balance - most) // cap))

    # If treatment falls short in the known prefix, only control continues.
    # Otherwise they can spend at most X together in t shared draws. Realize
    # X with as much as possible in the last draw, then charge the maximum.
    tight = left - d
    if hi < gap:
        minimum = gap - hi + forced(left)
    else:
        t = possible(tight)
        shared = min(tight, t * cap)
        minimum = min(rounds - t, forced(left - shared))

    if lo < gap:
        maximum = gap - lo + possible(left)
    else:
        # Control must pay at least tight+1-most through its first unmatched
        # draw. The remaining extra draws cost at least k each plus one
        # final slack if minimum-price draws require a probe.
        separate = 1 + (d - 1 + most - least) // k
        maximum = min(possible(left) - forced(tight), separate)
    return Bounds(gap, (lo, hi), (minimum, maximum))
