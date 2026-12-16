"""Single-history checks. No engine, external packages or game archives required."""

import json
import math
from pathlib import Path
import sys
from hashlib import sha256
from collections import Counter

here = Path(__file__).resolve().parent
root = Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[1]
sys.path.insert(0, str(root / "tools"))
from strategy_lab.replay import audit_reuse

if not __debug__:
    raise RuntimeError("run without -O")
payload = here.joinpath("paths230.json").read_bytes()
assert sha256(payload).hexdigest() == "fbf4631c3d9d351f0dcf04e36f6a1fa5a0a25c9da185d84e732374300db489a1"
records = json.loads(payload)["cases"]


def rounded(x):
    return (1 if x >= 0 else -1) * math.floor(abs(x) + 0.5)


def inspect(rec, slot, op):
    rnd, home, src, actor, target, seen, host, garrison, side, d0, hp, move, transport = rec["origin"]
    assert [rnd, home, target, seen, host, garrison, side] == [116, 9, 28356, 1, 8, 0, 8]
    a = op["candidate"]
    kind, land, attack, valid, illegal, tile, _, _, _, s1, s2, s3, has2, has3, total, delta, rank = a
    assert valid == has2 == has3 == 1 and illegal == s3 == delta == 0 and tile == land
    assert total == rank == s1 + rounded(0.85 * s2) + rounded(0.45 * s3)
    d = op["direct"]
    (
        _,
        age0,
        full,
        frozen,
        place,
        distance,
        before,
        arrive,
        owner,
        carried,
        cost,
        age,
        reset,
        left,
        goal,
        foe,
        other,
    ) = d
    assert place == land and before == hp and full == 6 and frozen == move
    assert carried == transport == 0 and arrive == left and goal == host
    assert age == (min(age0 + 1, 4) if cost < 0 else 0)
    assert reset == full - min(max(age - 1, 0), 3)
    assert op["handover"] == [place, cost, age, left]
    if slot == 0:
        assert kind == 0 and place == src and distance == d0 and s2 == 0
        assert rec["winner"] == [s1, s2, s3, total, rank] and not op["responses"]
        return
    assert kind in (2, 3) and (attack >= 0) == (kind == 3)
    (live,) = [m for m in rec["moves"] if m[0] == land]
    assert live[1:9] == [distance, 0, 1, hp, 0, 0, 1, owner]
    assert foe >= other >= 0 if kind == 3 else foe == other == -1
    assert rank < rec["winner"][-1]
    orders = op["orders"]
    assert orders[0] == [actor, src, place, target, -1, 1, d0, distance]
    if kind == 3:
        assert orders[1][:6] == [actor, place, attack, -1, -1, 3]
    assert op["tail"][:5] == [distance, host, -1, 0, 0]
    t, accepted, reviews, spent, peak = op["trace"]
    assert 0 < accepted <= t and 0 < spent <= reviews * peak and 0 < peak <= 96
    for j, (trial, call) in enumerate(zip(op["responses"], op["probes"], strict=True)):
        side, index, uid, start, stop, hit, status, hp0, hp1, _, _, movement = call
        assert [side, uid, movement, start, stop, hit] == trial[2:4] + trial[5:9]
        assert index == j and side == 8 and hit == place
        assert hp0 == (op["probes"][j - 1][8] if j else left)
        if hp0:
            assert status == 0 and 0 <= hp1 < hp0
        else:
            # This is a guard before an attack. The earlier command has removed the target.
            assert status == 5 and hp1 == 0 and j > 0 and start == stop


all_items = []
for rec in records.values():
    n = len(rec["moves"])
    pairs = rec["options"]
    origin = rec["origin"][9]
    closer = sum(m[1] < origin for m in rec["moves"])
    assert rec["order"] == [2, 3, origin, origin, 1, 0, 0, n, closer, 1]
    assert rec["status"] == ["oep_tactics", "oep_explicit_wait", "1", "0", str(n), str(closer), "1"]
    assert sorted(m[0] for m in rec["moves"]) == sorted(
        o["candidate"][1] for o in pairs if o["candidate"][0] == 2
    )
    assert len(pairs) == 1 + n + sum(m[-1] for m in rec["moves"])
    for i, v in enumerate(pairs):
        inspect(rec, i, v)
        all_items.append((rec["snapshot"], i, v))


def result(field, key=lambda a, d: (a[0], *a[9:], d[5])):
    return audit_reuse((s, i, key(o["candidate"], o["direct"]), field(o["direct"])) for s, i, o in all_items)


assert result(lambda d: d[12]).conflicts == 1
assert result(lambda d: d[11]).conflicts == 3
assert result(lambda d: tuple(d[10:13])).conflicts == 4
assert result(lambda d: tuple(d[10:13]), lambda a, d: a[-1]).conflicts == 8
assert result(lambda d: tuple(d[10:13]), lambda a, d: a[1]).matches == 6
assert result(lambda d: d[13], lambda a, d: a[1]).conflicts > 0
a, b = [records[t]["options"] for t in ("5", "6")]
assert [i for i, r in enumerate(a) if r["direct"][10] >= 0] == [8]
assert a[8]["direct"][5] > a[0]["direct"][5]
assert b[3]["candidate"][9:] == b[7]["candidate"][9:]
assert b[3]["direct"][10:13] == [8, 0, 6] and b[7]["direct"][10:13] == [-1, 1, 6]
for v in a[1:]:
    first = next(u for u in v["orders"] if u[0] == 72)
    assert v["following"][1] == first[2]
assert Counter((v["following"][1], v["following"][2]) for v in a[1:]) == {
    (29002, 7): 6,
    (29003, 8): 1,
    (28786, -1): 2,
}
assert {i for i, r in enumerate(a) if i and r["following"][1] != 29002} == {2, 3, 6}
assert sum(o["queries"] for _, _, o in all_items) == 84
assert Counter(x[6] for _, _, v in all_items for x in v["probes"]) == {0: 13, 5: 2}
assert len(set(o["signatures"][0] for _, i, o in all_items if i)) == 16
assert [sum(o["trace"][j] for _, i, o in all_items if i) for j in range(4)] == [15458, 3570, 320, 20042]
print("OK 18 counterfactual checks, 16 alternate endings, 13 conditional replies, two lost targets")
