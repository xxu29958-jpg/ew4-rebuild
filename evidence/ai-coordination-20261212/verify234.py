"""Reconcile the archived country groups and charges without replaying any games."""
from collections import Counter
import json
from pathlib import Path

if not __debug__:
    raise RuntimeError("enable assertions")
a = json.loads(Path(__file__).with_name("redirect234.json").read_bytes())
bills = a["study"]
failed = bills["bounded.json"]
assert failed["code"] and failed["stderr"]
assert all(not v["code"] and not v["stderr"] for k,v in bills.items() if k != "bounded.json")
scratch = bills["exact.json"]["results"]
time = scratch["timed"]
assert time["valid"]+time["rejected"] == 8*time["instances"] == time["sets"]
compute = scratch["compute"]
assert compute["short_complete"] + compute["short_loss"] <= compute["instances"]
assert compute["grid_complete"] + compute["grid_loss"] <= compute["instances"]
assert compute["peak"] <= 4 and compute["spends"] == compute["gains"]

s = bills["ledger.json"]["results"]
receipts = s["receipts"]
shift = s["open_minus_restricted"]
categories = ("unrecorded","unavailable","not_proposed","unpaired","rerouted","retained")
assert sum(receipts[k] for k in categories) == receipts["reviews"] == receipts["sessions"]*8
assert receipts["rerouted"] == sum(shift[k] for k in ("gain","loss","tie"))
assert receipts["quotes"] == 216*receipts["reviews"]
assert receipts["arrivals"] == receipts["assignments"]+receipts["inherited"]
assert receipts["arrivals"] == sum(receipts[k] for k in ("served","late","beaten"))
assert receipts["peak"] <= 96 and receipts["nodes"] <= receipts["plans"]*receipts["peak"]
assert receipts["plans"] + receipts["rerouted"] == receipts["accepted"]
for side in ("chooser","other"):
    assert shift[side+"_profit"] == shift[side+"_earned"]-shift[side+"_paid"]
assert receipts["affected"] <= receipts["rerouted"] and shift["changed_reply"] <= receipts["rerouted"]

src = bills["orders.json"]["results"]
cohorts = src["cohorts"]
assert sum(k["sessions"] for k in cohorts.values()) == 78
assert all(k["at61"] <= k["sessions"] for k in cohorts.values())
assert len({(k["group"],k["focal"]) for k in src["games"]}) == len(src["games"]) == 8
assert len({k["group"] for k in src["games"]}) == 4
total = Counter()
for game in src["games"]:
    d = Counter(game["stats"])
    assert d["assignments"] == d["command"] + d["wait_only"] + d["unseen"]
    assert d["linked"] == d["command"] == d["matched"] + d["aligned_front"]
    assert d["carried"] == d["retained"] + d["changed"]
    assert d["changed"] <= d["carried"] <= d["assignments"]
    assert d["cross_arrival"] <= d["cross_moved"] <= d["cross_order"] == d["cross_matched"]
    assert d["cross_goal"] <= d["different_sector"] <= d["changed"]
    assert d["multi_assigned"] <= d["multi"] <= d["reviews"]
    total.update(d)
print("Timeline sets",time["sets"],"test schedules",compute["trees"],"decision points",receipts["reviews"])
print("French allocations",dict(total))
