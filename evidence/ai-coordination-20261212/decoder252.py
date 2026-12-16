"""Independent finite-game check of a paid interface. Pass category/seed lines on stdin."""
from collections import Counter
from fractions import Fraction
from itertools import product
import json
from pathlib import Path
from random import Random
import sys

if not __debug__:
    raise RuntimeError("Assertions required")

base = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(base / "tools"))
from strategy_lab.channels import Demand, Delivery, audit, common_optimum, minimum_signals
from strategy_lab.contingent import Choice, Column, Hold, Problem, Preference, Trace
from strategy_lab.continuation import Objective, WorldSet

Q = Fraction
counts = Counter()


def payoff(values, masses, risk):
    # Independent risk calculation: expand integer mass, then subdivide every
    # atom into equally likely microstates. Never use a library score here.
    w, alpha, rounded, correction = risk
    draws = sorted(v for v, m in zip(values, masses) for _ in range(m))
    sub = [v for v in draws for _ in range(alpha.denominator)]
    low = sub[:len(draws)*alpha.numerator]
    mean = Q(sum(draws), len(draws))
    tail = Q(sum(low), len(low))
    if rounded:
        blended = (1-w)*int(mean)+w*int(tail)
        result = (1 if blended >= 0 else -1) * ((2*abs(blended.numerator)+blended.denominator)
                                                 // (2*blended.denominator))
        return min(13, max(-8, result + correction))
    return (1-w)*mean+w*tail


def enumerate_programs(atoms, prices, cap, risk, first):
    """A direct table of causal programs; no columns, joins or search bounds."""
    masses = [z["mass"] for z in atoms]
    rich, best, programs = None, None, []
    for reserve, ax, ay, bx, by in product((0, 1), repeat=5):
        local = {("owner", 0): reserve}
        authorized = True
        promised = set()
        results = []
        for z in atoms:
            a = (ax, ay)[z["x"]]
            stop = z["end"][reserve, a]
            b = 0 if stop else (bx, by)[z["y"]]
            amt, token, valid = z["answers"][reserve, a, b]
            if not valid:
                break
            if token is not None:
                promised.add(token)
            if local.setdefault(z["left"], a) != a:
                authorized = False
            if not stop and local.setdefault(z["right"], b) != b:
                authorized = False
            results.append(amt - reserve*prices[first])
        else:
            if sum(1 + (t % 2) for t in promised) > cap:
                continue
            score = payoff(results, masses, risk)
            rich = score if rich is None else max(rich, score)
            if not authorized:
                continue
            if best is None or best < score:
                best, programs = score, []
            if best == score:
                programs.append((local, promised))
    return rich, best, programs


def fixed_program(atoms, prices, cap, risk, first, orders):
    reserve = orders["owner", 0]
    held, net = set(), []
    for z in atoms:
        a = orders[z["left"]]
        b = 0 if z["end"][reserve, a] else orders[z["right"]]
        amt, token, valid = z["answers"][reserve, a, b]
        if not valid:
            return None
        if token is not None:
            held.add(token)
        net.append(amt-reserve*prices[first])
    if sum(1 + (t % 2) for t in held) > cap:
        return None
    return payoff(net, [z["mass"] for z in atoms], risk)


def common(programs, other, shared):
    for left, h in programs:
        for right, k in other:
            if shared is not None and sum(1+t % 2 for t in h | k) > shared:
                continue
            if all(left.get(key, v) == v for key, v in right.items()):
                return True
    return False


def generate(rng, size):
    # The owner commits before a signal. Two binary decisions may use
    # different signals, have forgotten the stage, or end early.
    lose_a, lose_b, same = (rng.randrange(2) for _ in range(3))
    rows = []
    for _ in range(size):
        x, y = rng.randrange(2), rng.randrange(2)
        left = ("dispatch", x if not lose_a else 0)
        right = ("dispatch" if same else "return", y if not lose_b else 0)
        end = {(r, a): not rng.randrange(5) for r, a in product(range(2), repeat=2)}
        answers = {}
        synergy = rng.randint(-10, 10)
        for r, a, b in product(range(2), repeat=3):
            amt = rng.randint(-8, 13) + synergy*a*b
            token = rng.choice([None, None, None, 0, 1, 2, 3])
            answers[r, a, b] = amt, token, bool(rng.randrange(7))
        rows.append(dict(x=x, y=y, mass=rng.randint(1, 3), left=left, right=right, end=end, answers=answers))
    return rows


def compile_problem(rng, atoms, prices, cap, risk, root, hide):
    mass = tuple(z["mass"] for z in atoms)
    panel = WorldSet("reserve", "owner", "horizon-3", tuple(range(len(mass))))
    w, alpha, integral, adjust = risk
    pref = Preference(w, alpha, Objective(w, adjust, -8, 13) if integral else None)
    columns, route = [], {}
    transitions = 0
    for i, z in enumerate(atoms):
        traces, hidden = [], []
        transitions += 1  # conservative accounting per exogenous atom
        for r in range(2):
            transitions += 1
            for a in range(2):
                transitions += 1
                stop = z["end"][r, a]
                for b in range(1 if stop else 2):
                    transitions += int(not stop)
                    amount, token, ok = z["answers"][r, a, b]
                    if not ok:
                        continue
                    total = amount - prices[root] * r
                    if hide and rng.randrange(4) == 0:
                        hidden.append(total)
                        continue
                    contract = () if token is None else (Hold(token, "space", 1 + token % 2),)
                    loc = [Choice("owner", 0, r), Choice(z["left"][0], (1, z["x"]), a)]
                    if not stop:
                        loc.append(Choice(z["right"][0], (2, z["y"]), b))
                    for c, receipt in zip(loc, (("owner", 0), z["left"], z["right"])):
                        route[c.slot] = receipt[1]
                    row = Trace(tuple(loc), total, contract)
                    traces.append(row)
                    if rng.randrange(7) == 0:
                        traces.append(row)
        unseen = max(hidden) + rng.randrange(3) if hidden and rng.randrange(5) else None
        columns.append(Column(i, mass[i], tuple(traces), not hidden, unseen))
    p = Problem(panel, root, tuple(columns), (("space", cap),), pref)
    return p, tuple(Delivery(k, h, v) for (k, h), v in route.items()), transitions


def interval(sol, value, exhaustive):
    if exhaustive:
        assert sol.complete and sol.lower == sol.upper == value
    if sol.status == "infeasible":
        assert value is None
    if sol.lower is not None:
        assert value is not None and sol.lower <= value
    if sol.upper is not None and value is not None:
        assert sol.upper >= value
    if sol.complete:
        assert sol.lower == value


def run_game(rng, hide):
    name = "partial" if hide else "complete"
    n = rng.randint(1, 4)
    roots = 2 if n < 4 else 1
    cap = rng.randrange(5)
    risk = (rng.choice([0, Q(1, 5), Q(1, 2), 1]), rng.choice([Q(1, 4), Q(2, 3), Q(1, 2), 1]),
            rng.randrange(2), rng.randint(-2, 2))
    prices = [rng.randint(-2, 6) for _ in range(roots)]
    atoms = [generate(rng, n) for _ in range(roots)]
    for i in range(1, roots):
        for before, after in zip(atoms[0], atoms[i]):
            after["mass"] = before["mass"]
    orders = {(c, v): rng.randrange(2) for c in ("owner", "dispatch", "return") for v in (0, 1)}
    decoder = tuple(Choice(c, h, a) for (c, h), a in orders.items())
    moves, all_best, audits = 0, [], []
    for first, env in enumerate(atoms):
        full, value, programs = enumerate_programs(env, prices, cap, risk, first)
        fixed = fixed_program(env, prices, cap, risk, first, orders)
        problem, channel, work = compile_problem(rng, env, prices, cap, risk, first, hide)
        moves += work
        limit = rng.randrange(18) if hide else None
        result = audit(problem, channel, max_joins=limit, decoder=decoder)
        a = result.comparison
        interval(a.opened, full, not hide)
        interval(a.restricted, value, not hide)
        interval(result.deployed, fixed, not hide)
        if limit is not None:
            assert a.joins <= limit
        for gap, x, y in ((result.representation, full, value), (result.implementation, value, fixed)):
            if gap is not None:
                assert x is not None and y is not None and gap[0] <= x-y
                assert gap[1] is None or x-y <= gap[1]
            if not hide and y is not None:
                assert gap == (x-y, x-y)
        counts[name+" roots"] += 1
        counts[name+" joins"] += a.joins
        counts[name+" evaluations"] += a.evaluations
        counts[name+" probes"] += result.program_probes
        counts[name+" deployed scores"] += result.program_evaluations
        counts[name+" duplicates"] += a.duplicates
        counts[name+" restricted "+a.restricted.status] += 1
        if not hide:
            counts["information destroys feasibility"] += full is not None and value is None
            counts["positive representation gap"] += value is not None and full > value
            counts["program fails"] += value is not None and fixed is None
            counts["positive implementation gap"] += fixed is not None and value > fixed
        all_best.append(programs)
        audits.append(result)
    assert moves <= 96
    counts["max transitions"] = max(counts["max transitions"], moves)
    counts[name+" transitions"] += moves
    if roots == 2:
        shared = rng.choice([None, 0, 1, 2, 3])
        limit = rng.randrange(8) if hide else None
        match = common_optimum(tuple(audits), max_attempts=limit,
                               shared=() if shared is None else (("space", shared),))
        valid = common(*all_best, shared)
        if match.status != "unknown":
            assert (match.status == "witness") == valid
        if not hide:
            assert match.status != "unknown"
        if limit is not None:
            assert match.attempts <= limit
        counts[name+" joint "+match.status] += 1
        counts[name+" joint attempts"] += match.attempts


def graph(rng):
    n = rng.randrange(1, 7)
    rows = []
    for i in range(n):
        rows.append(Demand(i, 0, ("base", i), 0))
    for j, (i, k) in enumerate(product(range(n), repeat=2)):
        if i >= k or rng.randrange(3) == 0:
            continue
        rows.extend((Demand(i, 1, j, 0), Demand(k, 1, j, 1)))
    for _ in range(rng.randrange(8)):
        rows.append(Demand(rng.randrange(n), rng.randrange(2), rng.randrange(3),
                           rng.randrange(2), bool(rng.randrange(4))))

    def works(program):
        table = {}
        for z in rows:
            key = (z.actor, z.local, program[z.sender] if z.delivered else None)
            if table.setdefault(key, z.action) != z.action:
                return False
        return True

    optimum = None
    if works(range(n)):
        for k in range(1, n + 1):
            if any(works(p) for p in product(range(k), repeat=n)):
                optimum = k
                break
    for budget in (None, rng.randrange(5)):
        sol = minimum_signals(tuple(rows), max_trials=budget)
        if budget is None:
            assert sol.lower == sol.upper == optimum
        else:
            assert sol.trials <= budget
        if optimum is None:
            assert sol.status == "impossible"
            a, b = (rows[i] for i in sol.collision)
            assert a.actor == b.actor and a.local == b.local and a.action != b.action
            assert a.delivered == b.delivered and (a.sender == b.sender or not a.delivered)
        else:
            assert sol.lower <= optimum <= sol.upper and works(dict(sol.encoding))
            assert len(set(dict(sol.encoding).values())) == sol.upper
        counts["capped" if budget is not None else "full trials"] += sol.trials
        counts["graph "+sol.status] += 1
    counts["minimum "+str(optimum)] += 1


for line in sys.stdin:
    label, key = line.split()
    source = Random(int(key))
    counts[label] += 1
    if label in ("complete", "partial"):
        run_game(source, label == "partial")
    else:
        assert label == "minimum"
        graph(source)
assert all(counts[s] for s in ("complete", "partial", "minimum"))
print(json.dumps(counts, sort_keys=True))
