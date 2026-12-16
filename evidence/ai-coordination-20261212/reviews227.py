"""Independent offline reference for deferred reviews (no game).
Run with a reviews227 executable. Optional lines 'stream <integer>' for a local split.
"""

from collections import Counter
from itertools import product
from pathlib import Path
import json
import random
import subprocess
import sys


def exhaustive():
    # Three further slots, two shallow proof classes, both roles and repeated identities.
    # Charge all four patterns of response/follow-up availability separately.
    options = [(0, 0, 1), (1, 0, 1), (2, 1, 1), (3, 1, 1), (4, 0, 0), (5, 1, 0)]
    offers = [
        (j, i, 7 - i // 3, i % 2, 1, 8 if j % 2 else 9) for i, j in enumerate([0, 1, 1, 2, 4, 2, 3, 5, 6])
    ]
    for tail in product(options, repeat=3):
        raw = [(0, 0, 1), *tail]
        raw.sort(key=lambda t: -t[2])
        for refill in [[], [1], [3], [1, 3]]:
            for first, second in product(range(4), repeat=2):
                proof = {0: first, 1: second, 3: 3}
                paid = [(j, proof[j]) for j in sorted({k for _, k, _ in raw} | set(refill))]
                yield 4, raw, refill, paid, offers, 6


def edges():
    base = [(0, 0, 1), (1, 0, 1), (2, 1, 0)]
    offers = [
        (1, 0, 50, 0, 1, 12),
        (3, 1, 25, 0, 1, 10),
        (2, 2, 10, 0, 0, 9),
        (3, 3, 30, 0, 1, 10),
        (4, 4, 8, 3, 1, 14),
    ]
    for bound in [0, 2, 3, 4, 33, 34]:
        for extra in [[], [(0, 0, 1)], [(0, 1, 1)]]:
            for consumed in [[], [1], [1, 1], [3]]:
                for receipts in [
                    [(0, 3)],
                    [(0, 3), (1, 3)],
                    [(0, 3), (1, 3), (3, 3)],
                    [(0, 3), (1, 3), (0, 3)],
                ]:
                    yield bound, base + extra, consumed, receipts, offers, 9
    # Scored class enters late, late tie, partial components, same proof with different roles,
    # and two early refills drawing on a previously exhausted balance.
    for cap in [1, 3, 5, 6, 8]:
        raw = [(i, 0, 1) for i in range(cap)]
        for prior in [[], [1], [1, 3]]:
            for target in [7, 10, 13, 14]:
                yield cap, raw, prior, [(i, 3) for i in [0] + prior], offers, target


def safeguards():
    # Independent role variations, credible receipts, and no lost ordinary
    # position when a protected choice would also qualify for a new review.
    offers = [(i, i, 12 - i, 1, 1, 13 + i) for i in range(9)]
    for n, key, first, status, prior in product(range(2, 6), range(9), [0, 1], range(4), [0, 1]):
        ordinary = [(i, 0, 1) for i in range(n)]
        extra = [2] if prior else []
        protected = [(n, key, 0), (1, 0, 0)]
        raw = protected + ordinary if first else ordinary + protected
        account = [(i, 3 if i == 0 or i in extra else status) for i in sorted({0, key, *extra})]
        k = n + 2
        # When an answer is already in the comparison, the cutoff includes its score.
        target = max(13 + i for i, _ in account)
        case = (k, raw, extra, account, offers, target)
        ref = (k, ordinary, extra, [(j, 3) for j in [0, *extra]], offers, target)
        independent = [v for v in oracle(ref)[1:] if v != key]
        if independent != list(oracle(case)[1:]):
            raise ValueError("protected scheduling changed")
        yield case


def sample(seed):
    r = random.Random(seed)
    k = r.randint(2, 33)
    keys = r.randint(2, k + 2)
    raw = [(0, 0, 1)]
    for i in range(1, r.randint(2, k)):
        j = r.randrange(keys)
        if r.randrange(6) == 0:
            raw.append(r.choice(raw))
        else:
            raw.append((i, j, int(r.randrange(5) != 0)))
    raw.sort(key=lambda x: -x[2])
    probed = {t[1] for t in raw}
    refill = [r.randrange(keys + 3) for _ in range(r.randint(0, 5))]
    omit, duplicate, conflict, more = [r.randrange(43) == 0 for _ in range(4)]
    seen = sorted(probed | set(refill))
    receipts = [(j, 3 if r.random() < 0.69 else r.randrange(4)) for j in seen]
    if omit:
        receipts.pop(r.randrange(len(receipts)))
    if receipts and duplicate:
        receipts.append(r.choice(receipts))
    if conflict:
        raw.append((0, 1, 1))
    if more:
        receipts.append((keys + 11, 3))
    r.shuffle(receipts)

    def capability():
        return r.randrange(3) != 0, r.randint(-6, 8)

    full = [capability() for _ in range(keys + 9)]
    offers = []
    for i in range(r.randint(0, 120)):
        j = r.randrange(keys + 9)
        valid, v = full[j]
        offers.append((j, i, r.randint(-4, 5), r.randint(0, 6), int(valid), v))
    return k, raw, refill, receipts, offers, r.randrange(-5, 6)


def authorized(case, variant="certified"):
    bound, raw, refill, paid, offers, incumbent = case
    original = {}
    for identity, key, ordinary in raw:
        if identity in original and original[identity][0] != key:
            return 0
        original[identity] = (key, ordinary or original.get(identity, (None, 0))[1])
    masks = dict(paid)
    requested = {x for x, _ in original.values()}
    if (
        bound < 1
        or bound > 33
        or len(original) > bound
        or len(paid) > bound
        or len(paid) != len(masks)
        or not requested.union(refill) <= masks.keys()
    ):
        return 0
    rows = [(k, o) for _, k, o in raw] if variant in ("occurrence", "segments") else list(original.values())
    regular = Counter(k for k, o in rows if o)
    # In the absence of state sharing, compare demand minus the cost of every
    # distinct regular/backfill class on a separate, protection-free account.
    mandatory = set(regular) | set(refill) | (masks.keys() - requested)
    if variant in ("segments", "segments_id"):
        q = []
        for bit in (0, 1, 2):

            def cost(k):
                return int(bit == 0 or masks[k] & bit != 0)

            q.append(sum(cost(k) * v for k, v in regular.items()) - sum(cost(k) for k in mandatory))
        return max(0, min(q))
    bill = masks.keys() - requested if variant in ("occurrence", "flat") else mandatory - regular.keys()
    remaining = sum(count - 1 for k, count in regular.items() if masks[k] == 3) - len(bill)
    return max(0, remaining)


def oracle(case, variant="certified"):
    # Full history sorted off line. No bounded list, in-place insertion, or
    # scanning until the first invalid candidate. Preserve input order on ties.
    n = authorized(case, variant)
    _, raw, refill, receipts, offers, score = case
    paid = set(dict(receipts))
    # Remove only ordinary answers before ranking. A pure safeguard must
    # leave the regular selection identical. Filter such hits *after* the cut.
    guards = {k for _, k, o in raw if not o} - {k for _, k, o in raw if o} - set(refill)
    discarded = paid - guards if variant in ("certified", "segments", "segments_id") else paid.copy()
    selected = []
    trials = []
    winner = -1
    for key, identity, _, _, valid, value in sorted(offers, key=lambda r: (-r[2], r[3])):
        if key not in discarded:
            discarded.add(key)
            selected.append((key, identity, valid, value))
    for key, identity, valid, value in selected[:n]:
        if key not in paid:
            trials.append(identity)
            if valid and value > score:
                score, winner = value, identity
    return (winner, *trials)


def wire(case):
    k, r, b, d, h, i = case
    nums = [k, len(r), len(b), len(d), len(h), i]
    for s in h + r:
        nums.extend(s)
    nums.extend(b)
    for key, m in d:
        nums.extend((key, int(m == 3)))
    return " ".join(map(str, nums)) + "\n"


def verify(exe, cases, compare=False):
    rows = list(cases)
    data = "".join(map(wire, rows)).encode()
    proc = subprocess.run([exe], input=data, capture_output=True, timeout=90)
    if proc.returncode:
        raise ValueError(("runner", proc.returncode, proc.stderr[-80:]))
    actual = [tuple(map(int, s.split())) for s in proc.stdout.splitlines()]
    if len(rows) != len(actual):
        raise ValueError("length")
    totals = Counter()
    for i, (x, y) in enumerate(zip(rows, actual)):
        expect = oracle(x)
        if y != expect:
            raise ValueError(("history", i, len(y), len(expect)))
        totals["tried"] += len(y) - 1
        totals["changed"] += y[0] >= 0
        if compare:
            for alt in ("occurrence", "flat", "segments", "segments_id", "skip_guard"):
                other = oracle(x, alt)
                totals[alt + "_tried"] += len(other) - 1
                totals[alt + "_longer"] += len(other) > len(y)
                totals[alt + "_shorter"] += len(other) < len(y)
                totals[alt + "_different"] += y[0] != other[0]
    return dict(cases=len(rows), **totals)


def main():
    exe = Path(sys.argv[1]).resolve()
    if len(sys.argv) > 2:
        keys = [
            int(row.split()[1])
            for row in Path(sys.argv[2]).read_text("utf8").splitlines()
            if row.startswith("stream ")
        ]
        if len(set(keys)) != len(keys) or not keys:
            raise ValueError("nonunique split")
        groups = [("local", (sample(seed) for seed in keys))]
    else:
        groups = [
            ("small", exhaustive()),
            ("guard", safeguards()),
            ("invalid_and_ties", edges()),
            ("public", (sample(i) for i in range(2048))),
        ]
    print(json.dumps({name: verify(exe, seq, True) for name, seq in groups}, sort_keys=True))


if __name__ == "__main__":
    main()
