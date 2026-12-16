"""Check the public aggregates. No access to private sources or held keys."""
from hashlib import sha256
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("enable assertions")
raw = Path(__file__).with_name("adapt238.json").read_bytes().replace(b"\r\n", b"\n")
assert sha256(raw).hexdigest() == "253a27a565df87a46521765178896a792579869c173311b77ba7d73137431233"
d = json.loads(raw)
assert all(not b["code"] and not b["stderr"] and b["ns"] > 0 and b["peak"] > 0 for b in d["bills"].values())
assert d["paths"]["roots"] == 2048 and d["paths"]["applied"] > d["paths"]["unsupported"] > 0
i = d["decision"]
assert sum(i[k] for k in ("ambiguous", "incompatible", "identified", "strict preference")) == i["roots"] == 1024
assert 0 < i["flip"] <= i["ambiguous"]
p = d["relay"]["panels"]
assert p["work"] == 3*(2*p["menu"] + p["paired"]) and p["quotes"] == 216*p["menu"]
assert p["visible"] <= p["paired"] <= p["menu"] <= p["panels"]*9 and p["peak"] <= 96
for r in d["relay"]["results"]:
    m = r["outcomes"]
    assert m["markets"] == 128
    for arm in ("adaptive_", "fixed_"):
        assert m[arm+"better"] + m[arm+"worse"] <= m[arm+"fork"] <= 128
    assert sum(x["eligible"] for x in r["signal"]) == 128*8
    assert sum(x["failure"] for x in r["signal"]) == m["lost_support"]
post = d["relay"]["results"][2]["signal"][1]
assert 0 < post["later_static_right"] < post["later_right"] < post["later_signals"]
for h in d["history"]:
    assert h["nodes"] <= 96*h["roots"] and h["max"] <= 96
    assert h["drift"] <= h["sectors"] and h["actual_mode"] <= h["actual_change"] <= h["actual"]
assert d["history"][0]["actual_change"] == d["history"][0]["actual"] == 56
assert d["history"][1]["seed_moved"] == d["history"][1]["menu_moved"] == 0
for key, v in d["follow"].items():
    kept, pruned = v["pair"]
    for arm in (kept, pruned):
        assert arm["involved"] <= arm["exchanges"] <= arm["commands"] <= arm["steps"]
        assert arm["nodes"] <= arm["reviews"]*arm["peak"] <= arm["reviews"]*96
    if key == "usa":
        assert "exchanges" in v["equal"] and kept["final"][key][:3] == pruned["final"][key][:3]
    if key == "sia":
        assert kept["final"][key][0] > pruned["final"][key][0] and kept["final"][key][1] < pruned["final"][key][1]
print("switching, observable contrast, joint payoff, five policies, delivered memory and two continuations checked")
