"""Check public aggregates, commands, payments, forks and continuation boundaries."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("assertions required")
raw = Path(__file__).with_name("service237.json").read_text("utf8")
assert sha256(raw.encode()).hexdigest() == "6fa3a96b5dbf763aebe463fb1df7396d3c868dfadad615e3e6e6d3745fa5b8e5"
d = json.loads(raw)
assert all(not v["code"] and not v["stderr"] and v["peak"] > 0 and v["ns"] > 0 for v in d["sources"].values())
a, b = d["jobs"], d["dual"]
assert 4096 == a["cases"] == b["rows"] and 0 < b["false_gain"] <= b["inflated"] <= b["alternate_dual"]
assert a["lost_if_frozen"] <= a["under_frozen"] <= a["gains"]
h = d["history"]
assert h["histories"] == h["hire"] + h["save"] + h["tie"] == 1024
assert h["cells"] <= 30*1024 and h["cut_joins"] <= min(h["joins"], 2*96*1024)
s = d["staff"]
assert s["roots"] == 4096 and s["limited"] <= min(s["full"], 96*4096)
q, z = d["dispatch"], d["joint"]
assert q["roots"] == q["pairs"] == 256 and q["menus"] == q["roots"]*16 == z["records"]
assert q["actions"] == q["menus"]*216 and q["steps"] == q["policy"]+2*q["pairs"]-q["shared"]
assert q["nodes"] <= 96*q["policy"] and q["accepted"]+q["dock_capacity"] == 2*q["quotes"]
assert q["certified"] <= q["quotes"] == z["pairs"] and z["spurious"] == q["extra"]
assert q["high"]+q["low"] == z["repaired"] and z["priced"] == z["complete"] == z["markets"] == z["records"]+z["pairs"]
assert q["pairs"] == sum(q["extra_"+k] for k in ("delivered", "late", "beaten"))
for who in ("ours_", "other_"):
    assert q["pairs"] == sum(q[who+k] for k in ("up", "down", "equal"))
    assert q[who+"profit"] == q[who+"revenue"]-q[who+"paid"]


def audit(m):
    u = m["work"]
    assert u["nodes"] <= 96*u["reviews"] and u["peak"] <= 96
    assert m["total"]["served"] <= m["total"]["hires"]
    assert 0 < u["peak_bytes"] and m["commands"] <= u["steps"]


starts = d["origins"]
assert len(starts) == 20
active = {r["group"] for r in d["bills"]}
assert len(active) == 5 and len({starts[j]["cluster"] for j in active}) == 2
assert set(d["tail"]) == {str(j) for j in active if j >= 11}
for i, case in enumerate(starts):
    pair = case["models"]
    assert ("base" in pair) == (i < 11 or i in active)
    assert len({m["opening"] for m in pair.values()}) == 1
    for m in pair.values():
        audit(m)
    if i in active:
        assert pair["base"]["ending"] != pair["new"]["ending"]
        _, old, new = pair["new"]["fork"]
        assert old != new and new[2] in ("4", "card")
    elif i < 11:
        assert pair["base"]["ending"] == pair["new"]["ending"]
    if str(i) in d["tail"]:
        for arm, m in d["tail"][str(i)].items():
            audit(m)
            assert pair[arm]["ending"] == m["opening"] and m["turn"] == pair[arm]["turn"]+8
for arm, totals in d["paired"].items():
    items = [u["models"][arm] for u in starts[:11]]
    for section in ("work", "total"):
        for name, value in totals[section].items():
            f = max if name in ("peak", "peak_bytes") else sum
            assert value == f(c[section][name] for c in items)
    assert [sum(c["loss"][j] for c in items) for j in (0, 1)] == totals["loss"]

identities = set()
for v in d["bills"]:
    receipt = v["debit"]
    uid = receipt[20]
    assert receipt[:3] == [v["step"],v["round"],v["seat"]] and receipt[6] == 1
    assert receipt[7] == v["target"] and receipt[10]-receipt[11] == v["charge"] == 60
    assert receipt[18]-receipt[17] == 4 and v["conditional"] > v["charge"]
    key = v["group"], uid
    assert key not in identities
    identities.add(key)
    events = [x for x in v["follow"]["new"]["exchanges"] if uid in x[4:6]]
    assert events and all(r[2+(r[5] == uid)] == v["seat"] for r in events)
    print(v["group"], v["target"], len(events), *(v["follow"][k]["changes"] for k in ("base", "new")))
assert len(identities) == 8
print("237 OK")
