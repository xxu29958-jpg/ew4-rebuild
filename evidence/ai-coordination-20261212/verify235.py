"""Arithmetic only. Does not reconstruct private starts or run the engine."""

import collections
import hashlib
import json
from pathlib import Path
from statistics import median

if not __debug__:
    raise RuntimeError("assertions required")

raw = Path(__file__).with_name("transit235.json").read_bytes()
assert hashlib.sha256(raw).hexdigest() == "62b08bd3e9de3ec63b909e4f99dfa401a174dbe6d89c0216c2b4e831e6c360e1"
data = json.loads(raw)
points, trails, groups = (data[k] for k in ("points", "trails", "groups"))
assert len(points) == 35 and max(p["nodes"] for p in points) == 96
assert sum(p["nodes"] for p in points) == 379
assert [sum(p["records"][j][0] for p in points) for j in range(9)] == [1040, 836, 140, 45, 237, 7, 5, 35, 35]
counts = collections.Counter()
changes = []
for p in points:
    assert p["identity"][0] == p["identity"][1] and p["nodes"] >= 0
    for moves, lost, old, new, fixed, actual, a, b, c in p["checks"]:
        assert (actual >= 0) <= (fixed >= 0) <= new <= old
        assert new or b == c
        assert (a != b) == (old != new)
        counts[old, new, int(actual >= 0)] += 1
    changes.extend(p["changed"])
assert counts == {(0, 0, 0): 118, (1, 0, 0): 22, (1, 1, 1): 104, (1, 1, 0): 9}
assert len(changes) == 22 and all([a, b, score] == [6, 4, 0] for a, b, _, score in changes)
assert len(trails) == 27 and sum(t["count"] for t in trails) == 37
for t in trails:
    assert t["done"] == t["count"] == t["trail"].count("|")
    if t["open"]:
        assert "4643,4428,4429," in t["trail"] and "4428," in t["changes"]
        assert (t["cost"], t["next"]) == (8, 6)
    else:
        assert (t["cost"], t["next"]) == (-1, 4)
assert [sum(t["refs"] for t in trails if t["open"] == j) for j in range(2)] == [22, 9]
assert [sum(t["open"] == j for t in trails) for j in range(2)] == [20, 7]
assert [g["group"] for g in groups] == list(range(4))
assert all(sum(g["buckets"]) == 3072 for g in groups)
assert list(map(sum, zip(*(g["buckets"] for g in groups)))) == [1320, 4455, 6513, 0]
assert list(map(sum, zip(*(g["paths"] for g in groups)))) == [8192, 18657, 10379]
for t in data["timing"]:
    assert t["count"] == 210 and len(t["ns"]) == 35
    print("median, p95 ms / peak MiB", median(t["ns"]) / 1e6, sorted(t["ns"])[33] / 1e6, t["peak"] / 2**20)
print("235 OK", dict(counts))
