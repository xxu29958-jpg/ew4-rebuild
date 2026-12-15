"""Independent checks of aggregate-restricted bounds and the five-price relaxation.
Input row: mode n a b lower[0:n] upper[0:n], plus a witness only for mode 3.
Modes: 0 no sum, 1 interval, 2 truncated mean, 3 interval + feasible point.
Use short intervals for modes 0..2. These enumerate the entire box.
"""
from collections import Counter
from fractions import Fraction
from itertools import combinations, product
import hashlib
import json
from pathlib import Path
import subprocess
import sys


def trunc(x, n):
    return x // n if x >= 0 else -((-x) // n)


def tail(x):
    ordered = sorted(x)
    # Four equal cells per observation. Keep n cells from the bottom.
    return sum(ordered[j // 4] for j in range(len(x)))


def brute(lo, hi, t, a, b):
    n = len(lo)
    least, most = None, None
    eligible = tried = 0
    for v in product(*(range(x, y + 1) for x, y in zip(lo, hi))):
        tried += 1
        s = sum(v)
        if (t == 1 and not a <= s <= b) or (t == 2 and trunc(s, n) != a):
            continue
        eligible += 1
        w = tail(v)
        if least is None:
            least = most = (s, w)
        else:
            least = min(least[0], s), min(least[1], w)
            most = max(most[0], s), max(most[1], w)
    return least, most, tried, eligible


def sweep(lo, hi, total):
    changes = Counter(lo)
    changes.subtract(hi)
    left, count, value = min(lo), 0, sum(lo)
    for right, step in sorted(changes.items()):
        next_value = value + count * (right - left)
        if value == total or next_value >= total:
            level, remainder = (left, 0) if value == total else (
                left + (total - value) // count, (total - value) % count)
            out = []
            for a, b in zip(lo, hi):
                extra = int(remainder > 0 and a <= level < b)
                out.append(min(b, max(a, level)) + extra)
                remainder -= extra
            assert remainder == 0 and sum(out) == total and all(a <= x <= b for x, a, b in zip(out, lo, hi))
            return tail(out)
        left, count, value = right, count + step, next_value
    raise ValueError("missing feasible upper")


def cost(lo, hi, full, p, r, drop):
    low, high = sum(lo[i] for i in full), sum(hi[i] for i in full)
    return max(4 * low + r * lo[p],
               (4 - r) * low + r * (high + hi[p] - drop),
               4 * (high - drop) + r * hi[p])


def exact(lo, hi, drop):
    n = len(lo)
    k, r = divmod(n, 4)
    values = [cost(lo, hi, full, p, r, drop) for full in combinations(range(n), k)
              for p in (range(n) if r else (0,)) if not r or p not in full]
    assert 1 <= len(values) <= 42
    return min(values), len(values)


def dual(lo, hi, drop):
    n = len(lo)
    k, r = divmod(n, 4)
    cache = {}

    def support(price):
        if price in cache:
            return cache[price]
        num, den = price.numerator, price.denominator
        coeff = [(4 * den - num) * x + num * y for x, y in zip(lo, hi)]
        ranked = sorted(range(n), key=lambda i: coeff[i])
        full, p = ranked[:k], 0
        if r:
            edge = min(r * den, num)
            edge_cost = [(r * den - edge) * x + edge * y for x, y in zip(lo, hi)]
            swap = {i: coeff[ranked[k]] - coeff[i] for i in full}
            p = min(range(n), key=lambda i: edge_cost[i] + swap.get(i, 0))
            if p in full:
                full = [i for i in ranked[:k + 1] if i != p]
        low, high = sum(lo[i] for i in full), sum(hi[i] for i in full)
        alpha = 4 * low + r * (lo[p] if num <= r * den else hi[p])
        slope = high - low - drop + (hi[p] - lo[p] if num <= r * den else 0)
        numerator = alpha * den + slope * num
        bound = -((-numerator) // den)
        feasible = cost(lo, hi, full, p, r, drop)
        assert bound <= feasible
        cache[price] = alpha, slope, bound, feasible
        return cache[price]

    # Integer ablations and a bounded rational cutting-plane comparison.
    for price in range(5):
        support(Fraction(price))
    simple = max(cache[0][2], cache[4][2])
    grid = max(v[2] for v in cache.values())
    left, right = Fraction(0), Fraction(4)
    for _ in range(91):
        a, b = support(left)[:2]
        c, d = support(right)[:2]
        if b <= 0 or d >= 0:
            break
        new = Fraction(c - a, b - d)
        if not left < new < right:
            break
        _, slope, _, _ = support(new)
        if not slope:
            break
        if slope > 0:
            left = new
        else:
            right = new
    bound, witness = max(v[2] for v in cache.values()), min(v[3] for v in cache.values())
    assert simple <= grid <= bound <= witness and len(cache) <= 96
    return simple, grid, bound, witness, len(cache)


def check(exe, path, *, few_unknowns=True):
    raw = path.read_bytes()
    tests = [tuple(map(int, line.split())) for line in raw.splitlines()]
    jobs = [" ".join(map(str, (1 if t == 3 else t, n, a, b, *x[:2*n]))) for t, n, a, b, *x in tests]
    result = subprocess.run([exe], input=("\n".join(jobs) + "\n").encode(), capture_output=True, check=True)
    counts = Counter()
    for row, answer in zip(tests, result.stdout.splitlines(), strict=True):
        t, n, a, b, *vals = row
        lo, hi, witness = vals[:n], vals[n:2*n], vals[2*n:]
        if t == 3:
            assert len(witness) == n and sum(witness) == a == b
            assert all(l <= v <= h for l, v, h in zip(lo, witness, hi))
            counts["wide_witnesses"] += 1
            least = most = None
        else:
            assert not witness
            least, most, total, eligible = brute(lo, hi, t, a, b)
            counts["cartesian"] += total
            counts["eligible"] += eligible
            if least is None:
                assert answer == b"-"
                counts["infeasible"] += 1
                continue
            a, b = least[0], most[0]
            counts["enumerated"] += 1
        m0, w0, m1, w1, sharp, *scores = map(int, answer.split())
        counts["feasible"] += 1
        assert (m0, m1) == (trunc(a, n), trunc(b, n))
        upper = sweep(lo, hi, b)
        assert w1 == trunc(upper, n) and (most is None or most == (b, upper))
        drop = sum(hi) - a
        simple, grid, rational, high, touches = dual(lo, hi, drop)
        if least is not None:
            assert simple <= grid <= rational <= least[1] <= high
        if n <= 8:
            best, count = exact(lo, hi, drop)
            counts["placements"] += count
            counts["small_exact"] += 1
            assert sharp and w0 == trunc(best, n) and (least is None or best == least[1])
            assert rational <= best <= high
        else:
            counts["larger"] += 1
            counts["larger_dual_evaluations"] += touches
            counts["larger_max_evaluations"] = max(counts["larger_max_evaluations"], touches)
            counts["output_tighter_than_corners"] += w0 > trunc(simple, n)
            counts["rational_tighter_than_grid"] += trunc(rational, n) > w0
            counts["rational_closed"] += trunc(rational, n) == trunc(high, n)
            if few_unknowns and sum(x != y for x, y in zip(lo, hi)) <= 4:
                assert sharp and w0 >= trunc(grid, n)
                counts["few_exact"] += 1
                counts["few_stricter"] += w0 > trunc(grid, n)
            else:
                assert w0 == trunc(grid, n)
        if least is not None:
            assert w0 <= trunc(least[1], n)
            if sharp:
                assert w0 == trunc(least[1], n)
        else:
            assert w0 <= trunc(tail(witness), n) <= w1
        assert len(scores) == 10
        for i, value in enumerate(scores):
            weight = i // 2
            m, w = (m0, w0) if i % 2 == 0 else (m1, w1)
            v = (4 - weight) * m + weight * w
            assert value == ((abs(v) + 2) // 4) * (1 if v >= 0 else -1)
            counts["rounded_endpoints"] += 1
    return dict(n=len(tests), input_sha256=hashlib.sha256(raw).hexdigest(),
                output_sha256=hashlib.sha256(result.stdout).hexdigest(), counts=counts)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("retain validation checks")
    print(json.dumps(check(*map(Path, sys.argv[1:])), indent=2, sort_keys=True))
