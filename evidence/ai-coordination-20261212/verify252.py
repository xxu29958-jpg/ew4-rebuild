"""Audit the public histograms and run the hand-computable interface tests."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Checks required")
here = Path(__file__).resolve().parent
raw = (here/"channels252.json").read_bytes().replace(b"\r\n", b"\n")
assert hashlib.sha256(raw).hexdigest() == "48061b42e5a562e7e27b30ab92c6791b152f5bf2310e18cbd87415e14128d552"
record = json.loads(raw)
for row in record["tests"]:
    assert sum(row["minimum "+str(k)] for k in [1,2,3,4,5,None]) == row["minimum"]
    assert row["max transitions"] <= 96
    for prefix in ("complete","partial"):
        n = row[prefix]
        roots = row[prefix+" roots"]
        assert n <= roots <= 2*n
        assert sum(v for k,v in row.items() if k.startswith(prefix+" restricted ")) == roots
        assert sum(v for k,v in row.items() if k.startswith(prefix+" joint ") and "attempts" not in k) == roots-n
        assert row[prefix+" transitions"] <= 96*n
for name in ("initial","next","combined"):
    data = record[name]
    assert data["winner"]["count"] == data["inputs"]
    assert data["nodes"] <= 96*data["inputs"]
    for field in ("winner","roots"):
        part = data[field]
        n = part["count"]
        assert sum(part["signals"].values()) == n and "precondition" not in part["signals"]
        assert all(sum(h.values()) == n for h in part["status"]+list(part["differences"].values()))
        for key in ("pre/null", "local/pre", "shared/local", "oracle/shared"):
            assert min(map(int,part["differences"][key])) >= 0
    assert not any(v for k,v in data["lost"].items() if k != "null")
combined = record["combined"]
assert combined["inputs"] == 288 and combined["active"] == 68 and combined["nodes"] == 26860
assert combined["roots"]["count"] == 748 and combined["roots"]["draws"] == 4340
assert [s.get("unresolved", 0) for s in combined["roots"]["status"]] == [18,5,4]
assert [s.get("unresolved", 0) for s in combined["winner"]["status"]] == [8,3,2]
observations = record["cost"]["gaps"]
assert sorted(e["cost"]["local"] for e in observations if "local" in e["cost"]) == [1,1,2,2,5]
for k in ("pre","named","order","order_all","local","local_all","shared"):
    n = sum(case["cost"].get(k,0) > 0 for case in observations)
    assert n == combined["failed"].get(k,0)
    assert all(0 <= t["least_loss_at_original_choice"][k] <= t["cost"][k] for t in observations if k in t["cost"])
for row in record["relay"]:
    assert row["paid"] <= 96*row["cases"]
    assert row["incompatible 0"] >= row["incompatible 1"] >= row["incompatible 2"] == 0
assert sum(r["cases"] for r in record["relay"]) == 320
assert sum(r["incompatible 1"] for r in record["relay"]) == 41
assert record["traced"]["nonidle draws"] == 80
assert record["traced"]["roots"] == 66 and record["traced"]["four reviews"] == 17
subprocess.run([sys.executable,"-I","-B","-S",str(here.parents[1]/"tests/portable_channels.py")],check=True)
print("Verified signal capacity, opportunity cost, archived decisions and conditional outcomes")
