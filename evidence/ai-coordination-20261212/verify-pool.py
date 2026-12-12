"""Check the archived 2a3db7a evidence only. No expected move for a new game."""
from collections import Counter
from pathlib import Path
import csv


def rows(name):
    path = Path(__file__).with_name(f"pool-{name}.tsv")
    with path.open(encoding="utf-8-sig", newline="") as source:
        return list(csv.DictReader(source, delimiter="\t"))


def check_archive():
    checks = {r["checkpoint"]: r for r in rows("checks")}
    assert len(checks) == 7
    for name, r in checks.items():
        expected = name in {"initial.ew4save", "pre8.ew4save", "pre12.ew4save"}
        assert (r["left"] == r["right"]) == bool(int(r["equal"])) == expected
    first = {r["file"]: r for r in rows("first")}
    for filename, n in (("commands.tsv", 14145), ("probe/settlements.tsv", 11533), ("rng.tsv", 37)):
        assert int(first[filename]["matching_prefix"]) == n
    old, new = "fbd4412", "2a3db7a"
    donors = {(r["revision"], r["round"]): r for r in rows("aid")}
    merit = {(r["revision"], r["round"]): r for r in rows("merit")}
    stocks = {(r["revision"], r["round"]): r for r in rows("transfer") if r["seat"] == "6"}
    assert set(donors) == {(old, "36"), (new, "36"), (old, "37")}
    for build in (old, new):
        for turn in ("36", "37"):
            key = build, turn
            assert stocks[key]["cities"] == "0"
            assert stocks[key]["units"] == str(int(turn == "36"))
            assert stocks[key]["defeated"] == str(int(turn == "37"))
            assert int(merit[key]["merit"]) == 12 * int(key in donors)
            assert int(merit[key]["occurrences"]) == int(key in donors)
            if key in donors:
                r = donors[key]
                assert (r["donor"], r["recipient"], r["gold"], r["industry"]) == ("7", "6", "34", "12")
        for field, amount in (("gold", 34), ("industry", 12)):
            change = int(stocks[build, "38"][field]) - int(stocks[build, "37"][field])
            assert change == (amount if build == old else 0)
    for r in rows("landing"):
        cmd = first["commands.tsv"]["left" if r["revision"] == old else "right"].split("/")
        assert cmd[1] == "47592" and cmd[4:6] == [r["source"], r["destination"]]
    top = {r["signature"] for r in rows("final") if r["round"] == "70"}
    order = [r for r in rows("generation") if r["round"] == "70"]
    assert top <= {r["signature"] for r in order if r["sort_pass"] == "6" and r["active_key"] == "-"}
    attack = [r for r in order if r["signature"] == "1438797543860415541"]
    assert len(attack) == 1 and attack[0]["zero_based_rank"] == "4" and attack[0]["active_key"] == "273,"
    assert sum(r["target_unit_id"] == "1497" for r in rows("actions")) >= 4
    metrics = {(r["build"], r["window"]): r for r in rows("metrics")}
    battles = rows("aus-den")
    for build, strength, cities, zero, pairs in (
            (old, 2466, 20, 20, [(26, 72), (31, 172), (49, 62)]),
            (new, 3173, 20, 0, [(53, 33), (38, 39), (0, 0)])):
        m = metrics[build, "120"]
        assert (int(m["strength"]), int(m["cities"]), int(m["food_zero"])) == (strength, cities, zero)
        by_side = {(r["start"], r["side"]): r for r in battles if r["build"] == build}
        for start, pair in zip(("69", "81", "106"), pairs):
            assert tuple(int(by_side[start, s]["hits_on_other"]) for s in ("aus", "den")) == pair
        for end in ("40", "120"):
            sample = [r for r in by_side.values() if r["end"] == end and r["side"] == "aus"]
            assert len(sample) == 1
            assert sample[0]["strength_after"] == metrics[build, end]["strength"]
            assert sample[0]["cities_end"] == metrics[build, end]["cities"]
    latest = next(r for r in rows("world") if r["revision"] == new)
    assert latest["last_aus_attack"] == latest["last_attack_on_aus"] == "88"
    assert latest["late_den_attacks"] == latest["late_den_vs_pap"] == "33"
    assert [r["new_status"] for r in rows("pact") if "15" in (r["actor_a"], r["actor_b"])] == [
        "truce", "neutral", "military_access"]
    fronts = {r["sector"] for r in rows("front") if r["chosen_target"] == "8520"}
    assert fronts == {"5", "6", "12"}
    late = rows("late")
    assert len(late) == 260 and sum(r["disposition"] == "ai_wait_applied" for r in late) == 247
    assert all(not r["attack_tiles"] and r["target_tile"] == "8520" for r in late)
    final = [r for r in late if r["round"] == "120"]
    assert len(final) == 18 and all(r["disposition"] == "ai_wait_applied" for r in final)
    assert sum(bool(r["move_tiles"]) for r in final) == 15
    for turn in ("106", "121"):
        ring = [r for r in rows("ring") if r["round"] == turn and int(r["distance"]) <= 1]
        assert len({r["tile"] for r in ring}) == 7
        assert all(int(r["visible"]) and int(r["unit"]) and r["unit_hostile"] == "0" for r in ring)
        city = next(r for r in ring if r["tile"] == "8520")
        assert city["hostile"] == "1" and city["owner"] == "0" and city["guest"] == "5"
        units = [r for r in rows("routes") if r["round"] == turn]
        assert len({r["unit"] for r in units}) == 40
        assert all(r["eta12"] == r["eta24"] == "99" for r in units)


def verify():
    check_archive()
    pools = rows("replay")
    assert len(pools) == 10
    assert all({"7", "8"} == {r["cap"] for r in pools if r["step"] == step}
               for step in {r["step"] for r in pools})
    for row in pools:
        assert row["ordinary"] == row["supplied_width_after"]
        assert row["choice_generated"] == row["choice_supplied_after"]
        assert row["nodes_generated"] == row["nodes_supplied_after"]
        assert row["equal_after"] == row["batch_equal_after"] == "1"
        assert row["preparations"] == row["worlds"] == "1"
    national = rows("national")
    assert len(national) == 12 and len({r["checkpoint_sha256"] for r in national}) == 12
    for row in national:
        assert row["same_orders"] == row["same_state"] == "1"
        assert max(int(row[x]) for x in ("nodes_G", "nodes_GU")) <= 96
    for event in ("g_field", "u_considered"):
        for speed in ("normal", "fast"):
            paired = [r for r in rows("client") if r["speed"] == speed and r["event"] == event]
            assert {r["platform"] for r in paired} == {"Windows", "Android"}
            assert len({r["seats"] for r in paired}) == 1
            for r in paired:
                assert r["mask"] == "3" and len(set(r["seats"].split(","))) == int(r["count"])
    early = {(r["signature"], r["anchor_slot"]) for r in rows("generation")
             if r["round"] == "70" and r["sort_pass"] == "1"}
    deep = [r for r in rows("final") if r["round"] == "70"]
    alt = [r for r in rows("anchor") if r["round"] == "70" and r["degrades"] == "0"]
    best = max(alt, key=lambda r: int(r["rank"]))
    assert ("1438797543860415541", best["slot"]) in early
    assert int(best["rank"]) > max(int(r["rank"]) for r in deep)
    assert len({r["signature"] for r in deep}) == 4 and len({r["anchor_slot"] for r in deep}) == 1
    attack = [r for r in rows("effect") if r["actor"] == "1497" and r["attack_applied"] == "1"]
    assert len(attack) == 1 and attack[0]["to_tile"] == best["attack"]
    replies = Counter(r["one_slot"] for r in rows("effect")
                      if r["target"] == "1497" and r["attack_applied"] == "1")
    assert replies == {"0": 4, "1": 2}
    before, after = rows("landing")
    assert before["move_tiles"] == after["move_tiles"] and before["destination"] != after["destination"]
    assert all(r["applied"] == "1" and r["destination"] in r["move_tiles"].split(",")
               for r in (before, after))
    print("Archived comparisons verified.", len(pools), "matched pools,", len(national), "national pairs.")


if __name__ == "__main__":
    verify()
