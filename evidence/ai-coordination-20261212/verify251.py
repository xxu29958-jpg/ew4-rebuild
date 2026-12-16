"""Check the small public ledger. Supply a local capture for the raw audit."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Checks required")
here = Path(__file__).resolve().parent
file = here / "accounts251.json"
assert hashlib.sha256(file.read_bytes().replace(b"\r\n", b"\n")).hexdigest() == (
    "156dde084f5e31e32070cda1f8f69223044c5567047477e839870b7c19cf8796")
v = json.loads(file.read_text(encoding="utf8"))
if len(sys.argv) > 1:
    raw = subprocess.check_output([sys.executable, "-I", "-B", "-S", str(here / "audit251.py"), sys.argv[1]])
    assert json.loads(raw) == v
assert v["national"] <= v["inputs"]*96 and v["inputs"] == 347
assert v["active"] == 11 and v["orders"] == 3803 and v["delegated"] == 11
_, field, advisor, general = v["shape"]
assert (field, advisor, general) == (147, 0, 315)
cross = [sum(n for j, _, _, n in v["hits"] if j == i) for i in range(3)]
assert cross == [90, 0, 5]
pairs = v["pairs"]
assert len(pairs) == 4 and sum(p["ticks"] for p in pairs) == 46
assert sum(n for _, a, b, n in v["hits"] if a != b) == sum(p["tests"] for p in pairs) == 52
assert sum(p["random"] for p in pairs) == sum(p["changed"] for p in pairs) == 2
for p in pairs:
    prev, new = p["first"]
    card, site, payer, x, y, u, w, old, fixed = p["quote"]
    assert card == 41 and site != payer and (old, fixed) == (0, 1)
    assert prev[:4] != new[:4] and new[3] == card and new[-1] == 1
    cost = new[4]-new[6], new[5]-new[7]
    assert cost == (30, 10)
    def passes(money, industry):
        return money-cost[0] >= 55 and industry-cost[1] >= 25
    assert passes(x, y) == old and passes(u, w) == fixed
    left, right = p["arms"]
    for key in ("cash", "force"):
        assert left[key][0] == right[key][0]
    for a in p["arms"]:
        turns, nodes = a["review"]
        assert 0 <= nodes <= turns * 96
        assert len(a["mission"]) == 4 and all(t > 0 for t in a["timing"])
    print(p["round"], left["country"], *(a["force"][1] for a in p["arms"]),
          *(a["combat"][2:] for a in p["arms"]))
assert sum(a["steps"] for p in pairs for a in p["arms"]) == 42659
print("Paired accounting OK")
