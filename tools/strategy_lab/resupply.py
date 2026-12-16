"""Small deterministic replenishment problems with irrevocable purchases.

Each step receives stock and credits, pays mandatory bills, then permits
integer orders followed by consumption. A quote is one lot per ticket.
An order may debit several constraints at once (e.g. a till and a shared
cumulative ceiling). Its expense is stated once, independently of those
debits. Defer uncertain receipts to a separate scenario. Never optimize
each scenario separately and treat that as a policy before observation.
"""
from dataclasses import dataclass
from math import gcd


@dataclass(frozen=True)
class Lot:
    units: int
    expense: int
    debit: tuple[int, ...]


@dataclass(frozen=True)
class Step:
    credit: tuple[int, ...]
    mandatory: tuple[int, ...]
    inflow: int
    demand: int
    tickets: int
    offers: tuple[Lot, ...]


@dataclass(frozen=True)
class Account:
    funds: tuple[int, ...]
    stock: int
    capacity: int
    steps: tuple[Step, ...]
    discard: bool = True
    closing: int = 0


@dataclass(frozen=True)
class Answer:
    # complete with no receipt proves hard obligations cannot all be met.
    # An interrupted negative result is inconclusive. A positive receipt
    # is executable on this tape even when cheaper ones remain unsearched.
    complete: bool
    cost: int | None
    receipt: tuple[tuple[int, ...], ...] | None
    spent: int
    states: int
    joins: int
    cuts: int
    floor: int | None


def _check(ok):
    if not ok:
        raise ValueError("invalid replenishment tape")


def _integer(n):
    return type(n) is int and n >= 0


def _validate(a):
    _check(isinstance(a, Account) and isinstance(a.funds, tuple) and isinstance(a.steps, tuple))
    n = len(a.funds)
    def vector(x):
        return isinstance(x, tuple) and len(x) == n and all(map(_integer, x))
    _check(vector(a.funds) and type(a.discard) is bool)
    _check(all(map(_integer, (a.stock, a.capacity, a.closing))) and a.stock <= a.capacity)
    for s in a.steps:
        _check(isinstance(s, Step) and vector(s.credit) and vector(s.mandatory))
        _check(isinstance(s.offers, tuple) and all(map(_integer, (s.inflow, s.demand, s.tickets))))
        for lot in s.offers:
            _check(isinstance(lot, Lot) and _integer(lot.units) and lot.units and
                   _integer(lot.expense) and vector(lot.debit))


def verify(a, receipt):
    """Replay a witness in issuer order, with no search or cached effects."""
    _validate(a)
    _check(isinstance(receipt, tuple) and len(receipt) == len(a.steps))
    money, stock, paid = list(a.funds), a.stock, 0
    for s, orders in zip(a.steps, receipt):
        _check(isinstance(orders, tuple) and len(orders) <= s.tickets)
        for j in range(len(money)):
            money[j] += s.credit[j] - s.mandatory[j]
            _check(money[j] >= 0)
        stock += s.inflow
        for slot in orders:
            _check(_integer(slot) and slot < len(s.offers))
            lot = s.offers[slot]
            for j, debit in enumerate(lot.debit):
                money[j] -= debit
                _check(money[j] >= 0)
            stock += lot.units
            paid += lot.expense
        _check(a.discard or stock <= a.capacity)
        stock = min(stock, a.capacity) - s.demand
        _check(stock >= 0)
    _check(stock >= a.closing)
    return paid, tuple(money), stock


def _bound(a):
    # Necessary balance for every prefix, ignoring optional cash debits.
    # Let even mutually exclusive purchases serve the aggregate shortage.
    # This cannot certify affordability or the existence of a single order.
    balance = a.funds
    max_stock = a.stock
    need = a.closing - a.stock
    p, q, g = 0, 0, 0
    for s in a.steps:
        balance = tuple(x + y - z for x, y, z in zip(balance, s.credit, s.mandatory))
        if any(x < 0 for x in balance):
            return None
        need += s.demand - s.inflow
        peak = 0
        for lot in s.offers:
            if not s.tickets or any(d > b for d, b in zip(lot.debit, balance)):
                continue
            peak = max(peak, lot.units)
            g = gcd(g, lot.units)
            if q == 0 or p * lot.units > q * lot.expense:
                p, q = lot.expense, lot.units
        max_stock = min(a.capacity, max_stock + s.inflow + s.tickets * peak) - s.demand
        if max_stock < 0:
            return None
    if max_stock < a.closing:
        return None
    if need <= 0:
        return 0
    return (((need + g - 1) // g) * g * p + q - 1) // q


def solve(a, budget=96):
    """Minimize additional expense on one known tape, without forecasting.

    Each attempted order and close of a period costs one transition,
    including rejected attempts. Screening is linear in tape size. A
    reached node stores remaining balances, stock, period, unused tickets
    and the first allowed index. Within a step effects commute, so only
    nondecreasing order lists need be visited. No stock dominance across
    states, which would fail under no-discard rules. Search may be
    exponential. With a bounded search, storage is O(budget) labels plus
    their witness paths, not an unmetered cartesian product of baskets.
    """
    _check(_integer(budget))
    _validate(a)
    floor = _bound(a)
    if floor is None:
        return Answer(True, None, None, 0, 0, 0, 1, None)
    if not a.steps:
        return Answer(True, 0, (), 0, 1, 0, 0, 0)
    cost = None
    receipt = None
    spent = joins = cuts = 0
    best = {}

    def outcome(done):
        if receipt is not None:
            _check(verify(a, receipt)[0] == cost and cost >= floor)
        return Answer(done, cost, receipt, spent, len(best), joins, cuts, floor)

    def open_period(i, funds, stock, paid, prefix):
        nonlocal cuts
        s = a.steps[i]
        left = tuple(m + c - d for m, c, d in zip(funds, s.credit, s.mandatory))
        stock += s.inflow
        if any(m < 0 for m in left) or (not a.discard and stock > a.capacity):
            cuts += 1
            return
        stack.append((i, left, min(a.capacity, stock), paid, prefix, (), 0, -1))

    # One cursor per stack frame. Never expand all children before
    # checking the remaining budget.
    stack = []
    open_period(0, a.funds, a.stock, 0, ())
    while stack:
        i, funds, stock, paid, prefix, orders, first, cursor = stack.pop()
        s = a.steps[i]
        if cost is not None and paid >= cost:
            cuts += 1
            continue
        if cursor == -1:
            key = i, funds, stock, len(orders), first
            if key in best and best[key] <= paid:
                joins += 1
                continue
            best[key] = paid
        if cursor >= len(s.offers) or (cursor >= 0 and (len(orders) == s.tickets or stock == a.capacity)):
            continue
        if spent == budget:
            return outcome(False)
        spent += 1
        stack.append((i, funds, stock, paid, prefix, orders, first, first if cursor < 0 else cursor + 1))
        if cursor < 0:
            if stock < s.demand:
                continue
            if i + 1 < len(a.steps):
                open_period(i + 1, funds, stock - s.demand, paid, prefix + (orders,))
            elif stock - s.demand >= a.closing:
                cost, receipt = paid, prefix + (orders,)
                if cost == floor:
                    return outcome(True)
            continue
        lot = s.offers[cursor]
        if not a.discard and stock + lot.units > a.capacity:
            continue
        remaining = tuple(b - d for b, d in zip(funds, lot.debit))
        if all(b >= 0 for b in remaining):
            stack.append((i, remaining, min(a.capacity, stock + lot.units), paid + lot.expense,
                          prefix, orders + (cursor,), cursor, -1))
    return outcome(True)
