"""Check the public arithmetic and run signatures; needs no saves."""

from pathlib import Path
from hashlib import sha256
import json

if not __debug__:
    raise RuntimeError("run without -O")
here = Path(__file__).resolve().parent
p = here / "links229.json"


def digest(src):
    return sha256(src.read_bytes()).hexdigest()


assert digest(p) == "e110634d6fd11b70fc5ea6da84565df667fc4889614b667ab5e981704cc19f85"
data = json.loads(p.read_bytes())
studies = data["studies"]


def logical(path):
    return sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


root = here.parents[1]
assert logical(here / "compare229.cpp") == studies["hashes"][1]
assert logical(root / "src/algorithms/conditional_paths.hpp") == studies["hashes"][2]
for tag in ("open", "withheld"):
    for case in studies[tag].values():
        assert case["reached"] + case["absent"] == case["labels"]
        assert case["ties"] <= case["witnesses"] - case["reached"]
        assert case["witnesses"] <= case["arc_lanes"]
        assert case["changed_top"] <= case["choices"]
a, b = studies["withheld"]["graphs"], studies["withheld"]["traffic"]
assert a["graphs"] == 8192 and b["graphs"] == 256 * 4 * 10
assert a["labels"] + b["labels"] == 5742753
assert a["arc_lanes"] + b["arc_lanes"] == 16305949
assert b["roads"] + b["accessible"] + b["missed"] == b["labels"]
assert b["graphs"] * 31 == b["choices"] and b["roads"] == b["graphs"] * 10 and 0 < b["longer"] <= b["accessible"]
assert a["marginal_only"] > 0 and a["bad_sentinel"] > 0 and len(set(studies["faults"])) == 10
s = data["suites"]


def total(key):
    return sum(r[key] for r in s.values())


assert [s[x]["inputs"] for x in ("development", "hold", "prior")] == [401, 36, 51]
assert total("targets") == 60 and total("inputs_with_targets") == 54
assert total("old_queries") == 876 and total("conditions") == 1368
assert total("differing_costs") == 69 and total("changed_controls") == 5
assert total("discovery_vs_minimum") == total("different_from_full") == 0
assert total("multiword") == 6 and total("nominated") == 4
assert total("inputs") + 2 * total("conditions") == 3224
assert data["root"]["events"] == {"root": 47, "option": 499, "sector": 238}
assert data["root"]["pairs"] == 98 and data["root"]["submitted"] == 79 and data["root"]["nodes"] == 96
r = {v["home"]: v for v in data["continuations"]["records"]}
assert all(v["peak"] <= 96 and v["commands"] <= v["ticks"] for v in r.values())
assert sum(v["commands"] for v in r.values()) == 1231 and sum(v["reviews"] for v in r.values()) == 80
assert sum(v["ticks"] for v in r.values()) == 4486
assert r["por"]["chosen"] in r["por"]["with_link"] and r["por"]["subject"]["leave"][5:7] == [3, -1]
assert r["gbr"]["chosen"] not in r["gbr"]["with_link"] and r["gbr"]["subject"]["leave"][5:7] == [0, 2]
assert r["rus"]["subject"]["leave"][5:7] == [0, 7] and r["rus"]["subject"]["stop"] is None
assert r["pap"]["chosen"] is None and r["pap"]["subject"]["initial"][7] == 0
assert data["timings"]["before"][0] == data["timings"]["after"][0] == 540
print("OK: 5742753 labels, 1368 projections, 98 paired decisions, 1231 handover commands")
