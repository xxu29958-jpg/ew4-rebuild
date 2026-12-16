"""Check the public summary."""
from pathlib import Path
import json
import sys

if not __debug__:
    raise RuntimeError("assertions required")

here = Path(__file__).resolve().parent
data = json.loads((here/"ordinary245.json").read_text("utf8"))
old, near, future = (data[k] for k in ("older","near","future"))
for group in (old,near,future):
    for arm in group.values():
        p, w = arm["added"], arm["work"]
        assert arm["logs"] == 11
        assert 0 < w["nodes"] <= 96*w["reviews"]
        assert 0 < w["exchanges"] <= w["commands"] < w["steps"]
        assert p["placed"] <= p["attempts"] and p["above"] >= p["excess"]
        assert p["battles"] == p["actor"]+p["victim"]
        assert p["count"] <= arm["total"]["served"] <= arm["total"]["hires"]
        assert arm["repeats"]["turns"]+arm["repeats"]["subsequent"] == arm["total"]["above"]
assert [old[k]["total"]["hires"] for k in ("base","regular","admit")] == [1007,4319,4697]
assert old["regular"]["repeats"]["maximum"] == 36
assert [near[k]["total"]["served"] for k in ("base","pass")] == [136,134]
assert near["pass"]["added"]["placed"] == 434 and near["pass"]["added"]["count"] == 15
assert future["pass"]["added"]["placed"] == 732 and future["pass"]["added"]["captures"] == 12
trace = data["followed"]
assert trace["before"]+trace["late_new"] <= trace["served"] <= trace["bought"]
assert trace["late_units"] <= trace["late_hits"] and trace["late_british"] <= trace["british"]
assert data["linked"]["full_rounds"] == 116 and data["fresh"]["full_rounds"] == 48
assert [data["linked"][k]["early_loss"] for k in ("base","pass")] == [1,1]
assert [data["fresh"][k]["player"]["cities"] for k in ("base","pass")] == [35,29]
print("245 receipts checked")
