"""Public arithmetic check. The complete event and rule witnesses require local archives."""
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("requires assertions")
s = json.loads(Path(__file__).with_name("frontier241.json").read_text(encoding="utf8"))
v = s["variants"]
n = s["cases"] - s["inactive"]
for k,d in v.items():
    cap = 96 if k in ("base", "zero", "minus") else 192
    assert d["n"] == n == d["panels"] + d["tree"]
    assert d["stage1"] == d["ordinary"] + d["optional"]
    assert d["charged"] == d["stage1"] + d["stage2"] + d["stage3"] <= cap*n
    assert d["ordinary"] == d["deep"] + d["first_only"] and d["valid"] >= d["deep"]
    assert d["fourth"] <= d["deep"] and d["won"] <= d["optional"]
    assert d["graph1"] <= d["graph0"] and d["graph3"] <= d["graph2"]
for k,changes in s["deltas"].items():
    l,r = (v[i] for i in k.split("-"))
    assert not changes["removed"] and l["ordinary"] == changes["shared"]
    assert l["ordinary"] + changes["added"] == r["ordinary"]
    if not changes["added"]:
        for a,b in (("deep","deeper"),("final","eligible"),("valid","sample"),("fourth","fourth")):
            assert l[a] - changes[b+"_lost"] + changes[b+"_gain"] == r[a]
assert not s["deltas"]["base-x"]["sample_lost"]
assert s["deltas"]["base-f"]["fourth_lost"] == 1
assert s["deltas"]["base-n"]["fourth_lost"] == 265
assert s["deltas"]["base-n"]["changed"] == 29 and s["deltas"]["base-n"]["first"] == 2
assert s["offline"]["leaves"]["raw"] == sum(a["terminals"] for a in s["actual"].values())
assert s["offline"]["proof"]["raw"] == sum(a["responses"] for a in s["actual"].values())
assert s["offline"]["checked"]["probes"] == sum(a[0] for a in s["omitted"].values())
assert sum(a[1] for a in s["omitted"].values()) == 1766
assert sum(a["charged"] for a in s["actual"].values()) == 143528
losses = []
for g, samples in s["affected"].items():
    for record in samples:
        menus = {}
        for tag, c in record.items():
            opts = c["options"]
            assert sum(c["stages"]) == sum(v[2] for v in opts) <= c["budget"]
            assert sum(o[-1] for o in opts) == 1
            assert len({o[0] for o in opts}) == len(opts)
            menus[tag] = {o[0]: o for o in opts if not o[1]}
        assert all(m.keys() == menus["base"].keys() for m in menus.values())
        if g == "optional":
            for i,a in menus["minus"].items():
                b = menus["base"][i]
                assert a[3:5] == b[3:5]
                if a[6] > b[6]:
                    assert not record["base"]["reported"]
                    losses.append(a[6]-b[6])
        else:
            assert record["base"]["draws"] <= record["x"]["draws"]
            assert all(a[3:5] == menus["x"][i][3:5] for i,a in menus["base"].items())
assert len(losses) == 7 and sum(losses) == 21
print("218 decisions, 1,821 ordinary proposals, 21 lost observations, 1,766 repaired receipts")
