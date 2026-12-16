"""Audit the implementability of a paid contingent plan across an interface.

No simulation. A transition certificate comes from the caller. See contingent
for the finite atom, replay, exact utility and reservation assumptions. A key
is the entire information available BEFORE the action at the receiving end.
All reached choices (even pass, release and ex ante commitments) must appear.
Do not use an oracle world, unread message, unavailable clock or plan number.
The richer key can distinguish occurrences which a forgetful receiver cannot.
Audit is for pure causal team policies under a fixed ex ante objective.
"""
from dataclasses import dataclass, replace
from typing import Hashable

from .contingent import Choice, Comparison, Hold, Optima, Problem, Restriction, solve


def _need(ok, reason):
    if not ok:
        raise ValueError(reason)


def _name(key):
    _need(key is not None and key != "", "missing information key")
    try:
        hash(key)
    except TypeError as e:
        raise ValueError("unhashable key") from e


def _limit(n):
    _need(n is None or type(n) is int and n >= 0, "invalid arithmetic cap")


@dataclass(frozen=True)
class Delivery:
    actor: Hashable
    sent: Hashable
    received: Hashable

    def __post_init__(self):
        for key in (self.actor, self.sent, self.received):
            _name(key)


@dataclass(frozen=True)
class Audit:
    comparison: Comparison
    channel: tuple[Delivery, ...]
    # None means no deployed decoder was supplied. Otherwise compare only
    # with a decoder defined on the entire paid input alphabet.
    deployed: Optima | None
    program_probes: int
    program_evaluations: int

    @property
    def representation(self):
        return self.comparison.marginal

    @property
    def implementation(self):
        if self.deployed is None:
            return None
        best = self.comparison.restricted
        fixed = self.deployed
        if fixed.lower is None:
            return None
        lo = 0 if best.lower is None or fixed.upper is None else max(0, best.lower - fixed.upper)
        return lo, None if best.upper is None else best.upper - fixed.lower


def audit(problem: Problem, channel: tuple[Delivery, ...], *, max_joins: int | None,
          decoder: tuple[Choice, ...] | None = None) -> Audit:
    """Return rich vs received vs optional fixed program on the same root.

    An observation maps to a single coarsened observation of the same actor.
    Fixed input choices are keyed by the *received* observation. Extra program
    entries are permitted (a deployment may span several roots). The join cap
    applies to strategy search. Fixed decoding is a separate linear pass, with
    its own row and score counters. This pass can provide a witness even when
    combination search did not reach the deployed strategy.
    """
    _limit(max_joins)
    _need(isinstance(problem, Problem) and type(channel) is tuple and
          all(isinstance(d, Delivery) for d in channel), "bad handoff")
    slots = {c.slot for col in problem.columns for t in col.traces for c in t.choices}
    routes = {(d.actor, d.sent): (d.actor, d.received) for d in channel}
    _need(len(routes) == len(channel) and slots == routes.keys(), "unmatched delivery")
    aliases = {}
    for d in channel:
        aliases.setdefault((d.actor, d.received), []).append(d.sent)
    classes = tuple((actor, tuple(h)) for (actor, _), h in aliases.items() if len(h) > 1)
    result = solve(problem, Restriction(classes), max_joins=max_joins)
    probes = evaluations = 0
    deployed = None
    if decoder is not None:
        _need(type(decoder) is tuple and all(isinstance(c, Choice) for c in decoder), "invalid program")
        orders = {c.slot: c.action for c in decoder}
        _need(len(orders) == len(decoder) and aliases.keys() <= orders.keys(), "incomplete or ambiguous program")
        deployed, probes, evaluations = _replay(problem, routes, orders)
        if deployed.lower is not None:
            # A paid fixed program is admissible on both sides. Arithmetic
            # counters and all prior witnesses still refer to the original run.
            result = replace(result, opened=_include(result.opened, deployed),
                             restricted=_include(result.restricted, deployed))
    return Audit(result, channel, deployed, probes, evaluations)


def _include(best, fixed):
    if best.lower is not None and best.lower > fixed.lower:
        return best
    _need(best.status != "infeasible" and (best.upper is None or best.upper >= fixed.lower),
          "witness contradicts upper bound")
    ties = best.witnesses if best.lower == fixed.lower else ()
    return Optima(fixed.lower, best.upper, tuple(dict.fromkeys(ties + fixed.witnesses)), best.complete)


def _replay(problem, routes, orders):
    balance, seen, choices = dict(problem.capacity), set(), set()
    totals, probes, missing = [], 0, False
    failed = Optima(None, None, (), True)
    for col in problem.columns:
        for trace in col.traces:
            probes += 1
            if all(orders[routes[c.slot]] == c.action for c in trace.choices):
                totals.append(trace.total)
                choices.update(trace.choices)
                for hold in trace.holds:
                    if hold.contract not in seen:
                        balance[hold.account] -= hold.units
                        if balance[hold.account] < 0:
                            return failed, probes, 0
                        seen.add(hold.contract)
                # Column checked unique replay when constructed.
                break
        else:
            if col.closed:
                return failed, probes, 0
            missing = True
            totals.append(col.unseen)
    upper = None if None in totals else problem.objective.score(totals, problem.mass)
    if missing:
        return Optima(None, upper, (), False), probes, int(upper is not None)
    return Optima(upper, upper, (frozenset(choices),), True), probes, 1


@dataclass(frozen=True)
class Common:
    status: str
    decoder: frozenset[Choice] | None
    reservations: frozenset[Hold] | None
    attempts: int
    conflicts: int
    profiles: int


def common_optimum(audits: tuple[Audit, ...], *, max_attempts: int | None,
                   shared: tuple[tuple[Hashable, int], ...] = ()) -> Common:
    """Can ONE received program attain every *separate* optimum?

    Inputs are alternatives. No artificial probability over roots or pooling
    of their objectives. Names of receiving histories have common semantics.
    For explicitly shared ex ante accounts take the union of held contracts
    even across roots; all other capacities apply within their own root only.
    Jointly payable costs affecting net results must already be in the rows.
    This cannot choose optimal fees for a changing bundle. Selection of one
    root ex ante need not support the other roots at all.
    """
    _limit(max_attempts)
    _need(type(audits) is tuple and audits and all(isinstance(a, Audit) for a in audits),
          "invalid audits")
    _need(type(shared) is tuple and all(type(entry) is tuple and len(entry) == 2 for entry in shared),
          "bad joint accounts")
    for key, size in shared:
        _name(key)
        _need(type(size) is int and size >= 0, "bad joint limit")
    limits = dict(shared)
    _need(len(limits) == len(shared), "repeated joint account")
    roots = {a.comparison.problem.first for a in audits}
    _need(len(roots) == len(audits), "repeated root")
    known, proved, menus, bills = True, True, [], {}
    for a in audits:
        p, best = a.comparison.problem, a.comparison.restricted
        if best.status == "infeasible":
            return Common("infeasible-root", None, None, 0, 0, 0)
        known &= best.complete
        proved &= best.lower is not None and best.lower == best.upper
        routes = {(d.actor, d.sent): d.received for d in a.channel}
        menu = {}
        for winner in best.witnesses:
            commands = frozenset(Choice(c.actor, routes[c.slot], c.action) for c in winner)
            reservations = set()
            for col in p.columns:
                # The column constructor enforces unique deterministic replay.
                rows = {t for t in col.traces if winner.issuperset(t.choices)}
                _need(len(rows) == 1, "invalid winner receipt")
                for hold in next(iter(rows)).holds:
                    if hold.account in limits:
                        _need(bills.setdefault(hold.contract, hold) == hold, "inconsistent shared hold")
                        reservations.add(hold)
            menu[commands, frozenset(reservations)] = None
        menus.append(tuple(menu))

    menus.sort(key=len)
    profiles = sum(map(len, menus))
    if not proved:
        return Common("unknown", None, None, 0, 0, profiles)
    attempts = conflicts = 0
    stack = [(0, {}, frozenset(), limits)]
    while stack:
        index, program, held, balance = stack.pop()
        level = len(stack)
        if level == len(menus):
            output = frozenset(Choice(*k, v) for k, v in program.items())
            return Common("witness", output, held, attempts, conflicts, profiles)
        if index == len(menus[level]):
            continue
        if attempts == max_attempts:
            return Common("unknown", None, None, attempts, conflicts, profiles)
        stack.append((index + 1, program, held, balance))
        commands, extra = menus[level][index]
        attempts += 1
        merged = program.copy()
        if any(merged.setdefault(c.slot, c.action) != c.action for c in commands):
            conflicts += 1
            continue
        after = balance.copy()
        for h in extra - held:
            after[h.account] -= h.units
        if min(after.values(), default=0) < 0:
            conflicts += 1
            continue
        stack.append((0, merged, held | extra, after))
    return Common("incompatible" if known else "unknown", None, None, attempts, conflicts, profiles)


@dataclass(frozen=True)
class Demand:
    sender: Hashable
    actor: Hashable
    local: Hashable
    action: Hashable
    delivered: bool = True

    def __post_init__(self):
        for key in (self.sender, self.actor, self.local, self.action):
            _name(key)
        _need(type(self.delivered) is bool, "missing timing")


@dataclass(frozen=True)
class Alphabet:
    status: str
    lower: int | None
    upper: int | None
    encoding: tuple
    collision: tuple
    comparisons: int
    edges: int
    trials: int


def minimum_signals(demands: tuple[Demand, ...], *, max_trials: int | None) -> Alphabet:
    """Single costless mandatory broadcast of one symbol, at a fixed point.

    Sender keys are the classes observable when sending. Receiver-local keys
    EXCLUDE the symbol. Delivery is known at each event; no symbol is seen
    where delivered=False. The local observations, action and feasible list
    are fixed independently of the code. Every sender can use every symbol.
    Noiseless receipt, same decoder per receiver, no strategic audience.
    Do not apply to selectable actions, delayed feedback, paid, restricted or
    state-changing messages. No extra communication is enabled by this test.

    Pair construction and an initial greedy upper bound are always charged
    separately from capped exact color search. Return event indices on an
    impossible discrimination. A one-symbol channel needs no information.
    """
    _need(type(demands) is tuple and demands and all(isinstance(e, Demand) for e in demands),
          "expected action demands")
    _limit(max_trials)
    sender = tuple(dict.fromkeys(e.sender for e in demands))
    ids = {k: i for i, k in enumerate(sender)}
    adj = [set() for _ in sender]
    prior = {}
    pairs = edges = trials = 0
    for j, item in enumerate(demands):
        group = prior.setdefault((item.actor, item.local, item.delivered), [])
        v = ids[item.sender]
        for i in group:
            pairs += 1
            other = demands[i]
            if item.action == other.action:
                continue
            u = ids[other.sender]
            if not item.delivered or u == v:
                return Alphabet("impossible", None, None, (), (i, j), pairs, edges, 0)
            if u not in adj[v]:
                edges += 1
                adj[u].add(v)
                adj[v].add(u)
        group.append(j)

    # Deterministic order. Build a clique lower bound and a valid greedy
    # coloring; exact search only needs the intervening alphabet sizes.
    order = sorted(range(len(sender)), key=lambda i: -len(adj[i]))
    clique, greedy = set(), {}
    for v in order:
        if clique <= adj[v]:
            clique.add(v)
        used = {greedy[u] for u in adj[v] if u in greedy}
        greedy[v] = next(c for c in range(len(used) + 1) if c not in used)
    lo, hi = len(clique), 1 + max(greedy.values())

    def result(bound, code):
        alphabet = 1 + max(code.values())
        enc = tuple((s, code[i]) for i, s in enumerate(sender))
        return Alphabet("optimal" if bound == alphabet else "bounded", bound, alphabet, enc, (),
                        pairs, edges, trials)

    for limit in range(lo, hi):
        # Retain a single path. Introduce at most one previously unused
        # color at each depth; all symbols are freely interchangeable.
        program = {}
        frames = [(0, 0)]
        while frames:
            candidate, count = frames.pop()
            level = len(frames)
            if level == len(order):
                return result(limit, program)
            v = order[level]
            program.pop(v, None)
            if candidate >= min(count + 1, limit):
                continue
            if trials == max_trials:
                return result(limit, greedy)
            trials += 1
            frames.append((candidate + 1, count))
            if all(program.get(u) != candidate for u in adj[v]):
                program[v] = candidate
                frames.append((0, max(count, candidate + 1)))
    return result(hi, greedy)
