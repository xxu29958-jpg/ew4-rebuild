"""Finite stopped panels. Offline arithmetic only, no callbacks into a game.

Freeze the entire history before the optional suffix. Each world is one
labelled occurrence with all plans' paired results, payment and entry needs.
The formulas describe uniform permutations of these observations that could
have completed under a fixed gate, cap and first-failure stop. Total cost and
effects of a given completed set must not depend on its order. Independent
first-use charges are supported, general history-dependent caches are not.

A conditional randomization describes the observed bag. Interpreting it as
a sampling law further requires exchangeability of *potential* whole draws
given the frozen history, including the stop event. A fixed-prefix target is
unconditional only if that prefix was guaranteed beforehand. Its empirical
tail and maximum still need not estimate their population versions without bias.
"""

from collections import Counter
from dataclasses import dataclass
from fractions import Fraction as Q
from itertools import combinations
from math import comb, factorial

from .continuation import WorldSet, _dot, _exact, _ordered, _require


@dataclass(frozen=True)
class Bill:
    """Nonnegative private price, room for a final probe, and exact first-use keys.

    Each member of once is ONE transition, charged on first encounter.
    Pre-existing knowledge belongs to the fixed history and is excluded.
    Multiple facts learned for one charge cannot be split into such keys.
    A final zero-cost check can need one unit left. It is never deducted.
    A zero marginal payment requires a gate of at least one unit.
    """

    private: int
    probe: int = 0
    once: frozenset = frozenset()

    def __post_init__(self):
        _require(
            type(self.private) is int
            and self.private >= 0
            and type(self.probe) is int
            and self.probe in (0, 1)
            and type(self.once) is frozenset
            and all(k is not None and k != "" for k in self.once),
            "invalid full cost",
        )

    def charge(self, seen):
        return self.private + len(self.once.difference(seen))

    def needs(self, seen):
        return self.charge(seen) + self.probe

    def covers(self, other):
        # Sufficient for cumulative monotonicity on every subset. A
        # particular marginal price can nevertheless go down.
        return (
            self.private >= other.private
            and self.private + self.probe >= other.private + other.probe
            and self.once >= other.once
        )


def ordered_bill(requests: tuple[Bill, ...], *, seen: frozenset = frozenset()):
    """Compose an observed, ordered transcript at one fixed evidence set.

    Return its resolved bill and the resulting evidence. The returned bill
    has no symbolic first-use charges and must not be reused with another
    initial set. A zero-price check can require a positive balance. This is
    an exact audit of a known path, not a quote for an unobserved draw.
    """
    _require(type(requests) is tuple and all(isinstance(x, Bill) for x in requests),
             "ordered bills required")
    _require(type(seen) is frozenset and all(k is not None and k != "" for k in seen),
             "invalid initial evidence")
    known = set(seen)
    spent = needed = 0
    for request in requests:
        cost = request.charge(known)
        spent += cost
        needed = max(needed, spent + request.probe)
        known.update(request.once)
    return Bill(spent, needed - spent), frozenset(known)


def _horizon(credit, gate, maximum, ceiling):
    if not ceiling.private:
        return maximum if credit >= max(gate, ceiling.probe) else 0
    return min(maximum, max(0, 1 + (credit - max(gate, ceiling.needs(()))) // ceiling.private))


def safe_weights(credit, gate, maximum, charges, ceiling: Bill) -> tuple[Q, ...]:
    """Chronological mean weights for variable costs, even without a set law.

    charges are actual debits of completed observations in order.
    ceiling bounds the payment AND room needed for any possible next draw.
    Compute each weight before using its debit. After exhausting the mass,
    later complete observations keep their identity with zero weight here.
    This does not stop a search or change its votes. A constant conditional
    mean is needed to recover an unconditional mean.
    """
    _require(
        all(type(n) is int and n >= 0 for n in (credit, gate, maximum))
        and isinstance(ceiling, Bill)
        and not ceiling.once,
        "invalid safety bound",
    )
    mass = Q(1)
    result = []
    for fee in charges:
        horizon = _horizon(credit, gate, maximum, ceiling)
        _require(not mass or horizon, "cannot guarantee observation")
        weight = mass / horizon if mass else Q()
        _require(
            type(fee) is int
            and (0 if gate else 1) <= fee <= ceiling.private
            and maximum > 0
            and credit >= max(gate, fee),
            "contradicted charge or order",
        )
        result.append(weight)
        mass -= weight
        credit -= fee
        maximum -= 1
    _require(not mass, "missing guaranteed observations")
    return tuple(result)


def _balance(fees, members, credit):
    seen = Counter(k for i in members for k in fees[i].once)
    left = credit - len(seen) - sum(fees[i].private for i in members)
    return left, seen


def _can_end(fee, left, seen, gate):
    last = fee.private + sum(seen[key] == 1 for key in fee.once)
    return left + last >= gate and left >= fee.probe


@dataclass(frozen=True)
class Exposure:
    """Exact conditional means. No integer truncation or nonlinear scoring."""

    mean: Q
    lower_quarter: Q


@dataclass(frozen=True)
class PaidOrder:
    """Only completed occurrences belong in worlds, in actual chronological order.

    Balance at the stop gate is measured BEFORE any failed work. The
    unused room, partial fee and failure event cannot be interchanged.
    Empty evidence cannot be evaluated. A counterfactual may return an
    empty prefix; the caller then supplies its actual fallback, if known.
    """

    panel: WorldSet
    credit: int
    gate: int
    maximum: int
    bills: tuple[Bill, ...]
    reason: str
    failed_paid: int = 0

    def __post_init__(self):
        _require(
            isinstance(self.panel, WorldSet)
            and all(
                type(x) is int and x >= 0 for x in (self.credit, self.gate, self.maximum, self.failed_paid)
            ),
            "invalid budget",
        )
        _require(
            type(self.bills) is tuple and len(self.panel.worlds) == len(self.bills) <= self.maximum,
            "unmatched charges or too many completed draws",
        )
        seen = set()
        left = self.credit
        for fee in self.bills:
            _require(
                isinstance(fee, Bill)
                and (self.gate > 0 or fee.private > 0)
                and left >= max(self.gate, fee.needs(seen)),
                "infeasible completed prefix",
            )
            left -= fee.charge(seen)
            seen.update(fee.once)
        stop = "limit" if len(self.bills) == self.maximum else "gate" if left < self.gate else "failed"
        _require(
            stop == self.reason and self.failed_paid <= (left if stop == "failed" else 0),
            "inconsistent stopping record",
        )

    @property
    def residual(self):
        return _balance(self.bills, range(len(self.bills)), self.credit)[0]

    @property
    def spent(self):
        return self.credit - self.residual + self.failed_paid

    @property
    def eligible(self):
        """Indices that could have been last. Include repeated values as distinct occurrences."""
        r, seen = _balance(self.bills, range(len(self.bills)), self.credit)
        return tuple(i for i, f in enumerate(self.bills) if _can_end(f, r, seen, self.gate))

    def guaranteed(self, ceiling: Bill) -> int:
        """Requires a predeclared bound over *all* draws, including missing ones."""
        _require(isinstance(ceiling, Bill) and not ceiling.once, "require an upper bound including first use")
        cap, need = ceiling.private, ceiling.needs(())
        _require(
            all(cap >= f.charge(()) and need >= f.needs(()) for f in self.bills)
            and (self.reason != "failed" or self.residual < need),
            "contradicted price bound",
        )
        return _horizon(self.credit, self.gate, self.maximum, ceiling)

    def first_weights(self) -> tuple[Q, ...]:
        """Conditional probability of being first, in the panel's identity order."""
        n = len(self.bills)
        if n == 1:
            return (Q(1),)
        can = set(self.eligible)
        return tuple(Q(len(can) - (i in can), len(can) * (n - 1)) for i in range(n))

    def _fixed(self, k, ceiling):
        _require(type(k) is int and 0 < k <= len(self.bills), "insufficient complete observations")
        if ceiling is not None:
            _require(k <= self.guaranteed(ceiling), "fixed support is not guaranteed")

    def prefix(self, k: int, *, ceiling: Bill | None = None, limit=100_000):
        """Exact unordered first-k distribution for joint, order-invariant statistics.

        Without a ceiling this is conditional on this stopped collection only.
        limit is an offline enumeration guard. It never restricts proposals.
        """
        self._fixed(k, ceiling)
        n = len(self.bills)
        _guard(comb(n, k), limit)
        if k == n:
            return {self.panel.worlds: Q(1)}
        can = set(self.eligible)
        denom = len(can) * comb(n - 1, k)
        result = {}
        for indices in combinations(range(n), k):
            count = len(can.difference(indices))
            if count:
                result[tuple(self.panel.worlds[i] for i in indices)] = Q(count, denom)
        return result

    def exposure(self, values, k: int, *, ceiling: Bill | None = None) -> Exposure:
        """Expected empirical mean and lower quarter of a fixed length.

        values are (occurrence, exact return) pairs for a single proposal.
        Count subsets by rank, including the fractional boundary term. About
        n*k integer operations after sorting, regardless of the subset count.
        """
        self._fixed(k, ceiling)
        x = _ordered(self.panel, values)
        _require(all(_exact(v) for v in x), "nonexact return")
        n = len(x)
        order = sorted(range(n), key=x.__getitem__)
        if k == n:
            q = sum(min(4, k - 4 * j) * x[order[j]] for j in range((k + 3) // 4))
            return Exposure(Q(sum(x), k), Q(q, k))
        can = set(self.eligible)
        total = 0
        lower = 0
        for p, i in enumerate(order):
            higher = len(can) - lower - (i in can)
            for j in range(min(p + 1, (k + 3) // 4)):
                # Choose an eligible last entry below or above this
                # occurrence. Of the remaining k-1 entries j must precede it.
                ways = 0
                if lower:
                    ways += lower * comb(p - 1, j) * comb(n - p - 1, k - 1 - j)
                if higher:
                    ways += higher * comb(p, j) * comb(n - p - 2, k - 1 - j)
                total += min(4, k - 4 * j) * ways * x[i]
            lower += i in can
        return Exposure(_dot(self.first_weights(), x), Q(total, k * len(can) * comb(n - 1, k)))

    def _prior_prices(self, prices):
        fees = _ordered(self.panel, prices)
        _require(
            all(isinstance(a, Bill) and a.covers(b) for a, b in zip(fees, self.bills, strict=True)),
            "nonmonotone payment or room",
        )
        return fees

    @property
    def order_count(self):
        """Size of the exact support, also when a subset table would be too large."""
        return len(self.eligible) * factorial(len(self.bills) - 1)

    def paired_order(self, index: int, prices) -> tuple[tuple, tuple]:
        """One feasible chronology and its more expensive complete prefix.

        Take an independent uniform integer in [0, order_count) for an
        exact draw from the conditional law. For a large bag repeated
        draws give an estimate, not an exact enumeration. Caller owns
        any research randomness. Never use the live game's stream.
        Same coverage assumptions as earlier(), with ties replayed in
        chronological order. Linear work in labels and first-use keys,
        excluding variable-width integer arithmetic.
        """
        fees = self._prior_prices(prices)
        ends = self.eligible
        n = len(fees)
        _require(type(index) is int and 0 <= index < len(ends) * factorial(n - 1), "invalid order index")
        index, pos = divmod(index, len(ends))
        last = ends[pos]
        ids = [i for i in range(n) if i != last]
        for j in range(len(ids) - 1, 0, -1):
            index, pos = divmod(index, j + 1)
            ids[j], ids[pos] = ids[pos], ids[j]
        ids.append(last)
        order = tuple(self.panel.worlds[i] for i in ids)
        left = self.credit
        seen = set()
        for j, i in enumerate(ids):
            f = fees[i]
            if left < max(self.gate, f.needs(seen)):
                return order, order[:j]
            left -= f.charge(seen)
            seen.update(f.once)
        return order, order

    def earlier(self, prices, *, limit=100_000):
        """Conditional terminal subsets for a more expensive comparison.

        prices are (occurrence, original Bill) pairs. Same initial credit,
        gate, cap, scenario sequence, votes and no skipping are required.
        Monotone charges *and* required room must cover even unknown draws.
        For an unobserved failure, the latter is a premise, not inferred.
        Results are in panel order, not a simulated chronology. Nonlinear
        scores, maxima and ties must be recomputed within each joint subset.
        """
        fees = self._prior_prices(prices)
        n = len(fees)
        can = set(self.eligible)
        left, seen = _balance(fees, range(n), self.credit)
        whole = sum(_can_end(fees[i], left, seen, self.gate) for i in can)
        if whole == len(can):
            _guard(1, limit)
            return {self.panel.worlds: Q(1)}

        # Rule out impossible subset lengths by the best and worst payments.
        # These bounds skip arithmetic only. Never close an unfinished law.
        sizes = []
        cheapest = sorted(f.private for f in fees)
        dearest = sorted(f.charge(()) for f in fees)
        largest_entry = max(self.gate, max(f.needs(()) for f in fees))
        max_left = min_left = self.credit
        for k in range(n):
            if max_left < 0:
                break
            if min_left < largest_entry:
                sizes.append(k)
            max_left -= cheapest[k]
            min_left -= dearest[-1 - k]
        _guard(int(bool(whole)) + sum(comb(n, k) for k in sizes), limit)
        law = {}
        if whole:
            law[self.panel.worlds] = Q(whole, len(can))
        for k in sizes:
            denominator = len(can) * comb(n - 1, k)
            for idx in combinations(range(n), k):
                future = can.difference(idx)
                if not future:
                    continue
                t, seen = _balance(fees, idx, self.credit)
                if t < 0:
                    continue
                # Given these first k, their internal order is uniform and
                # independent of the remaining order. Only their last gate
                # can fail once the total fits and earlier steps have room.
                # A positive gate suffices. With gate zero the strictly
                # positive final debit leaves one unit before that draw.
                mass = Q(len(future), denominator)
                if k:
                    count = sum(_can_end(fees[i], t, seen, self.gate) for i in idx)
                    if not count:
                        continue
                    mass *= Q(count, k)
                if t >= self.gate:
                    # Last is uniform among future. Draw the next member
                    # from every other remaining entry, unless only one is left.
                    if n - k == 1:
                        if fees[next(iter(future))].needs(seen) <= t:
                            continue
                    else:
                        missing = set(range(n)).difference(idx)
                        ways = sum(len(future) - (j in future) for j in missing if fees[j].needs(seen) > t)
                        if not ways:
                            continue
                        mass *= Q(ways, len(future) * (n - k - 1))
                law[tuple(self.panel.worlds[i] for i in idx)] = mass
        _require(sum(law.values()) == 1, "incomplete conditional law")
        return law


def _guard(work, limit):
    _require(type(limit) is int and limit >= 1 and work <= limit, "offline subset limit exceeded")
