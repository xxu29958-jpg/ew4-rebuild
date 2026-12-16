"""Validate public receipts. The private source saves are unnecessary."""
from hashlib import sha256
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("enable assertions")
raw = Path(__file__).with_name("epoch239.json").read_bytes().replace(b"\r\n", b"\n")
assert sha256(raw).hexdigest() == "86bea2fc060feefa05330c207114f40404355ce3cfe6e752b89dc9222027d51e"
d = json.loads(raw)
s, p, f = d["stages"]
assert s["memory"] == p["memory"] == f["memory"] == 130
assert s["roots"] == p["roots"] == 148 and f["roots"] == 132
assert s["paid"] == p["paid"] and all(0 < z["paid"] <= 96*z["roots"] for z in (s, p, f))
assert all(s[k] > p[k] > f[k] == 0 for k in ("drift", "entropy", "mode", "strength", "uncertainty"))
assert 0 < f["actual"] <= p["actual"] == s["actual"]
q = d["cold"]
assert q["reads"] == 2*(q["pending"]+q["roots"]) and q["roots"] == q["complete"] == 8
assert 0 < q["identical_except_flag"] < q["roots"] and q["faces"] > 0
rows = d["samples"]
assert len(rows) == 7 and sum(item["fork"][0] is not None for item in rows) == 3
for item in rows:
    old, new = item["arms"]
    assert all(old[k] == new[k] for k in ("seat", "first", "last"))
    for r in (old, new):
        assert r["commands"] >= item["common"] and 0 <= r["exchanges"] <= r["commands"] <= r["steps"]
        assert 0 < r["paid"] <= r["reviews"]*96 and 0 < r["peak"] <= 96
        assert r["meter"]["code"] == 0 and r["meter"]["peak"] > 0
    assert 0 < new["maximum_ns"] <= new["closure_ns"] < new["meter"]["ns"]
    assert new["delegated"] <= new["reentered"] < new["close"] == new["reviews"]
    assert new["maps"] <= new["places"] and 0 < new["deepest"] <= 48
    if "commands" in item["same"]:
        assert old["commands"] == item["common"] == new["commands"]
    if item["fork"][0]:
        assert item["fork"][0] != item["fork"][1]
        assert old["focal_actor"]["country"] == new["focal_actor"]["country"]
assert sum(x["arms"][1]["close"] for x in rows) == 1472
assert sum(x["arms"][1]["reentered"] for x in rows) == 1252
print("239: handover, same-mode resume, measured work and paired outcomes checked")
