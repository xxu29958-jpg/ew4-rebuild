"""A bounded adapter to Strategy Lab. No realized world is passed to search."""
from dataclasses import dataclass
from fractions import Fraction as Q
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "tools")]
from market import Offer, alternatives, menu, reserve  # noqa: E402
from strategy_lab.continuation import WorldSet  # noqa: E402
from strategy_lab.recourse import Observation, Payoff, Study, solve_independent  # noqa: E402

# Six equal atoms. Unit 1/24 keeps both the bottom 1.5 draws and the 3:1 blend exact.
UNIT = 24
LIMIT = 96


@dataclass(frozen=True)
class Table:
    offers: tuple[tuple[Offer, Study], ...]
    nodes: int


def project(market, cap=LIMIT):
    """One joint experiment. Both information treatments use these same paid outcomes."""
    if type(cap) is not int or not 0 <= cap <= LIMIT:
        raise ValueError("bad projection cap")
    used = 0

    def charge():
        nonlocal used
        if used == cap:
            raise ValueError("incomplete panel")
        used += 1

    scope = WorldSet(market, "organizer", "one fair v1, uniform", tuple(range(len(market.prior))))
    result = []
    for offer in menu(market):
        charge()
        invitation = reserve(market, offer)
        observations, menus, payoffs = [], {}, []
        for world, day in enumerate(market.prior):
            choices = tuple(alternatives(market, invitation, day, charge))
            signal = choices[0][0].signal
            actions = tuple(r.crew for _, r in choices)
            if menus.setdefault(signal, actions) != actions:
                raise ValueError("private feasibility reveals the world")
            observations.append(Observation(world, signal, 1))
            payoffs.extend(Payoff(world, r.crew, r.gain(market) * UNIT) for _, r in choices)
        study = Study(scope, tuple(observations), tuple(sorted(menus.items())), tuple(payoffs))
        result.append((offer, study))
    return Table(tuple(result), used)


@dataclass(frozen=True, order=True)
class Policy:
    offer: Offer
    # One response per message. When the bulletin is withheld, only the answer is available.
    reactions: tuple[tuple[tuple[bool, int | None], int], ...]

    def respond(self, notice):
        if notice.offer != self.offer:
            raise ValueError("unexpected offer")
        try:
            return dict(self.reactions)[notice.signal]
        except KeyError as exc:
            raise ValueError("unexpected public message") from exc


@dataclass(frozen=True)
class Choice:
    score: Q  # In unscaled currency.
    best: tuple[Policy, ...]
    probes: int  # Offline root thresholds, not rule transitions.

    @property
    def first(self):
        return self.best[0]


def restrict(signal, disclose):
    return signal if disclose else (signal[0], None)


def decide(table, disclose):
    """Maximize one joint root objective and return all ties in public, deterministic order."""
    if type(disclose) is not bool:
        raise ValueError("bad information mode")
    best, policies, probes = None, [], 0
    for offer, study in table.offers:
        labels = tuple(restrict(s, disclose) for s, _ in study.menus)
        opt = solve_independent(study, labels=labels)
        probes += opt.evaluations
        if best is None or opt.score > best:
            best, policies = opt.score, []
        if opt.score == best:
            for actions in opt.policies():
                replies = dict(zip(labels, actions, strict=True))
                policies.append(Policy(offer, tuple(replies.items())))
    if best is None:
        raise ValueError("missing offers")
    return Choice(best / UNIT, tuple(sorted(policies)), probes)
