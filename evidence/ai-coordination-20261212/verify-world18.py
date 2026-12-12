"""Check the published observations against each other without running the game."""
import csv
from collections import defaultdict
from pathlib import Path


def read(name):
    with Path(__file__).with_name(f"world18-{name}.tsv").open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


roles = read("roles")
assert len(roles) == 24
changes = [r for r in roles if r["old_admitted"] != r["new_admitted"]]
assert len(changes) == 5
for r in changes:
    assert (r["active"], r["new_admitted"], r["new_prep"]) == ("1", "1", "0")
    assert (r["old_nodes"], r["new_nodes"]) == ("95", "96")
for r in roles:
    assert r["old_winner"] == r["new_winner"]
    assert r["old_ordinary"] == r["new_ordinary"] == "2"

orders = {(r["mask"], r["step"]): r for r in read("orders")}
a, b = (orders[m, "11230"] for m in ("11", "10"))
for key in ("seed", "review_hash", "target_tile", "info_set_hash"):
    assert a[key] == b[key]
for step in ("11230", "11234"):
    assert "u_entry_without_sequence" in orders["11", step]["surge_events"]
plays = {(r["mask_seat28"], int(r["step"])): r for r in read("counterplay")}
for mask, step, unit in (("11", 12575, "290"), ("10", 12555, "545")):
    r = plays[mask, step]
    assert (r["actor_unit_id"], r["to_tile"], r["owner_after"], r["tile_captured"]) == (unit, "22855", "28", "1")
for mask, step, unit in (("11", 11503, "587"), ("11", 11506, "155"), ("11", 12853, "153"), ("10", 12586, "22")):
    r = plays[mask, step]
    assert r["target_unit_id"] == unit and r["defender_cleared"] == "1"

units = defaultdict(list)
for hit in read("lineage"):
    units[hit["unit_identity"]].append(hit)
assert set(units) == {"771", "812", "1565"}
for hits in units.values():
    assert len(hits) == int(hits[-1]["battles_fought"])
    assert hits[-1]["cleared"] == "1"
    for prev, curr in zip(hits, hits[1:]):
        assert prev["after"] == curr["before"] and prev["cleared"] == "0"

seats, pairs, windows = read("seats"), read("pairs"), read("window")
assert len(windows) == 6
for w in windows:
    def match(r):
        return all(w[k] == r[k] for k in ("build", "first", "last"))
    countries = {r["country"]: r for r in seats if match(r)}
    assert len(countries) == 32
    assert sum(int(r["attacks"]) for r in countries.values()) == int(w["attacks"])
    assert sum(int(r["cleared"]) for r in countries.values()) == int(w["cleared"])
    assert sum(r["defeated"] == "0" for r in countries.values()) == int(w["alive"])
    attacks, received = defaultdict(int), defaultdict(int)
    for r in filter(match, pairs):
        for source, target in (("a", "b"), ("b", "a")):
            n = int(r[source + "_hits"])
            assert int(r["rounds_both"]) <= n
            attacks[r["seat_" + source]] += n
            received[r["seat_" + target]] += n
    for country, r in countries.items():
        assert int(r["attacks"]) == attacks[country]
        assert int(r["received"]) == received[country]
late = [r for r in read("late") if r["round"] == "121" and r["sectors"]]
assert len(late) == 4 and sum(len(r["sectors"].split(",")) for r in late) == 5
assert all(int(r["occupant"]) >= 0 and r["hostile_unit"] == r["adj_open"] == r["adj_hostile"] == "0" for r in late)
print("OK: admission, plans, settlements, recruits, country totals, pair totals and late orders")
