"""Independent finite checks. Supply a private or newly generated two-column split."""
from collections import Counter
from fractions import Fraction as F
from hashlib import sha256
from itertools import combinations, product
import json
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/"tools"))
from strategy_lab.awards import Attempt, Scenario, joint_bounds, rights
from strategy_lab.common_mass import Atom, compare
from strategy_lab.contingent import Preference
from strategy_lab.continuation import Objective

counts = Counter()
digest = sha256()


def need(condition):
    if not condition:
        raise AssertionError("finite check failed")


def tally(key, n=1):
    counts[key] += n


def check_value(row, weights, risk):
    # Work on normalized probabilities. Fill a fractional lower tail by
    # differences of clipped cumulative probabilities, including ties.
    need(sum(weights) == 1)
    ordered = sorted(zip(row, weights))
    def integral(stop):
        area = p = F()
        for v, m in ordered:
            area += v * (min(stop, p + m)-min(stop, p))
            p += m
        return area / stop
    m, t = integral(F(1)), integral(risk.alpha)
    if risk.integer is None:
        return (1-risk.weight)*m + risk.weight*t
    adj = risk.integer
    v = F((1-risk.weight)*int(m) + risk.weight*int(t))
    f = (abs(v.numerator)*2 + v.denominator) // (2*v.denominator)
    return max(adj.floor, min(adj.ceiling, (f if v >= 0 else -f) + adj.adjustment))


def schedule(n, trials, cash):
    # Independently enumerate all assignments to equiprobable slots.
    # The first trial's positive subset is fixed by permutation symmetry.
    keys = {t.right for t in trials}
    assignments = [list(combinations(range(n), int(n*t.chance))) for t in trials]
    assignments[0] = assignments[0][:1]
    outcomes = set()
    payoff = {}
    for bits in product((0, 1), repeat=len(trials)):
        payoff[bits] = cash + sum(max((t.amount for hit, t in zip(bits, trials)
                                     if hit and t.right == k), default=0) for k in keys)
    for seats in product(*assignments):
        outcomes.add(tuple(sorted(payoff[tuple(j in seat for seat in seats)] for j in range(n))))
        tally("permutations")
    least = tuple(map(min, zip(*outcomes)))
    most = tuple(map(max, zip(*outcomes)))
    return outcomes, least, most, len(payoff)


def witness(law, ts, n):
    events = {a.event: a for a in law.arcs}
    need(len(events) == len(ts))
    for t in ts:
        e = events[t.event]
        need(e.length == t.chance and e.amount == t.amount and
             0 <= e.start < 1 and (e.start*n).denominator == 1)
    seen = Counter()
    for j in range(n):
        seen[max((a.amount for a in events.values() if (F(j, n)-a.start) % 1 < a.length), default=0)] += F(1, n)
    need(tuple(sorted(seen.items())) == law.atoms)


def risk(rng, integer):
    w = F(rng.randint(0, 5), 5)
    alpha = F(rng.randint(1, 7), 7)
    return Preference(w, alpha, Objective(w, rng.randint(-3, 3), -9, 8) if integer else None)


def single(rng):
    scenarios, low, high, mass = [], [], [], []
    leaves = 0
    for i in range(rng.randint(1, 3)):
        n = rng.randint(2, 4)
        m, b = rng.randint(1, 5), rng.randint(-18, 11)
        ts = tuple(Attempt("one", j, rng.randint(0, 15), F(rng.randint(0, n), n))
                   for j in range(rng.randint(1, 4)))
        group = Scenario(i, m, b, ts + (rng.choice(ts),))
        scenarios.append(group)
        rows, l, h, size = schedule(n, ts, b)
        leaves += size
        need(l in rows and h in rows)
        low.extend(l)
        high.extend(h)
        mass.extend([F(m, n)] * n)
        z = rights(group)["one"]
        witness(z.low, ts, n)
        witness(z.high, ts, n)
        tally("heterogeneous", int(len({t.amount for t in ts}) > 1))
        tally("tie", int(len({t.amount for t in ts}) < len(ts)))
        tally("scenarios")
    mass = [x / sum(mass) for x in mass]
    s = joint_bounds(scenarios)
    need(s.high_witnessed)
    for rounded in [False, True]:
        p = risk(rng, rounded)
        exact = check_value(low, mass, p), check_value(high, mass, p)
        need(s.values(p) == exact)
        digest.update(str(exact).encode())
    return leaves


def multiple(rng):
    n = rng.randint(2, 4)
    k = rng.randint(2, 3)
    b = rng.randint(-9, 4)
    ts = tuple(Attempt(j % k, j, rng.randint(0, 8), F(rng.randint(1, n-1), n))
               for j in range(rng.randint(k, k+2)))
    s = joint_bounds([Scenario(0, 1, b, ts)])
    outcomes, _, _, leaves = schedule(n, ts, b)
    for rounded in [False, True]:
        p = risk(rng, rounded)
        truth = [check_value(v, [F(1, n)]*n, p) for v in outcomes]
        lo, hi = s.values(p)
        need(lo == min(truth) and hi >= max(truth) and (not s.high_witnessed or hi == max(truth)))
        tally("upper_slack", int(hi > max(truth)))
        digest.update(str((lo, hi)).encode())
    tally("relaxed", int(not s.high_witnessed))
    return leaves


def solve(matrix, dims):
    # Deliberately not the production basis reducer. Forward elimination
    # with partial pivoting, then back-substitution on the augmented system.
    rows = [list(map(F, r)) for r in matrix]
    for i in range(dims):
        j = max(range(i, len(rows)), key=lambda j: abs(rows[j][i]))
        if not rows[j][i]:
            return
        rows[i], rows[j] = rows[j], rows[i]
        for k in range(i+1, len(rows)):
            if rows[k][i]:
                a = rows[k][i] / rows[i][i]
                for j in range(i, dims+1):
                    rows[k][j] -= a * rows[i][j]
    if any(r[-1] for r in rows[dims:]):
        return
    vals = [F()] * dims
    for i in reversed(range(dims)):
        vals[i] = (rows[i][-1]-sum(x*y for x, y in zip(rows[i], vals))) / rows[i][i]
    return vals


def epigraph(a, b, r, equality):
    # Maximize first minus second. Enumerate supporting planes in the
    # dimension extended by the epigraph variable of the SECOND utility.
    # No probability-prefix cuts or assumption on the number of tight planes.
    n = len(a)
    anchors = [[1]*n + [0, 1]]
    for k, v in equality:
        anchors.append([k.get(i, 0) for i in range(n)] + [0, v])
    sides = [[int(i == j) for i in range(n)] + [0, 0] for j in range(n)]
    for t in sorted(set(b)):
        # z >= E[(1-w)b + w(t - (t-b)+/alpha)]
        sides.append([-(1-r.weight)*v - r.weight*(t-max(0, t-v)/r.alpha) for v in b]+[1, 0])
    best = None
    for active in combinations(sides, n+1-len(anchors)):
        sol = solve(anchors+list(active), n+1)
        tally("epigraph_checks")
        if sol is None or any(sum(v*y for v, y in zip(row, sol)) < 0 for row in sides):
            continue
        q, z = sol[:-1], sol[-1]
        need(check_value(b, q, r) == z)
        v = check_value(a, q, r)-z
        if best is None or v > best:
            best = v
    return best


def paired(rng, discrete, partial):
    n = rng.randint(3, 4)
    size = rng.randint(3, 7)
    a = [rng.randint(-10, 17) for _ in range(n)]
    b = [rng.randint(-12, 10) for _ in range(n)]
    # Paired outcomes are generated only for permitted joint scenarios.
    # Atom 0 and 1 may share a gate, differ in response, yet share mass.
    atoms = tuple(Atom(i, a[i], b[i]) for i in range(n))
    gate = {j: 1 for j in rng.sample(range(n), rng.randint(1, n-1))}
    target = F(rng.randint(0, size), size)
    equations = [(gate, target)]
    if n == 4 and len(gate) == 2 and rng.randrange(2):
        m, = rng.sample(sorted(gate), 1)
        other, = rng.sample(sorted(set(range(n))-set(gate)), 1)
        equations.append(({m: 1, other: 1}, F(rng.randint(0, size), size)))
    r = risk(rng, discrete)
    def verify(cover=True, budget=10000, facts=equations):
        return compare(atoms, facts, preference=r, complete_support=cover, budget=budget,
                       size=size if discrete else None)
    if partial:
        mode = rng.randrange(4)
        if mode == 0:
            q = verify(False)
        elif mode == 1:
            q = verify(budget=rng.randrange(3))
        elif mode == 2:
            q = verify(facts=[(gate, target+2)])
        else:
            q = verify(facts=equations + [(gate, target-F(1, size))])
        need(q.bounds is None and q.status == ("unresolved" if mode < 2 else "incompatible"))
        tally(q.status)
        return n
    actual = verify()
    if discrete:
        outer = []
        for ids in product(range(size+1), repeat=n-1):
            if sum(ids) > size:
                continue
            q = [F(k, size) for k in (*ids, size-sum(ids))]
            tally("integer_reference")
            if all(sum(q[j] for j in g) == t for g, t in equations):
                outer.append(check_value(a, q, r) - check_value(b, q, r))
        lo, hi = min(outer), max(outer)
    else:
        hi = epigraph(a, b, r, equations)
        lo = -epigraph(b, a, r, equations)
    need(actual.bounds == (lo, hi) and actual.exhausted)
    for w in [actual.smallest, actual.largest]:
        q = [dict(w.mass).get(i, 0) for i in range(n)]
        need(all(sum(q[j] for j in g) == t for g, t in equations))
        need(w.value == check_value(a, q, r)-check_value(b, q, r))
        need(not discrete or all((v*size).denominator == 1 for v in q))
    tally("common_checks", actual.checks)
    tally("common_evaluations", actual.evaluations)
    digest.update(str(actual.bounds).encode())
    return n


def main(file):
    data = Path(file).read_bytes()
    records = [t.split() for t in data.decode("ascii").splitlines() if t.strip()]
    if records[0][0] == "protocol":
        records.pop(0)
    need(len(records) == len({int(t, 16) for k, t in records}))
    modes = [("multi", multiple), ("continuous", lambda r: paired(r, False, False)),
             ("discrete", lambda r: paired(r, True, False)), ("partial", lambda r: paired(r, False, True))]
    j = 0
    for i, (key, seed) in enumerate(records):
        need(key in ("single", "joint"))
        f = single
        if key == "joint":
            key, f = modes[j % len(modes)]
            j += 1
        tally(key)
        try:
            n = f(random.Random(int(seed, 16)))
            need(n <= 96)
        except BaseException:
            print("failed", i, key, file=sys.stderr)
            raise
        counts["max_outcomes"] = max(counts["max_outcomes"], n)
        tally("outcomes", n)
    print(json.dumps(dict(split=sha256(data).hexdigest(), cases=len(records), counts=counts,
                          answers=digest.hexdigest()), sort_keys=True))


if __name__ == "__main__":
    main(sys.argv[1])
