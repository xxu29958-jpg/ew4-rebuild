"""Small exact checks. All laws are declared before the receipt."""
from collections import Counter
from fractions import Fraction as Q
from itertools import combinations, product
from math import isclose, log
from pathlib import Path
from random import Random
import json
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from strategy_lab.identification import contrast, return_band


def fixed():
    pair = lambda x: (x, 1-x)
    law = tuple(map(pair, (Q(4, 5), Q(1, 2), Q(1, 5))))
    probe = [(law, pair(Q(1, 2)))]
    determined = contrast([p for p, _ in law], probe, budget=3)
    assert determined.status == "identified" and determined.low == Q(1, 2)
    flip = contrast([1, -1, 1], probe, budget=3)
    assert (flip.low, flip.high) == (-1, 1) and flip.status == "ambiguous"
    assert flip.largest == (Q(1, 2), 0, Q(1, 2)) and flip.smallest == (0, 1, 0)
    assert contrast([2, 1, 3], probe, budget=3).status == "strict preference"
    assert contrast([1, -1, 1], probe, budget=2).status == "unresolved"
    assert contrast([1, -1, 1], [(law, (1, 0))], budget=3).status == "incompatible"
    assert contrast([1, -1, 1], probe + [(law, pair(Q(3, 5)))], budget=3).status == "incompatible"
    # Two informative probes together identify a unique mixture.
    other = (((1, 0), (0, 1), (0, 1)), pair(Q(1, 4)))
    assert contrast([1, -1, 1], probe+[other], budget=1).low == 0
    assert contrast([1, -1], [], budget=0).low == -1
    for bad in ([[(law, (1, 1))]], [[(law, (.5, .5))]], [[(law[:2], (1, 0))]]):
        try:
            contrast([1, -1, 1], bad[0], budget=3)
            raise AssertionError("invalid")
        except ValueError:
            pass
    atom = [(0, Q(1, 10)), (10, Q(9, 10))]
    lo, hi = return_band(atom, 0, 10, epsilon=Q(1, 1000000), alpha=Q(1, 10), weight=Q(1, 2))
    assert lo == Q(9, 2)-Q(5, 1000000) and hi == Q(9, 2)+Q(55, 1000000)
    # Knowledge of a hidden type is unavailable; 3/4 beats a blind guess.
    for difference in ([1, -3], [-3, 1]):
        assert contrast(difference, [(((1, 0), (0, 1)), pair(Q(1, 2)))], budget=1).high == -1


def latent(seeds, executable):
    # Enumerate whole latent paths, including the type AFTER the last
    # observation, in integer mass units. Transition denominators are 12.
    cases, sent = [], []
    stats = Counter()
    for key in seeds:
        rng = Random(key)
        n = rng.randint(2, 6)
        regime = rng.randrange(3)
        seq = []
        for t in range(n):
            before = regime
            if t and rng.randrange(3) == 0:
                regime = rng.randrange(3)
                stats["switches"] += regime != before
            p = [rng.randrange(11) for _ in range(3)]
            if not rng.randrange(8):
                p = [10]*3
                stats["silent"] += 1
            signal = int(rng.randrange(10) >= p[regime])
            if t == n-1 and rng.randrange(12) == 0:
                p, signal = [0]*3, 0
            seq.append((*p, signal))
        cases.append(seq)
        sent.append(str(n))
        sent.extend(" ".join(map(str, event)) for event in seq)
    if not cases:
        raise ValueError("empty")
    proc = subprocess.run([str(executable), "--trace"], text=True, input="\n".join(sent)+"\n",
                          capture_output=True, check=True)
    rows = iter(proc.stdout.splitlines())
    for seq in cases:
        stats["roots"] += 1
        prefix = 9
        prior = [3]*3
        for t, event in enumerate(seq, 1):
            fields = next(rows).split()
            expected = sum(p*w for p, w in zip(event[:3], prior))
            for raw, amount in zip(fields, (expected, 10*prefix-expected)):
                assert isclose(float(raw), log(amount/(10*prefix)) if amount else -float("inf"), abs_tol=1e-11)
            mass = [0]*3
            best_path = 0
            for path in product(range(3), repeat=t+1):
                likelihood = 1
                for i in range(t):
                    q = seq[i][path[i]]
                    likelihood *= 10-q if seq[i][3] else q
                if not likelihood:
                    continue
                same = sum(path[i] == path[i+1] for i in range(t))
                path_mass = likelihood * ((12**t if same == t else 0) + 10**same + 4**t)
                mass[path[-1]] += path_mass
                best_path = max(best_path, path_mass)
            prefix = sum(mass)
            if not prefix:
                assert fields[2:] == ["stop"] and t == len(seq)
                stats["unsupported"] += 1
                break
            prior = mass
            exact = -log(prefix/(9*120**t))
            assert isclose(float(fields[2]), exact, abs_tol=1e-11)
            assert float(fields[2]) <= -log(best_path/(9*120**t)) + 1e-11
            assert all(isclose(float(z), w/prefix, abs_tol=1e-11) for z, w in zip(fields[3:], mass, strict=True))
            stats["applied"] += 1
            stats["paths"] += 3**(t+1)
    assert next(rows, None) is None
    return stats


def decisions(seeds):
    stats = Counter()
    for key in seeds:
        rng = Random(key)
        n = rng.randrange(2, 7)
        signal = [Q(rng.randrange(9), 8) for i in range(n)]
        target = Q(rng.randrange(9), 8)
        cost = [rng.randint(-12, 12) for i in range(n)]
        probe = [(tuple((p, 1-p) for p in signal), (target, 1-target))]
        # Intersect the requested vertical line with all segments.
        values = [Q(v) for p, v in zip(signal, cost) if p == target]
        for i, j in combinations(range(n), 2):
            a, b = signal[i], signal[j]
            if min(a, b) < target < max(a, b):
                values.append(cost[i]+(cost[j]-cost[i])*(target-a)/(b-a))
        out = contrast(cost, probe, budget=96)
        stats["roots"] += 1
        stats[out.status] += 1
        assert out.closed and bool(values) == bool(out.smallest)
        if values:
            assert (out.low, out.high) == (min(values), max(values))
            for w, d in ((out.smallest, out.low), (out.largest, out.high)):
                assert sum(w) == 1 and min(w) >= 0
                assert sum(x*y for x, y in zip(signal, w)) == target
                assert sum(x*y for x, y in zip(cost, w)) == d
            stats["flip"] += out.low < 0 < out.high
        # Independent reference by enumerating all admissible integer-ticket
        # return laws, including atoms at the two originally absent endpoints.
        a, b = sorted([rng.randrange(7), rng.randrange(7)])
        radius, k, tail = rng.randrange(7), rng.randint(1, 6), Q(rng.randrange(5), 4)
        p = [(1, Q(a, 6)), (2, Q(b-a, 6)), (3, Q(6-b, 6))]
        bounds = return_band(p, 0, 4, epsilon=Q(radius, 6), alpha=Q(k, 6), weight=tail)
        scores = []
        for cuts in combinations(range(10), 4):
            c = tuple(x-i for i, x in enumerate(cuts))
            if max(abs(u-v) for u, v in zip(c, (0, a, b, 6))) > radius:
                continue
            tickets = [sum(x <= i for x in c) for i in range(6)]
            scores.append((1-tail)*Q(sum(tickets), 6)+tail*Q(sum(tickets[:k]), k))
        stats["laws"] += len(scores)
        assert bounds == (min(scores), max(scores))
    return stats


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    fixed()
    if len(sys.argv) == 2 and sys.argv[1] != "--decision":
        result = latent(range(40), sys.argv[1]) + decisions(range(40))
    elif len(sys.argv) == 3 and sys.argv[1] == "--latent":
        result = latent(map(int, sys.stdin), sys.argv[2])
    elif sys.argv[1:] == ["--decision"]:
        result = decisions(map(int, sys.stdin))
    else:
        raise SystemExit(2)
    print(json.dumps(result, sort_keys=True))
