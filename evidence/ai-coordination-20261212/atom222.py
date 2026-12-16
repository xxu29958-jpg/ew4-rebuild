"""Exhaustive stopped suffixes and an optional local blind stream.

Usage: python -I -B -S atom222.py [--private]
The private integer seed is read only from standard input. No keys emitted.
"""

from collections import Counter
from functools import cache
from hashlib import sha256
from itertools import product
import json
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.stopping import Bill, ordered_bill


@cache
def atom(c):
    if c == "P":
        return Bill(1)
    if c == "G":
        return Bill(0, 1)
    if c == "Z":
        return Bill(0)
    return Bill(0, 0, frozenset({c}))


def audit(words, seen=frozenset()):
    """Use the reusable summary, including at every whole-item boundary."""
    bills = []
    facts = seen
    for word in words:
        step, facts = ordered_bill(tuple(map(atom, word)), seen=facts)
        bills.append(step)
    ref = ordered_bill(tuple(map(atom, "".join(words))), seen=seen)
    assert (ordered_bill(tuple(bills))[0], facts) == ref
    return ref


def play(words, r, mode="split", seen=frozenset()):
    """Independent online oracle. Ranges from no reserve to too much.

    A fresh item starts PG. Z always free. Keys paid at first use only.
    The evaluator never receives unobserved future operations or prices.
    """
    facts = set(seen)
    start = r

    def done(ok):
        return ok, start - r, frozenset(facts)

    if mode != "full" and r < len(words) + 1:
        return done(False)
    for i, word in enumerate(words):
        q = len(words) - i - 1
        if mode == "single" and r < q + 2:
            return done(False)
        reserve = q + int(q > 0)
        if mode in ("single", "unchecked"):
            reserve = q
        if mode == "full":
            reserve = 0
        guard = 0 if mode == "split" else reserve
        for c in word:
            if c == "G":
                if r <= guard:
                    return done(False)
            elif c == "P" or (c != "Z" and c not in facts):
                if r <= reserve:
                    return done(False)
                r -= 1
                if c != "P":
                    facts.add(c)
    return done(True)


def compare(stats, words, price, facts, r, seen=frozenset()):
    full = play(words, r, "full", seen)
    split = play(words, r, "split", seen)
    single = play(words, r, "single", seen)
    ok = price.needs(()) <= r
    assert full[0] == split[0] == single[0] == ok
    if ok:
        assert full == split == single == (True, price.private, facts)
    else:
        assert split[1] <= single[1] <= split[1] + 1
        assert single[1] <= full[1] <= r
    stats.update(
        cases=1,
        success=ok,
        failed_full=0 if ok else full[1],
        failed_split=0 if ok else split[1],
        failed_single=0 if ok else single[1],
        single_extra=single[1] > split[1],
    )
    return ok


def tight():
    # The guard can see the money held for the next producer.
    z = ("PG", "PG")
    assert play(z, 3)[:2] == (True, 2)
    assert play(z, 3, "mixed")[:2] == (False, 1)
    # Without rechecking at the item boundary the one-step bound fails.
    w = ("PGP", "PG")
    assert [play(w, 3, m)[:2] for m in ["split", "single", "unchecked"]] == [(False, i) for i in [1, 2, 3]]
    assert play(w[::-1], 3)[:2] == (True, 3)
    assert play(("PGP", "PGP"), 3)[:2] == (False, 1)  # A stronger invoice could skip all.
    assert audit(("PGa", "PGa"))[0] == Bill(3, 1)
    assert audit(("PGa", "PGa"), frozenset("a"))[0] == Bill(2, 1)
    assert play(("PG", "PG"), 2)[1] == 0
    # PGZ and PG have the same price. Reusing a proved alias appends
    # a Z operation. A guard instead of a Z can raise the required start.
    assert audit(("PGPZ",))[0] == Bill(2)
    assert audit(("PGPG",))[0] == Bill(2, 1)


def exhaustive():
    stats = Counter()
    atoms = ["PG" + "".join(s) for n in range(4) for s in product("PGZ", repeat=n)]
    assert len(atoms) == 40
    for k in range(1, 4):
        for words in product(atoms, repeat=k):
            bill, facts = audit(words)
            for r in range(9):
                compare(stats, words, bill, facts, r)
    assert stats["cases"] == 590760
    return stats


def blind(seed):
    # Wider streams, a common cheap/expensive hazard, terminal checks,
    # free aliases, partial starting credit, shared first-use effects.
    rng = random.Random(seed)
    stats = Counter()
    digest = sha256()
    for _ in range(16384):
        k = rng.randrange(1, 13)
        expensive = bool(rng.randrange(2))
        alphabet = "PPPPGZaabcde" if expensive else "PGGGGZZZZabc"
        seen = frozenset(c for c in "abcd" if rng.randrange(3) == 0)
        words = tuple("PG" + "".join(rng.choices(alphabet, k=rng.randrange(1, 19))) for _ in range(k))
        bill, facts = audit(words, seen)
        r = min(96, max(0, rng.choice((rng.randrange(97), k, k + 1, bill.needs(()) + rng.randrange(-2, 3)))))
        ok = compare(stats, words, bill, facts, r, seen)
        stats["expensive" if expensive else "cheap"] += 1
        if ok:
            stats["ok_expensive" if expensive else "ok_cheap"] += 1
        digest.update(repr((words, sorted(seen), r)).encode())
    return dict(stream_sha256=digest.hexdigest(), **stats)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    tight()
    if sys.argv[1:] == ["--private"]:
        totals = blind(int(sys.stdin.read()))
    elif not sys.argv[1:]:
        totals = exhaustive()
    else:
        raise SystemExit("unexpected arguments")
    print(json.dumps(totals, sort_keys=True))
