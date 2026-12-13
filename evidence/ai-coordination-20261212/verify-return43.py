"""Verify the published country, movement and damage summaries without starting a game."""
from collections import Counter, defaultdict
import csv
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def read(stem):
    with (ROOT / (stem + ".tsv")).open(encoding="utf-8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def total(rows, column):
    return sum(int(r[column]) for r in rows)


def check():
    pairs = read("return43-pairs")
    historical = {(r["game"], r["country"]): r for r in read("soak42-late")}
    assert len({(r["game"], r["seat"]) for r in pairs}) == len(pairs) == 45
    assert Counter(r["sample"] for r in pairs) == dict(
        quiet_reverse=22, contact=15, no_reversal=7, reported=1)
    for r in pairs:
        old = historical[r["game"], r["country"]]
        for ix, col in [("moves", "move_cmds"), ("reverse", "reverse_next"),
                        ("attack", "attacks"), ("received", "received")]:
            assert r["historical_" + ix] == old[col]
        for phase in ("1", "2"):
            for side in ("before", "after"):
                assert 0 <= int(r[side + "_n" + phase]) <= 96
        assert r["pre_plan_rng_changed"] == r["post_plan_rng_changed"] == "0"
        assert int(r["post_accepted"]) == sum(int(r["after_" + k]) for k in ("moves", "attack", "other"))
        if r["sample"] == "reported":
            assert r["game"].startswith("g0022-") and r["country"] == "spa"
            assert (r["before_rev"], r["passage_rev"], r["after_rev"]) == ("7", "1", "0")
            continue
        assert r["passage_moves"] == r["after_moves"] and r["passage_rev"] == r["after_rev"]
        assert all(r["before_" + k] == r["after_" + k] for k in ("attack", "own", "opp"))
    sample = [r for r in pairs if r["sample"] != "reported"]
    assert len({r["game"] for r in sample}) == 22
    for side, goal in [("before", [1033, 192, 121, 458, 232, 84, 490, 1082, 6395]),
                       ("after", [990, 83, 11, 481, 198, 84, 490, 1082, 6397])]:
        metrics = [total(sample, side + "_" + k)
                   for k in ("moves", "rev", "rev_host", "toward", "away", "attack", "own", "opp")]
        assert metrics + [total(sample, side + "_n1") + total(sample, side + "_n2")] == goal
    assert [total(sample, k) for k in ("post_accepted", "after_open_sea_markers",
                                       "after_other_changes", "after_cities", "after_ports")] == [1168, 506, 46, 1, 0]
    assert sum(r["first_old"] != "same" for r in sample) == 27
    attacks = read("return43-attacks")
    assert [len(attacks), total(attacks, "own"), total(attacks, "opponent")] == [84, 490, 1082]
    returns = read("return43-returns")
    assert len(returns) == 83 and all(r["source"] == r["return_to"] != r["stop"] for r in returns)
    assert total(returns, "sea_marks") == 204 and total(returns, "other_ownership") == 0
    assert Counter(r["first"] for r in returns) == dict(oep_tactics=27, strategic_unit=56)
    assert sum(int(r["direct_attacks"]) > 0 for r in returns) == 6
    home = {(r["game"], r["seat"], r["unit"]): r for r in returns if r["category"] == "3"}
    fleet = read("return43-voyages")
    assert len(fleet) == 112 and total(fleet, "returned") == 98
    assert all(r["reason"] == "recon" and r["visible_before"] == "0" and
               r["route_capacity_hit"] == "1" and int(r["utility"]) <= 0 for r in fleet)
    voyages = defaultdict(dict)
    for r in fleet:
        key = r["game"], r["seat"], r["unit"]
        assert (r["returned"] == "1") == (key in home)
        if key in home:
            voyages[key][r["phase"]] = r
    assert len(voyages) == len(home) == 49
    same_order = 0
    for key, legs in voyages.items():
        x, y = legs["1"], legs["2"]
        assert x["source"] == y["stop"] == home[key]["source"]
        assert x["stop"] == y["source"] == home[key]["stop"]
        assert x["station"] != y["station"]
        same_order += x["order"] == y["order"]
    assert same_order == 39
    assert sum(int(r["after"]) <= 6 and r["returned"] == "1" for r in fleet) == 68
    spa = read("return43-spa")
    assert len(spa) == 42
    for version, count in [("00536af", 7), ("d9d604f", 1), ("61bdc77", 0)]:
        steps = {(r["unit"], r["phase"]): r for r in spa if r["version"] == version}
        assert len(steps) == 14
        back = 0
        for (uid, phase), x in steps.items():
            if phase == "1":
                y = steps[uid, "2"]
                back += x["from"] == y["to"] and x["to"] == y["from"] and x["to"] != x["from"]
        assert back == count
    print("45 seats, 84 attacks, 83 returns, 112 naval orders and 3 Spanish variants verified")


if __name__ == "__main__":
    check()
