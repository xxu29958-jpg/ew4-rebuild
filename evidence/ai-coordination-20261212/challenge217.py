"""A second, independent check on stopped orders and paired contract decisions.

Supply the built shared-draw-test executable and distinct uint32 decimal seeds
via stdin. Days 0 and 1 are locked before the optional evaluation. Never use
confirmation days 64..191 to construct or change a decision.
"""

from collections import Counter
from fractions import Fraction as Q
from itertools import permutations
from pathlib import Path
import hashlib
import json
import subprocess
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
sys.path.insert(0, str(here))
import oracle217
import depot215 as depot
from strategy_lab.continuation import Objective, WorldSet, integer_risk
from strategy_lab.stopping import PaidOrder, Bill


def prices(seed, day):
    # Compute complete day cost from whole depots, independently of the
    # observed bill. Without insurance, matching earlier states are free.
    one, two = (depot.asset(seed, day, i)[-1] for i in (0, 1))
    gross = 4 + 2 * (len(one) + len(two))
    hits = len(set(two) & {v for v in one if not v[2][-1]})
    return gross, gross - hits


def verify_one(seed, results, c):
    old, new = (depot.solve(seed, m) for m in (False, True))
    assert [old[0], new[0]] == results
    a, b = results
    assert a[2] <= 96 and b[2] <= 96 and a[4] <= b[4] and b[14 : len(a)] == a[14:]
    c["groups"] += 1
    c["older_rounds"] += a[4]
    c["newer_rounds"] += b[4]
    c["older_nodes"] += a[2]
    c["newer_nodes"] += b[2]
    c["older_cuts"] += old[1]
    c["newer_cuts"] += new[1]
    start = sum(prices(seed, d)[0] for d in (0, 1))
    ids = tuple(range(2, b[4]))
    assert ids
    costs = {i: prices(seed, i) for i in ids}

    def charge(code):
        return sum(row[code] for row in costs.values())

    room = 96 - start
    waste = b[2] - start - charge(1)
    stopped = PaidOrder(
        WorldSet(seed, "depot", "paid", ids),
        room,
        18,
        62,
        tuple(Bill(costs[i][1]) for i in ids),
        "failed" if new[1] else "gate",
        waste,
    )
    assert stopped.spent + start == b[2]
    k = stopped.guaranteed(Bill(20))
    assert 1 <= k <= a[4] - 2
    law = stopped.earlier((i, Bill(costs[i][0])) for i in ids)
    c["forced_price"] += len(set(stopped.first_weights())) > 1
    c["alternative_stops"] += len(law) > 1
    c["subsets"] += len(law)

    # Enumerate actual admission in both arms; no return attached to a cut.
    def complete(seq, m):
        remaining = room
        for ix, i in enumerate(seq):
            fee = costs[i][m]
            if remaining < 18 or fee > remaining:
                return seq[:ix]
            remaining -= fee
        return seq

    orders = Counter()
    for order in permutations(ids):
        if len(complete(order, 1)) == len(ids):
            orders[tuple(sorted(complete(order, 0)))] += 1
    assert {key: Q(n, sum(orders.values())) for key, n in orders.items()} == law
    assert complete(ids, 0) == ids[: a[4] - 2]
    c["checked_orders"] += sum(orders.values())
    values = list(zip(b[14::2], b[15::2], strict=True))
    reward = Objective(Q(1, 4))

    def pick(seq):
        def metric(i):
            cash = [values[d][i] for d in (0, 1, *seq)]
            return reward.apply(*integer_risk(cash))[1], b[6 + 4 * i], -i

        return max((0, 1), key=metric)

    assert pick(ids) == b[5] and pick(ids[: a[4] - 2]) == a[5]
    switch = sum(w for seq, w in law.items() if pick(seq) != b[5])
    actual = int(a[5] != b[5])
    assert 0 <= switch <= 1 and (not actual or switch) and (actual or switch < 1)
    c["chronological_switch"] += actual
    c["possible_switch"] += bool(switch)
    c["certain_switch"] += switch == 1
    c["permuted_switch"] += switch
    if not switch:
        return
    # Extra work is confined to offline confirmation of two fixed contracts.
    future = [[depot.asset(seed, d, i)[1] for d in range(64, 192)] for i in (0, 1)]
    target = [depot.score(row)[-1] for row in future]
    delta = target[b[5]] - target[1 - b[5]]
    sign = "positive" if delta > 0 else "negative" if delta < 0 else "tie"
    c["chronological_" + sign] += actual
    c["chronological_net"] += actual * delta
    c["permuted_" + sign] += switch
    c["permuted_net"] += switch * delta


def judge(draw, seeds):
    assert len(set(seeds)) == len(seeds) >= 1 and all(0 <= s < 2**32 for s in seeds)
    raw = "".join(str(s) + "\n" for s in seeds).encode("ascii")
    answers = subprocess.run([draw, "--cases"], input=raw, capture_output=True, timeout=140, check=True)
    replies = iter(answers.stdout.splitlines())
    synthetic = Counter()
    contracts = Counter()
    for seed in seeds:
        results = [list(map(int, next(replies).split())) for _ in range(2)]
        verify_one(seed, results, contracts)
        synthetic.update(oracle217.compare(seed))
    assert next(replies, None) is None
    for mode in ["chronological", "permuted"]:
        assert (
            sum(contracts[mode + "_" + name] for name in ("positive", "negative", "tie"))
            == contracts[mode + "_switch"]
        )
    return dict(
        seed_digest=hashlib.sha256(raw).hexdigest(),
        oracle=dict(synthetic),
        delivery={key: str(v) if type(v) is Q else v for key, v in contracts.items()},
    )


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    print(json.dumps(judge(Path(sys.argv[1]).resolve(), [int(line) for line in sys.stdin]), sort_keys=True))
