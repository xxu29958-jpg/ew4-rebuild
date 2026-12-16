"""Offline arithmetic for the public receipt. Does not run a game or open the holdout."""
from collections import Counter
import json
from pathlib import Path

if not __debug__:
    raise RuntimeError("assertions required")

data = json.loads(Path(__file__).with_name("allowance231.json").read_bytes())
pairs = data["pairs"]
assert len(pairs) == 40
assert [sum(row[k] for row in pairs) for k in ("menu", "first", "nodes")] == [1156, 938, 475]
totals, checks = Counter(), Counter()
changes = []
for row in pairs:
    assert 0 <= row["nodes"] <= 96
    parts = row["comparisons"]
    for label, (n, digest) in parts.items():
        assert len(bytes.fromhex(digest)) == 32
        totals[label] += n
    assert len(row["scores"]) == parts["paid"][0] + parts["additional"][0]
    assert len(row["external"]) == parts["outside"][0]
    for a, b in row["external"]:
        assert a == b
    for a, b in row["scores"]:
        if a == b:
            continue
        assert a[1:3] == b[1:3] and a[4:6] == b[4:6] == [1, 1]
        assert a[3] != b[3]
        totals["revalued"] += 1
    for left, age, high, low, bound, cost, new_age, projection, reset, spent in row["checks"]:
        assert 1 <= age <= 4 and left >= 0 and spent in (0, 1)
        assert low == max(1, high - min(age, 3))
        assert new_age == (0 if cost >= 0 else min(4, age + 1))
        assert bound == -1 or 0 <= bound <= 16
        assert cost == -1 or 0 <= bound <= cost <= 16
        assert projection == (high if bound >= 0 else low)
        assert reset == (high if cost >= 0 else low)
        checks[bound >= 0, cost >= 0] += 1
        totals["spent"] += spent
    for side, (i, score) in enumerate(row["winner"]):
        if i == -1:
            # Replacement action IDs are local to their temporary menus.
            assert any(t[side][0] == score for t in row["external"])
        else:
            assert 0 <= i < len(row["scores"]) and row["scores"][i][side][0] == score
    ((a, x), (b, y)) = row["winner"]
    assert (a != b) == (row["submitted"][0] != row["submitted"][1])
    if a != b:
        assert min(a, b) >= 0
        changes.append([x, row["scores"][b][0][0], row["scores"][a][1][0], y])

assert changes == [[170, 57, 47, 57], [69, 69, 32, 39]]
assert checks == {(False, False): 118, (True, False): 31, (True, True): 104}
assert [totals[t] for t in ("paid", "additional", "outside", "ordinary", "protected", "spent", "revalued")] == [
    268, 9, 7, 160, 50, 63, 20]
assert data["hold"]["condition231"] == 0 and data["hold"]["paid"] == 73
ticks, orders, reviews, peaks = zip(*data["turns"])
assert (sum(ticks), sum(orders), sum(reviews), max(peaks)) == (1468, 451, 52, 96)
assert len(data["probes"]) == 8
for i, (age, reset, full, normal, upper, move, legal) in enumerate(data["probes"]):
    assert age == 2 and reset == full - 1
    assert normal == i % 2 and upper == int(i != 0)
    assert (move, legal) == ((0, 0) if i % 2 else (-1, -1))
print(dict(totals), dict(checks), changes)
