"""A town fair with two independent vendors and one municipal crew.

Only this module can take a booking, release reserved cash and settle receipts.
The choice of the realized day never belongs in the organizer's input.
"""
from dataclasses import dataclass


class Illegal(ValueError):
    pass


def require(valid, message):
    if not valid:
        raise Illegal(message)


@dataclass(frozen=True)
class Day:
    bulletin: int
    effort: tuple[int, int]
    outside: tuple[int, int]
    sales: tuple[int, int]

    def __post_init__(self):
        require(type(self.bulletin) is int and self.bulletin in (0, 1), "bad bulletin")
        for pair in (self.effort, self.outside, self.sales):
            require(type(pair) is tuple and len(pair) == 2 and all(type(n) is int and n >= 0 for n in pair),
                    "bad private costs or receipts")


@dataclass(frozen=True)
class Market:
    name: str
    treasury: int
    wages: tuple[int, int]
    prior: tuple[Day, ...]

    def __post_init__(self):
        require(type(self.name) is str and self.name and type(self.treasury) is int and self.treasury >= 0,
                "missing market or credit")
        require(type(self.wages) is tuple and len(self.wages) == 2 and
                all(type(n) is int and n > 0 for n in self.wages), "bad wages")
        require(type(self.prior) is tuple and len(self.prior) == 6 and
                all(type(w) is Day for w in self.prior), "need six public probability atoms")


@dataclass(frozen=True, order=True)
class Offer:
    stall: int  # 0 sends no invitation, 1 and 2 are different vendors.
    fee: int

    def __post_init__(self):
        require(type(self.stall) is int and type(self.fee) is int and
                (self.stall == self.fee == 0 or self.stall in (1, 2) and self.fee in (2, 4)), "invalid offer")


def menu(market):
    return (Offer(0, 0), *(Offer(i, price) for i in (1, 2) for price in (2, 4)
                            if 1 + price <= market.treasury))


@dataclass(frozen=True)
class Invitation:
    offer: Offer
    posting: int
    held: int
    free: int


def reserve(market, offer):
    require(type(offer) is Offer and offer in menu(market), "unfunded invitation")
    posting = int(offer.stall != 0)
    return Invitation(offer, posting, offer.fee, market.treasury - posting - offer.fee)


def accepts(fee, effort, outside):
    """A vendor values its own guaranteed fee less effort. Ties retain outside work."""
    return fee - effort > outside


@dataclass(frozen=True)
class Notice:
    offer: Offer
    accepted: bool
    bulletin: int | None
    free: int

    @property
    def signal(self):
        return (self.accepted, self.bulletin)


def reply(invitation, day):
    i = invitation.offer.stall - 1
    yes = i >= 0 and accepts(invitation.held, day.effort[i], day.outside[i])
    return Notice(invitation.offer, yes, day.bulletin, invitation.free + (0 if yes else invitation.held))


def assignments(market, notice):
    return (0, *(i for i in (1, 2) if market.wages[i-1] <= notice.free
                 and not (notice.accepted and notice.offer.stall == i)))


@dataclass(frozen=True)
class Settlement:
    crew: int
    paid: int
    staffing: int
    receipts: tuple[int, int]
    payoffs: tuple[int, int]
    treasury: int

    def gain(self, market):
        return self.treasury - market.treasury


def _settle(market, day, notice, crew):
    """The same booking and settlement functions are used in forecasting and play."""
    require(type(crew) is int and crew in assignments(market, notice), "occupied or unaffordable stall")
    booked = notice.offer.stall if notice.accepted else 0
    fee = notice.offer.fee if booked else 0
    wages = market.wages[crew-1] if crew else 0
    proceeds = tuple(day.sales[i-1] if i in (booked, crew) else 0 for i in (1, 2))
    incomes = tuple(fee-day.effort[i-1] if i == booked else day.outside[i-1] for i in (1, 2))
    return Settlement(crew, fee, wages, proceeds, incomes, notice.free-wages+sum(proceeds))


def alternatives(market, invitation, day, charge):
    """One transition to the notice and wait outcome, one for each other legal settlement."""
    charge()
    notice = reply(invitation, day)
    for crew in assignments(market, notice):
        if crew:
            charge()
        yield notice, _settle(market, day, notice, crew)


def terminal_values(market, charge, reuse):
    """Paid effects live only for this market, this projection and their exact atom.

    The crew earns the same net at an unoccupied stall as in the paid outside
    option. Reply, available credit and current occupancy are checked afresh.
    Never synthesize a settlement or use an average across days.
    """
    require(type(reuse) is bool, "bad reuse option")
    paid = {}
    for offer in menu(market):
        charge()
        invitation = reserve(market, offer)
        panel = []
        for world, day in enumerate(market.prior):
            if not reuse or not offer.stall:
                direct = tuple(alternatives(market, invitation, day, charge))
                signal = direct[0][0].signal
                gains = tuple((r.crew, r.gain(market), False) for _, r in direct)
                if reuse:
                    for crew, net, _ in gains:
                        if crew:
                            paid[world, crew] = net - gains[0][1]
                panel.append((signal, gains))
                continue
            charge()
            notice = reply(invitation, day)
            wait = _settle(market, day, notice, 0).gain(market)
            gains = [(0, wait, False)]
            for crew in assignments(market, notice):
                if not crew:
                    continue
                key = (world, crew)
                if key in paid:
                    gains.append((crew, wait + paid[key], True))
                    continue
                charge()
                net = _settle(market, day, notice, crew).gain(market)
                gains.append((crew, net, False))
            panel.append((notice.signal, tuple(gains)))
        yield offer, tuple(panel)


class Fair:
    """A single event. Only a notice issued by this instance can advance the booking."""
    def __init__(self, market, realized, *, disclose=True):
        require(type(disclose) is bool, "bad announcement permission")
        self._disclose = disclose
        require(type(realized) is int and 0 <= realized < len(market.prior), "bad day")
        self._market, self._day = market, market.prior[realized]
        self._notice = None
        self._closed = False

    def invite(self, offer):
        require(self._notice is None, "invitation already issued")
        invitation = reserve(self._market, offer)
        message = reply(invitation, self._day)
        self._notice = message if self._disclose else Notice(offer, message.accepted, None, message.free)
        return self._notice

    def deploy(self, notice, crew):
        require(not self._closed and self._notice is not None and notice is self._notice, "stale booking")
        result = _settle(self._market, self._day, self._notice, crew)
        self._closed = True
        return result
