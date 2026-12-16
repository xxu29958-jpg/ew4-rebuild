"""Check a fixed three-contract market. Only the suffix policy changes.
Input is one distinct unsigned 32-bit key per line. Without --examples
only totals and the input commitment are printed. Keep holdouts local.
"""

from collections import Counter
from pathlib import Path
import json
import hashlib
from itertools import combinations
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from contracts218 import compare, evaluate
from depot215 import environment, score


def lower(seed, d, k):
    # Minimize over every possible set of distinct destinations, even
    # when a particular subset is unreachable in this scenario.
    zones = environment(seed, d)
    active = {i for i, z in enumerate(zones) if not z[4]}

    def need(changed):
        starts = 0
        for i in active:
            taxed = zones[i][-1]
            signatures = {j if taxed else int(i == j) for j in changed}
            starts += len(signatures)
        return k * (len(active) + 2) + starts

    assert active
    return min(need(x) for x in combinations(range(len(zones)), k))


def suffix(seed, old, cut, chosen):
    out = old[:]
    charged, n = old[2], old[6]
    wasted = saved = avoided = 0
    while not cut and n < 64 and 96 - charged > len(chosen):
        # The reference obtains fees from independent whole states,
        # never by executing an optimized transition or reading its value.
        prices = []
        outcomes = []
        seen = set()
        for i in chosen:
            _, _, val, requests = evaluate(seed, n, i)
            assert requests
            prices.append(2 + len(requests - seen) + len(requests))
            outcomes.append(val)
            seen.update(x for x in requests if not x[2][-1])
        required = lower(seed, n, len(chosen))
        assert required <= sum(prices)
        if charged + sum(prices) > 96:
            # The last stage has at least one payable route. A presence
            # guard is therefore covered by its price. Abort where
            # the observed prefix cannot leave enough for later starts.
            before = charged
            cut = True
            for j, p in enumerate(prices):
                left = len(prices) - j - 1
                cap = 96 - (left + 1 if left else 0)
                if charged + p > cap:
                    charged = cap
                    break
                charged += p
            wasted = charged - before
            saved = 96 - charged
            if before + required > 96:
                avoided = wasted
            break
        charged += sum(prices)
        out.extend(outcomes)
        n += 1
    out[2] = charged
    out[6] = n
    for j, i in enumerate(chosen):
        out[9 + i * 5 : 12 + i * 5] = score(out[23 + j :: len(chosen)])
    out[7] = min(chosen, key=lambda i: (-out[11 + 5 * i], -out[8 + 5 * i], i))
    quoted = out.copy()
    quoted[2] -= avoided
    return out, wasted, saved, quoted, avoided


def keys(seeds):
    if not seeds or len(set(seeds)) != len(seeds) or not all(0 <= x < 2**32 for x in seeds):
        raise ValueError("invalid keys")
    return "".join(f"{s}\n" for s in seeds).encode("ascii")


def check(binary, seeds, examples=False):
    data = keys(seeds)
    proc = subprocess.run([binary, "--residual"], input=data, capture_output=True, timeout=180, check=True)
    return verify(proc.stdout, seeds, examples)


def verify(raw, seeds, examples=False):
    data = keys(seeds)
    lines = iter(raw.splitlines())
    totals = Counter()
    for seed in seeds:
        old, cut, chosen = compare(seed, True, {})
        new, waste, saving, guarded, avoided = suffix(seed, old, cut, chosen)
        for arm, expected in enumerate([old, new, guarded]):
            actual = list(map(int, next(lines).split()))
            if actual != expected:
                raise ValueError(("mismatched whole-state reference", arm, expected[1:8], actual[1:8]))
        assert old[2] <= new[2] <= 96 and old[6] <= new[6]
        totals.update(
            inputs=1,
            old=old[6],
            new=new[6],
            more=new[6] > old[6],
            failed=waste > 0,
            waste=waste,
            guarded_nodes=guarded[2],
            guarded_cut=waste > avoided,
            avoided=avoided,
            held=saving,
            nodes0=old[2],
            nodes1=new[2],
            spent_on_complete=new[2] - old[2] - waste,
        )
        if old[7] == new[7]:
            continue
        assert new[6] > old[6]
        future = [score([evaluate(seed, d, i)[2] for d in range(64, 192)])[-1] for i in [old[7], new[7]]]
        delta = future[1] - future[0]
        totals.update(changed=1, gain=delta > 0, loss=delta < 0, tie=delta == 0, net=delta)
        totals["best"] = max(totals["best"], delta)
        totals["worst"] = min(totals["worst"], delta)
        if examples:
            print(seed, old[6:8], new[6:8], delta, file=sys.stderr)
    assert next(lines, None) is None
    return dict(
        digest=hashlib.sha256(data).hexdigest(), reply=hashlib.sha256(raw).hexdigest(), stats=dict(totals)
    )


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    print(
        json.dumps(
            check(Path(sys.argv[1]), list(map(int, sys.stdin)), "--examples" in sys.argv), sort_keys=True
        )
    )
