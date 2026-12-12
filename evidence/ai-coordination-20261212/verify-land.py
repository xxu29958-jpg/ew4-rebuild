"""Consistency checks on the two archived continuations. No game policy assertions."""
import csv
from pathlib import Path


def table(name):
    with Path(__file__).with_name(name + ".tsv").open(encoding="utf-8-sig", newline="") as source:
        return list(csv.DictReader(source, delimiter="\t"))


def verify():
    old, new = table("land-hashes")
    checkpoints = {r["checkpoint"]: r["right"] for r in table("pool-checks")}
    assert old["input"] == new["input"] == checkpoints["before106.ew4save"]
    assert old["result"] == checkpoints["final.ew4save"] != new["result"]
    assert old["observer"] != new["observer"]
    prefix = {r["file"]: r for r in table("land-prefix")}
    assert len(prefix) == 7 and all(int(r["recaptured_rows"]) > 0 for r in prefix.values())
    assert prefix["commands.tsv"]["matching_prefix"] == "1405"
    assert prefix["rng.tsv"]["matching_prefix"] == "4"
    for f in ("probe/actions.tsv", "probe/settlements.tsv"):
        assert prefix[f]["matching_prefix"] == "1239"
        assert prefix[f]["old_step"] == prefix[f]["new_step"] == "6063"
    orders = [r for r in table("land-orders") if r["step"] == "6062"]
    assert len(orders) == 2
    for key in ("seed", "anchor_unit_id", "anchor_legal_count", "anchor_moves", "vis_key",
                "info_set_hash", "sector", "target_tile", "intermediate", "destination"):
        assert orders[0][key] == orders[1][key]
    for row in table("land-roles"):
        order = orders[0 if int(row["ship"]) else 1]
        assert row["chosen"] == order["lead_unit_id"] and row["anchor"] == order["anchor_unit_id"]
        assert row["target"] == order["target_tile"]
    for r in table("land-distance"):
        assert r["target"] == "8520" and r["same_target"] == "1"
        assert r["transport"] == "1" and r["terrain"] != "1"
        assert r["committed_distance"] == r["nearest_dry" if r["build"] == new["build"] else "nearest_legacy"]
    for order in orders:
        build = order["build"]
        move, shot = [r for r in table("land-actions") if r["build"] == build and r["step"] in ("6063", "6065")]
        assert move["actor"] == shot["actor"] == order["lead_unit_id"]
        assert move["from_tile"] == order["chosen_lead_tile"]
        assert move["to_tile"] == shot["from_tile"] == order["intermediate"]
        assert shot["to_tile"] == order["destination"] and move["applied"] == shot["applied"] == "1"
        stats = next(r for r in table("land-stats") if r["build"] == build)
        assert int(stats["aus_8520"]) == int(stats["wait"]) + int(stats["submitted"])
        end = {r["country"]: r for r in table("land-end") if r["build"] == build}
        assert end["aus"]["attacks"] == end["aus"]["received"] == stats["attack_options"] == "0"
        assert end["usa"]["attacks"] == stats["usa_nap"] == end["nap"]["received"]
        assert end["nap"]["attacks"] == stats["nap_usa"] == end["usa"]["received"]
        assert end["den"]["attacks"] == stats["den_pap"] and end["den"]["received"] == stats["pap_den"]
    print("Archived land, expedition and OEP comparisons verified.")


if __name__ == "__main__":
    verify()
