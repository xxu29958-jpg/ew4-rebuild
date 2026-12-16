"""Direct three-offer solution under the same fixed 96-node budget.
Only the underlying demand generator and integer scoring convention are shared
with depot215. Prices are checked against an independent whole-state calculation.
"""

from collections import Counter
from pathlib import Path
import hashlib
import json
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from depot215 import environment, score


def evaluate(seed, day, candidate):
    # Three offers have distinct deposits. The depot delays can coincide,
    # the spending balance and the recovery plan remain private.
    zones = environment(seed, day)
    cash = 2 - candidate
    stock = [x[0] for x in zones]
    stock[(seed + candidate) % 4] += candidate + 1
    available = [i for i, z in enumerate(zones) if not z[4]]
    fees = {(i, stock[i], zones[i]) for i in available}

    def value(state):
        money, qty = state
        total = 3 * money
        for units, (_, want, _, penalty, _, _) in zip(qty, zones, strict=True):
            total += 9 * min(units, want)
            total -= penalty * max(want - units, 0) + 2 * max(units - want, 0)
        return total

    def worst(state):
        responses = []
        for i in available:
            money, qty = state
            p = qty.copy()
            _, want, shortage, _, _, insured = zones[i]
            p[i] = max(0, p[i] - shortage)
            if insured and p[i] < want and money > 0:
                p[i] += 1
                money -= 1
            responses.append((money, p))
        j = min(range(len(responses)), key=lambda t: value(responses[t]))
        return available[j], responses[j]

    start = value((cash, stock))
    place, after = worst((cash, stock))
    money, items = after
    repair = items.copy()
    if money and repair[place] < zones[place][1]:
        repair[place] += 1
        money -= 1
    for origin in available:
        if repair[place] < zones[place][1] and repair[origin] > zones[origin][1]:
            repair[origin] -= 1
            repair[place] += 1
            break
    retained = max([after, (money, repair)], key=value)
    rival = worst(retained)[1]
    prefix = min(start, value(retained))
    payoff = prefix - max(value(retained) - value(rival), 0) // 2
    return start, prefix, payoff, fees


def compare(seed, early, world):
    def get(day, i):
        if (day, i) not in world:
            world[day, i] = evaluate(seed, day, i)
        return world[day, i]

    initial = []
    stage = []
    quoted = savings = 0
    for i in range(3):
        initial.append(get(0, i)[0])
        stage.append(score([get(d, i)[1] for d in (0, 1)]))

    def order(keys, results):
        return sorted(keys, key=lambda i: (-results[i][-1], -initial[i], i))

    ranked = order(range(3), stage)
    for d in (0, 1):
        paid = set()
        for i in range(3):
            operations = get(d, i)[3]
            quoted += 2 + len(operations)
            if early:
                savings += len(operations & paid)
            paid.update(x for x in operations if not x[2][-1])
    # Both mandatory observations always fit here. No savings are
    # available for changing the second cutoff.
    assert quoted <= 96
    width = 2 + int(96 - quoted >= 69 and stage[ranked[1]][-1] - stage[ranked[2]][-1] <= 20)
    chosen = sorted(ranked[:width])
    fees = quoted - savings
    observations = []
    stopped = False
    for d in range(64):
        if d >= 2 and 96 - fees < 9 * width:
            break
        entries = set()
        cost = 0
        current = []
        for i in chosen:
            _, _, return_, requests = get(d, i)
            if d >= 2:
                cost += 2 + len(requests - entries)
                entries.update(x for x in requests if not x[2][-1])
            cost += len(requests)
            current.append(return_)
        if fees + cost > 96:
            fees = 96
            stopped = True
            break
        observations.append(current)
        fees += cost
    scores = stage.copy()
    for j, i in enumerate(chosen):
        scores[i] = score([day[j] for day in observations])
    winner = order(chosen, scores)[0]
    record = [seed, int(early), fees, savings, quoted - 3 - savings, width, len(observations), winner]
    for i, values in enumerate(scores):
        record.extend([initial[i], *values, 3 if i in chosen else 2])
    for day in observations:
        record.extend(day)
    return record, stopped, chosen


def test(exe, seeds, show=False):
    assert len(set(seeds)) == len(seeds) > 0 and all(0 <= i < 2**32 for i in seeds)
    data = "".join(str(i) + "\n" for i in seeds).encode()
    rows = subprocess.run([exe, "--admission"], input=data, capture_output=True, timeout=150, check=True)
    records = iter(rows.stdout.splitlines())
    c = Counter()
    for seed in seeds:
        paired = []
        world = {}
        for early in (0, 1):
            result, cut, chosen = compare(seed, early, world)
            got = list(map(int, next(records).split()))
            if result != got:
                raise AssertionError((seed, early, result, got))
            assert 0 <= result[2] <= 96 and result[6] >= 2
            c["nodes" + str(early)] += result[2]
            c["cuts" + str(early)] += cut
            c["rounds" + str(early)] += result[6]
            c["returned"] += result[3]
            paired.append((got, chosen))
        (a, i0), (b, i1) = paired
        assert i0 == i1 and a[4] - b[4] == b[3] and a[23:] == b[23 : len(a)] and a[6] <= b[6]
        c["groups"] += 1
        c["three"] += a[5] == 3
        c["more"] += b[6] > a[6]
        c["changed"] += a[7] != b[7]
        if a[7] == b[7]:
            continue
        assert a[6] < b[6]
        rewards = {i: score([evaluate(seed, d, i)[2] for d in range(64, 192)])[-1] for i in (a[7], b[7])}
        gap = rewards[b[7]] - rewards[a[7]]
        if show:
            print("chosen", seed, a[7], b[7], a[6], b[6], gap, file=sys.stderr)
        c["gain" if gap > 0 else "loss" if gap < 0 else "flat"] += 1
        c["net"] += gap
        c["best"] = max(gap, c["best"])
        c["worst"] = min(gap, c["worst"])
    assert next(records, None) is None
    return dict(digest=hashlib.sha256(data).hexdigest(), summary=dict(c))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    print(
        json.dumps(
            test(Path(sys.argv[1]).resolve(), list(map(int, sys.stdin)), len(sys.argv) > 2), sort_keys=True
        )
    )
