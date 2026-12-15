"""Reconcile finite resources along one realized or simulated decision path.

Use one account per authority, owner and resource. A request does not lock
funds. A hold locks capacity until canceled, paid or dispatched. Only observed
returns can free dispatched capacity. Delivery consumes the allocated goods.
Event identifiers refer to authoritative effects, never to the number of
goals an effect serves. No notion of prices, eligibility or elapsed game time.
"""
from dataclasses import dataclass
from typing import Hashable, Iterable


@dataclass(frozen=True)
class Posting:
    tick: int
    event: Hashable
    owner: Hashable
    operation: str
    amount: int
    claim: Hashable | None = None


@dataclass(frozen=True)
class Balance:
    stock: int
    held: int
    in_transit: int
    spent: int
    credited: int

    @property
    def free(self):
        return self.stock - self.held - self.in_transit


def reconcile(owner: Hashable, stock: int, postings: Iterable[Posting]) -> Balance:
    """Follow a single ordered ledger. Out-of-order events fail, including early releases.

    Caller supplies the authoritative order within a tick and decomposes
    split payments into identified postings. Use a fresh claim per hold.
    A positive credit is an observed receipt, never a predicted payment.
    """
    if owner is None or owner == "" or type(stock) is not int or stock < 0:
        raise ValueError("invalid account")
    last, spent, credited, held, moving = -1, 0, 0, 0, 0
    seen, holds, trips = set(), {}, {}
    for p in postings:
        if p.owner != owner or p.event is None or p.event == "" or p.event in seen:
            raise ValueError("foreign or repeated event")
        seen.add(p.event)
        if type(p.tick) is not int or p.tick < 0 or p.tick < last or type(p.amount) is not int or p.amount <= 0:
            raise ValueError("invalid time or amount")
        last, n = p.tick, p.amount
        if p.operation in ("hold", "release", "settle", "depart", "return", "deliver"):
            if p.claim is None or p.claim == "":
                raise ValueError("missing claim")
            if p.operation == "hold":
                if p.claim in holds:
                    raise ValueError("repeated claim")
                holds[p.claim] = n
                held += n
            elif p.operation in ("return", "deliver"):
                if trips.get(p.claim, 0) < n:
                    raise ValueError("unmatched trip")
                trips[p.claim] -= n
                moving -= n
                if p.operation == "deliver":
                    stock -= n
                    spent += n
            else:
                if holds.get(p.claim, 0) < n:
                    raise ValueError("unfunded release or settlement")
                holds[p.claim] -= n
                held -= n
                if p.operation == "depart":
                    trips[p.claim] = trips.get(p.claim, 0) + n
                    moving += n
                elif p.operation == "settle":
                    stock -= n
                    spent += n
        elif p.claim is not None:
            raise ValueError("unexpected claim")
        elif p.operation == "credit":
            stock += n
            credited += n
        elif p.operation == "pay":
            stock -= n
            spent += n
        elif p.operation != "request":
            raise ValueError("unknown operation")
        if stock < held + moving:
            raise ValueError("over-allocated account")
    return Balance(stock, held, moving, spent, credited)
