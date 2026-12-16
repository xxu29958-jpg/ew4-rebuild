"""Independent oracle for the paid, first-failure stop, using labelled permutations."""

from collections import Counter, defaultdict
from fractions import Fraction as Q
from itertools import permutations
from pathlib import Path
import sys
import random
import math

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.stopping import Bill, PaidOrder, safe_weights, WorldSet


def pay(seq, fees, credit, gate, maximum):
    complete = []
    memo = set()
    for x in seq:
        if len(complete) >= maximum:
            return tuple(complete), "limit", 0
        if credit < gate:
            return tuple(complete), "gate", 0
        fee, slack, tokens = fees[x]
        for unit in tokens:
            if unit not in memo:
                fee += 1
            memo.add(unit)
        if credit - fee < slack:
            return tuple(complete), "failed", max(0, min(credit, fee))
        credit -= fee
        complete.append(x)
    return tuple(complete), ("limit" if len(complete) == maximum else "gate" if credit < gate else "open"), 0


def law(xs, order):
    cnt = Counter(tuple(sorted(x, key=order.index)) for x in xs)
    total = sum(cnt.values())
    return {k: Q(count, total) for k, count in cnt.items()}


def tail(v):
    a = sorted(v * 4)
    return Q(sum(a[: len(v)]), len(v))


def compare(seed, large=False):
    g = random.Random(seed)
    n = g.randint(2, 7 if large else 6)
    gate = g.choice([0, 1, 8, 9, 13, 18, 19, 25, 29, 45])
    credit = g.randint(51, 96)
    limit = g.randint(1, n) if g.randrange(4) == 0 else n
    fees = []
    old = []
    vectors = []
    for i in range(n):
        price = g.choice(
            [1, 9, 10, 11, 15, 16, 24, 32, 40, 48, 95, 96, 97] if seed % 2 else [1, 1, 2, 3, 4, 5, 9, 10, 11]
        )
        if gate and seed % 5 == 1 and i % 2 == 0:
            price = 0
        probe = int(g.random() < 0.3)
        cost = g.randint(0, 4) if seed % 3 else 0
        labels = frozenset(g.sample(range(6), cost))
        fees.append((price, probe, labels))
        extra = g.choice([0, 1, 5, 14, 20, 38])
        old.append(
            (
                price + extra,
                max(g.randrange(2), int(extra == 0 and probe)),
                labels | frozenset(g.sample(range(6), g.randint(0, 2) if seed % 3 else 0)),
            )
        )
        vectors.append((g.choice([-5, -4, -3, 0, 7, 7, 9, 100]), g.choice([-5, -1, 0, 3, 8, 9, 10, 20])))
    zero = int(seed % 7 == 0)
    if zero:
        old = list(fees)
    assert all(u <= w and u + v <= w + z and h <= j for (u, v, h), (w, z, j) in zip(fees, old))
    # A bound covers all unseen draws here, even those too expensive to enter.
    high = max(z[0] + len(z[2]) for z in old)
    reserve = max(z[0] + len(z[2]) + z[1] for z in old) - high
    sure = limit if high == 0 else min(limit, max(0, 1 + (credit - max(gate, high + reserve)) // high))
    target = g.randint(1, sure) if sure else 0
    bag = defaultdict(list)
    for perm in permutations(range(n)):
        seq, reason, wasted = pay(perm, fees, credit, gate, limit)
        prior = pay(perm, old, credit, gate, limit)[0]
        assert prior == seq[: len(prior)]
        bag[tuple(sorted(seq)), reason, wasted].append((seq, prior))
    counts = Counter(groups=1, permutations=math.factorial(n))
    for (key, reason, wasted), orders in bag.items():
        if not key:
            counts["empty"] += 1
            continue
        x = orders[0][0]
        k = g.randint(1, len(x))
        p = PaidOrder(
            WorldSet("case", "actor", seed, x),
            credit,
            gate,
            limit,
            tuple(Bill(*fees[i]) for i in x),
            reason,
            wasted,
        )
        counts["bags"] += 1
        counts[reason] += 1
        counts["shared"] += len(set().union(*(fees[i][2] for i in key))) < sum(len(fees[i][2]) for i in key)
        counts["probe"] += any(fees[i][1] for i in key)
        counts["zero_private"] += any(fees[i][0] == 0 for i in key)
        pair_counts = Counter(orders)
        assert p.order_count == len(pair_counts) and len(set(pair_counts.values())) == 1
        prior_prices = tuple((i, Bill(*old[i])) for i in x)
        tickets = (
            range(p.order_count)
            if p.order_count <= 36 or seed % 31 == 0
            else (0, p.order_count // 2, p.order_count - 1)
        )
        drawn = set(p.paired_order(i, prior_prices) for i in tickets)
        assert len(drawn) == len(tickets) and drawn <= pair_counts.keys()
        counts["checked_tickets"] += len(drawn)
        counts["nonuniform"] += len(set(p.first_weights())) > 1
        counts["forced"] += Q() in p.first_weights()
        # Price the actual order for the predictable estimator.
        if sure:
            assert p.guaranteed(Bill(high, reserve)) == sure
            memo = set()
            debits = []
            for i in x:
                priv, _, tokens = fees[i]
                debits.append(priv + len(tokens - memo))
                memo.update(tokens)
            weights = safe_weights(credit, gate, limit, debits, Bill(high, reserve))
            assert sum(weights) == 1 and sum(w * w for w in weights) <= Q(1, sure)
            assert all(b <= a for a, b in zip(weights, weights[1:]))
        got = p.earlier([(i, Bill(*old[i])) for i in reversed(x)])
        want = law([prev for _, prev in orders], x)
        if got != want:
            raise ValueError(("old", key, got, want, orders[:1], fees, old, gate, credit))
        counts["changed_stops"] += len(want) > 1
        subset_mass = law([v[:k] for v, _ in orders], x)
        assert p.prefix(k) == subset_mass
        first = Counter(v[0] for v, _ in orders)
        assert p.first_weights() == tuple(Q(first[i], len(orders)) for i in x)
        assert set(p.eligible) == {x.index(s[-1]) for s, _ in orders}
        for col in (0, 1):
            E = p.exposure([(i, Q(vectors[i][col], col + 1)) for i in reversed(x)], k)
            assert E.mean == sum(
                Q(vectors[i][col], col + 1) * w / k for ids, w in subset_mass.items() for i in ids
            )
            assert E.lower_quarter == sum(
                tail([Q(vectors[i][col], col + 1) for i in ids]) * w for ids, w in subset_mass.items()
            )
        counts["joint_subsets"] += len(subset_mass) + len(want)
        if not sure:
            continue

        # Compare two estimators of the SAME pre-guaranteed, joint kernel.
        # Never move a nonlinear decision outside the subset expectation.
        def kernel(ids):
            return max(tail([vectors[i][c] for i in ids]) for c in (0, 1))

        def estimate(view):
            return sum(
                m * kernel(indices) for indices, m in view.prefix(target, ceiling=Bill(high, reserve)).items()
            )

        reference = sum(m * kernel(indices) for indices, m in law([s[:target] for s, _ in orders], x).items())
        updated = estimate(p)
        assert reference == updated
        moments = [Q(), Q()]
        previous = {}
        for seq, prior in orders:
            previous.setdefault(tuple(sorted(prior, key=x.index)), seq)
        for ids, m in got.items():
            actual = previous[ids]
            done, why, waste = pay(actual, old, credit, gate, limit)
            assert set(done) == set(ids)
            # If both saw the entire bag and the newer procedure failed
            # next, this truncated record still ends at a failure.
            if why == "open":
                why = "failed"
            before = PaidOrder(
                WorldSet("case", "actor", seed, done),
                credit,
                gate,
                limit,
                tuple(Bill(*old[i]) for i in done),
                why,
                waste,
            )
            value = estimate(before)
            moments[0] += m * value
            moments[1] += m * value**2
        assert moments[0] == updated and moments[1] >= updated**2
        counts["paired_precision"] += 1
        counts["strict_variance"] += moments[1] > updated**2
    return counts


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("requires assertions")
    c = Counter()
    for line in sys.stdin:
        c.update(compare(int(line)))
    print(dict(c), flush=True)
