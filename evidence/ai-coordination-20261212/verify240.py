"""Verify the public joint counts without any private keys or model files."""
from hashlib import sha256
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("enable assertions")
raw = Path(__file__).with_name("league240.json").read_bytes().replace(b"\r\n", b"\n")
assert sha256(raw).hexdigest() == "d330aa114f75287a20b63338fa8265385486508b91fbc0892f399407de970c54"
d = json.loads(raw)
assert d["finite"] == [2048, 165076, 6439, 20396, 1989]
assert all(not b["code"] and not b["stderr"] and min(b["ns"], b["peak"]) > 0 for b in d["bills"].values())
dev, held = d["development"], d["held"]
choice = dev["selection"]
assert [row.index(min(row))+4 for row in choice["totals"]] == choice["stress"]
assert sorted(set(choice["stress"]) | set(range(4))) == held["rivals"]
for stage, size, count in ((dev, 128, 64), (held, 160, 32)):
    q = stage["work"]
    assert sum(q["networks"]) == size == q["groups"] and q["games"] == size*count
    assert q["quotes"] == q["commands"] == 16*q["games"]
    assert q["sent"] == q["served"]+q["late"]+q["beaten"] <= 3*q["commands"]
    assert q["commands"] <= q["nodes"] <= 96*q["commands"] and q["peak"] <= 96
assert dev["work"]["max_prediction_error"] is None
assert held["work"]["forecasts"] == held["work"]["sent"] and held["work"]["max_prediction_error"] < 2e-6
for left, right in held["calibration"]:
    for key in ("issued", "on_time"):
        assert left[key] == right[key]
    for table in (left, right):
        assert sum(x["trips"] for x in table["bins"]) == table["issued"]
        assert all(x["exposed"] <= 160 and x["exposed"] <= x["trips"] for x in table["bins"])
for result, change in zip(held["comparisons"], held["response"], strict=True):
    assert change["net"] == change["response"]+change["static"]
    low, high = result["fixed"]
    observed = []
    assert result["unknown"] == [-1946, 1946]
    for row in result["per_rival"]:
        a, b = row["totals"]
        assert all(t["margin"] == t["profit"]-t["peer"] for t in (a, b))
        observed.append((a["margin"]-b["margin"])/320)
        stats = row["changes"]
        assert stats["up"]+stats["down"] <= stats["forks"] <= 320
    assert result["observed"] == [min(observed), max(observed)] and low <= min(observed) <= max(observed) <= high
old = d["world"]["archived"]
assert old["other_test"] <= old["other_axis"] < old["all_rows"]
for h in ("siege_capture", "front_hold"):
    a, b = old[h]
    assert a[0]["brier"] > b[0]["brier"] and a[5]["brier"] < b[5]["brier"]
    for arm in (a, b):
        assert sum(x["n"] for x in arm[1:4]) == sum(x["n"] for x in arm[4:]) == arm[0]["n"]
        assert all(sum(t["n"] for t in row["bins"]) == row["n"] for row in arm)
for scenario, runs in d["world"]["matches"].items():
    assert [r["profiles"] for r in runs] == [0, 1, 2, 3]
    assert all([s["start"] for s in r["pair"]] == [s["start"] for s in runs[0]["pair"]] for r in runs)
    for r in runs:
        assert 0 < r["paid"] <= r["reviews"]*96 and r["close"] == r["reviews"] and r["peak"] <= 96
        assert r["direct"]["n"] <= min(t["encounters"] for t in r["pair"])
        assert all(t["encounters"] <= r["exchanges"] for t in r["pair"])
        if r["profiles"]:
            assert min(r["queries"]) > 0 and r["prefix"] <= min(r["commands"], runs[0]["commands"])
            assert r["fork"][0] != r["fork"][1] or r["fork"] == [None, None]
print("240: archive splits, adversaries, observations, confidence bands and model profiles checked")
