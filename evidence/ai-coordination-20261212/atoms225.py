"""Small-domain differential check for two simultaneous recovery mechanisms.

One mandatory opening followed by 0..3 abstract requests. This checks
the local induction step, not the 1805 transition equivalence premise.
P = paid, H = previously paid by a peer, D = local reuse, F = free,
A = local reuse also found at the peer. A is never a second saving.
"""

from collections import Counter
from itertools import product
from functools import lru_cache

if not __debug__:
    raise RuntimeError("assertions required")


# Independent atomic gate. Either follow the old guard or, at its first
# failed request in a strict final slice, switch to physical payments.
def gate(word, budget, physical, held, limit, reserved, strict, enable):
    old = physical + held
    paid = physical
    hits = leaves = 0
    boundary = None
    seen = ""
    for i, op in enumerate(word):
        local = op in "DA"
        fresh = enable and op == "H"
        charge = op in "PH" or (local and reserved)
        if boundary is None and old >= limit and (charge or local and not strict):
            if not (strict and enable and not reserved):
                break
            boundary = i
        if op == "P" or op == "H" and not enable:
            if paid == budget:
                break
            paid += 1
        if boundary is None:
            old += charge
            assert old <= limit
        hits += fresh
        leaves += local
        seen += op
    return (seen, paid, hits, leaves), boundary


# Implementation with a translated *absolute* cap. Delayed local
# credits occupy their slots through the end of the visit.
def compact(word, budget, physical, held, limit, reserved, strict):
    immediate = strict and not reserved
    cap = budget if immediate else limit - held
    pos = physical
    hits = leaves = 0
    seen = ""
    for op in word:
        if op == "F":
            pass
        elif op in "AD":
            if pos == cap and (reserved or not strict):
                break
            pos += reserved
            leaves += 1
        elif op == "H" and immediate:
            hits += 1
        else:
            if pos == cap:
                break
            pos += 1
            hits += op == "H"
        seen += op
    paid = pos - (0 if immediate else hits) - (leaves if reserved else 0)
    return seen, paid, hits, leaves


@lru_cache(None)
def step(b, p, h, ceiling, reserve, strict):
    t = Counter()
    assert reserve or b == ceiling
    for w in words:
        old, _ = gate(w, b, p, h, ceiling, reserve, strict, False)
        ref, bound = gate(w, b, p, h, ceiling, reserve, strict, True)
        seen, paid, hits, leaves = compact(w, b, p, h, ceiling, reserve, strict)
        assert (seen, paid, hits, leaves) == ref
        assert p < paid <= b and seen.startswith(old[0])
        # Before the new boundary, the virtual consumption and all old
        # refunds reconstruct the reference state for the next decision.
        if bound is None:
            assert seen == old[0] and paid + hits == old[1] and leaves == old[3]
            assert paid + h + hits + reserve * leaves <= ceiling
        else:
            assert strict and not reserve and len(old[0]) == bound < len(w)
            assert old[1] + h == b
        if not hits and not h:
            assert ref == old
        if len(seen) > len(old[0]):
            assert strict and not reserve and bound is not None
            t["extended"] += 1
            t["finished"] += seen == w
            t["first_at_limit"] += not h and seen[bound] == "H" and not seen[:bound].count("H")
        t["checked"] += 1
    return t


def negatives():
    # Removing held work from a local width a second time loses a vote.
    p, h, k = 3, 1, 2
    assert p + 2 == (p + h + k) - h and p + 2 > p + (k - h)
    # Peak occupancy before two refunds, even when nominally global.
    assert compact("PPPDD", 10, 4, 2, 10, True, True) == ("PPPD", 7, 0, 1)
    assert 3 < 10 - (4 + 2) < 3 + 2
    # Old free lookup takes precedence over peer. A peer read may also
    # be the first saving, exactly at the old boundary.
    assert compact("PAP", 3, 1, 0, 3, False, True) == ("PAP", 3, 0, 1)
    assert compact("PPH", 3, 1, 0, 3, False, True) == ("PPH", 3, 1, 0)
    # Releasing a saved slot in a legacy vote changes an observed reply.
    assert compact("PHP", 3, 1, 0, 3, False, False)[0] == "PH"
    assert compact("PHP", 3, 1, 0, 3, False, True)[0] == "PHP"
    # A reserve binds even in the strict phase. Paying all credit here
    # would spend a slot promised to a later proposal.
    assert compact("PHP", 6, 1, 1, 4, True, True) == ("PH", 2, 1, 0)

    # Budget-dependent width breaks the premise even if each individual
    # layer enumerates a prefix. An earlier complete vote would disappear.
    def width(remaining):
        options = [1, 1] + ([9] if remaining >= 7 else [])
        return 1 + len(options) + max(options) <= remaining

    assert width(5) and not width(7)
    # At a historical stop with zero savings, opening at one is a
    # different treatment, whether free completion succeeds or fails.
    assert compact("PF", 3, 2, 0, 3, False, True)[0] == "PF"
    assert compact("PP", 3, 2, 0, 3, False, True)[0] == "P"


words = ["P" + "".join(w) for size in range(4) for w in product("PHDAF", repeat=size)]


def main():
    negatives()
    t = Counter()
    for b in range(3, 13):
        for threshold in (1, 2):
            for physical in range(b):
                for held in range(b - physical + 1):
                    free = b - physical - held
                    for previous in range(free + 1):
                        # Release older delayed credit first. It can
                        # advance the old scheduler without spending H.
                        available = free - previous
                        if available < threshold:
                            available = free
                            if available < threshold:
                                if b - physical >= threshold:
                                    assert held > 0
                                    t["release"] += 1
                                continue
                        for strict in (False, True):
                            t.update(step(b, physical, held, b, False, strict))
                            for width in range(1, available + 1):
                                k = physical + held + width
                                t.update(step(b, physical, held, k, True, strict))
    print("distinct steps", step.cache_info().currsize, "weighted by starting states", dict(t))
    assert 0 < t["first_at_limit"] <= t["finished"] < t["extended"] and t["release"]


if __name__ == "__main__":
    main()
