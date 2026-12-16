"""Check the joint timing of already authorized transfers and cash receipts.

A task's status is independent of the position and release of its carrier.
One authority's tape at a time. A clearinghouse can be an authority if its
adapter is actually empowered to order every transfer. The adapter supplies
the observed legs, feasibility, costs, deadlines and the ordering of events
within a tick. The checker cannot infer these from a geometric distance.
No lookahead calls, effects on the game, payoff, or implicit free return.
"""

from dataclasses import dataclass, replace
from typing import Hashable

from .commitments import Balance, Posting, reconcile


def _require(ok, msg):
    if not ok:
        raise ValueError(msg)


def _key(x):
    _require(x is not None and x != "", "missing key")
    try:
        hash(x)
    except TypeError as err:
        raise ValueError("key must be immutable") from err


@dataclass(frozen=True)
class Leg:
    start: Hashable
    end: Hashable
    earliest: int  # Physical lower bound. Elapsed time does not certify arrival.

    def __post_init__(self):
        _key(self.start)
        _key(self.end)
        _require(type(self.earliest) is int and self.earliest >= 0, "invalid arrival bound")


@dataclass(frozen=True)
class Transfer:
    tick: int
    event: Hashable
    owner: Hashable
    asset: Hashable
    claim: Hashable
    operation: str
    place: Hashable | None = None
    leg: Leg | None = None

    def __post_init__(self):
        _require(type(self.tick) is int and self.tick >= 0, "invalid tick")
        for k in (self.event, self.owner, self.asset, self.claim):
            _key(k)
        _require(self.operation in ("assign", "depart", "arrive", "invalidate", "interrupt", "release", "lost"),
                 "unknown transfer")
        if self.operation == "depart":
            _require(self.place is None and isinstance(self.leg, Leg) and self.leg.earliest >= self.tick,
                     "missing or stale leg")
        else:
            if self.operation == "interrupt":
                # Rule receipt of a lawful stop in transit, retaining the claim.
                _require(isinstance(self.leg, Leg), "missing interrupted leg")
                _key(self.place)
                return
            _require(self.leg is None, "extraneous leg")
            if self.operation in ("assign", "arrive", "release"):
                _key(self.place)
            else:
                _require(self.place is None, "extraneous location")


@dataclass(frozen=True)
class Cash:
    account: Hashable
    posting: Posting

    def __post_init__(self):
        _key(self.account)
        _require(isinstance(self.posting, Posting), "invalid posting")


@dataclass(frozen=True)
class Asset:
    place: Hashable | None
    claim: Hashable | None = None
    leg: Leg | None = None
    invalid: bool = False
    lost: bool = False

    @property
    def free(self):
        return self.claim is None and not self.lost

    def apply(self, e: Transfer):
        _require(not self.lost, "lost asset")
        if e.operation == "assign":
            _require(self.free and self.place == e.place, "not released here")
            return Asset(self.place, e.claim)
        _require(e.claim == self.claim, "unmatched assignment")
        if e.operation == "lost":
            return Asset(None, lost=True)
        if e.operation == "invalidate":
            _require(not self.invalid, "already invalidated")
            return replace(self, invalid=True)
        if e.operation == "depart":
            _require(self.place == e.leg.start and not self.invalid, "wrong origin or expired order")
            return replace(self, place=None, leg=e.leg)
        if e.operation == "interrupt":
            _require(self.leg == e.leg, "cannot interrupt a different trip")
            return replace(self, place=e.place, leg=None)
        if e.operation == "arrive":
            _require(self.leg is not None and e.place == self.leg.end and e.tick >= self.leg.earliest,
                     "arrival without a matching physical path")
            return replace(self, place=e.place, leg=None)
        _require(e.operation == "release" and self.place == e.place, "release without possession")
        return Asset(e.place)


@dataclass(frozen=True)
class Snapshot:
    scope: Hashable  # Session, rule version and visibility contract.
    owner: Hashable
    revision: Hashable
    tick: int
    opening: tuple[tuple[Hashable, Hashable], ...]  # Asset and original location.
    funds: tuple[tuple[Hashable, int], ...]
    history: tuple[Transfer | Cash, ...] = ()

    def __post_init__(self):
        for k in (self.scope, self.owner, self.revision):
            _key(k)
        _require(type(self.tick) is int and self.tick >= 0 and type(self.history) is tuple, "bad snapshot")
        for rows in (self.opening, self.funds):
            _require(type(rows) is tuple and all(type(row) is tuple and len(row) == 2 for row in rows),
                     "bad opening inventory")
            for key, value in rows:
                _key(key)
                _key(value)
            _require(len(dict(rows)) == len(rows), "duplicate opening balance")
        _require(all(type(n) is int and n >= 0 for _, n in self.funds), "bad funds")


@dataclass(frozen=True)
class Position:
    assets: dict[Hashable, Asset]
    balances: dict[Hashable, Balance]


def project(current: Snapshot, expected: Snapshot, events: tuple[Transfer | Cash, ...] = ()) -> Position:
    """Replay a whole proposed batch on one immutable snapshot or reject all.

    A plan is a conditional projection. Only actual receipts can be used as
    history at the next epoch. Compare against the live version atomically
    at the point of commitment, including for an empty plan. No operations
    here commit to shared storage. For a legal diversion before the old
    destination supply an explicit rule-authorized interruption at the
    newly known location, followed by release or a new leg. A claim identifies one assignment.
    """
    _require(isinstance(current, Snapshot) and isinstance(expected, Snapshot)
             and expected == current and type(events) is tuple, "stale proposal")
    assets = {k: Asset(v) for k, v in current.opening}
    entries = {k: [] for k, _ in current.funds}
    identities, assignments = set(), set()
    tick = 0
    for historic, batch in ((True, current.history), (False, events)):
        for row in batch:
            _require(isinstance(row, (Transfer, Cash)), "unknown receipt")
            e = row.posting if isinstance(row, Cash) else row
            _key(e.event)
            _require(e.owner == current.owner and e.event not in identities, "foreign or duplicate receipt")
            identities.add(e.event)
            _require(type(e.tick) is int and e.tick >= tick and
                     (e.tick <= current.tick if historic else e.tick >= current.tick), "out of order")
            tick = e.tick
            if isinstance(row, Cash):
                _require(row.account in entries, "unknown account")
                entries[row.account].append(e)
                continue
            _require(e.asset in assets, "unowned asset")
            if e.operation == "assign":
                _require(e.claim not in assignments, "reused assignment ID")
                assignments.add(e.claim)
            assets[e.asset] = assets[e.asset].apply(e)
    return Position(assets, {k: reconcile(current.owner, stock, entries[k]) for k, stock in current.funds})
