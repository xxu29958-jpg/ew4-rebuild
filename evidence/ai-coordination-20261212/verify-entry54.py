"""Audit the archived arrival windows. No game, no private logs, no external packages."""
from collections import Counter
from pathlib import Path
import csv
import re

HERE = Path(__file__).resolve().parent


def read(p, name):
    with (p / (name + ".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def cells(r, names):
    return tuple(r[k] for k in names.split())


def summarize(cases, folder):
    results = []
    anchors, combat, cities, orders, files = (
        read(folder, "entry54-" + tag) for tag in ("turns", "combat", "cities", "orders", "files"))
    assert len({(f["game"], f["file"]) for f in files}) == len(files) == 45
    assert {f["game"] for f in files} == {c["game"] for c in cases}
    assert all(int(f["size"]) > 0 and re.fullmatch("[0-9a-f]{64}", f["sha256"]) for f in files)
    assert [len(x) for x in (anchors, combat, cities, orders)] == [70, 50, 14, 112]
    keys = {c["game"][:5] + "-r" + c["round"] for c in cases}
    assert len(keys) == len(cases) == 10
    for table in (anchors, combat, cities, orders):
        assert {x["key"] for x in table} == keys
        if table is not anchors:
            assert len({cells(z, "key step") for z in table}) == len(table)

    for case in cases:
        k = case["game"][:5] + "-r" + case["round"]
        own, city, land, front, reserve = cells(case, "seat city landing vanguard reserve")
        t = [x for x in anchors if x["key"] == k]
        assert [int(x["delta"]) for x in t] == list(range(7))
        assert all(x["seat"] == own and int(x["round"]) == int(case["round"])+i for i, x in enumerate(t))
        assert all(int(x["first_step"]) < int(x["next_step"]) for x in t)
        assert all(int(x["next_step"]) < int(y["first_step"]) for x, y in zip(t, t[1:]))
        begin, end = int(t[0]["first_step"]), int(t[-1]["first_step"])
        settled = int(case["settled"])
        assert int(case["submitted"]) + 1 == settled and case["unit"] == reserve != front
        assert begin < settled <= int(t[0]["next_step"]) < end and case["phase"] == "applied"

        city_log = [x for x in cities if x["key"] == k]
        first = city_log[0]
        assert first["tile"] == city and first["round"] == case["round"] and first["new_seat"] == own
        for x, y in zip(city_log, city_log[1:]):
            assert int(x["step"]) < int(y["step"]) and y["tile"] == city
            assert x["new_seat"] == y["previous_seat"] and x["round"] == y["held_since"]
        transfer = int(first["step"])
        cmds = {int(x["step"]): x for x in orders if x["key"] == k}
        assert cells(cmds[settled], "seat kind source target") == (own, "1", case["source"], land)
        assert cells(cmds[transfer], "seat kind target") == (own, "1", city)
        fights = [x for x in combat if x["key"] == k]
        assert [int(x["step"]) for x in fights] == sorted(s for s, c in cmds.items() if c["kind"] in ("3", "10", "attack", "steady_attack"))
        for f in fights:
            s = int(f["step"])
            assert begin < s <= end
            assert f["applied"] == "1" and cells(f, "seat source target") == cells(cmds[s], "seat source target")
            assert {city, land}.intersection(cells(f, "source target")) or {front, reserve}.intersection(cells(f, "actor victim"))
            assert all(0 <= int(f[p + "_loss"]) <= int(f[p + "_hp"]) for p in ("actor", "victim"))
            if f["actor"] in (front, reserve):
                assert f["seat"] == own
            if f["victim"] in (front, reserve):
                assert f["defender"] == own

        before = [x for x in fights if int(x["step"]) < transfer and x["target"] == city]
        last = before[-1]
        assert last["actor"] == front and last["victim_hp"] == last["victim_loss"] != "0"
        assert last["defender"] == first["previous_seat"]
        assert not any(transfer <= int(x["step"]) <= settled for x in fights)
        if case["role"] == "screen":
            assert transfer < settled and city != land
            assert cmds[transfer]["source"] == land == last["source"]
            assert cmds[transfer]["unit_cat"] == "cav"
        else:
            assert case["role"] == "capture" and transfer == settled and city == land
        after = [r for r in fights if int(r["step"]) > settled]
        objective = [x for x in after if x["target"] == city]
        active = [x for x in after if x["actor"] == reserve]
        hit = [x for x in after if x["victim"] == reserve]
        dead = [x for x in hit if x["victim_hp"] == x["victim_loss"]]
        assert not any(x["actor_hp"] == x["actor_loss"] for x in active)
        if dead:
            assert len(dead) == 1 and not any(int(x["step"]) > int(dead[0]["step"]) for x in active + hit)
        result = dict(key=k, round=case["round"], seat=own, previous=first["previous_seat"], city=city,
                      role=case["role"], front=front, reserve=reserve, landing=land,
                      front_ko=last["step"], transfer=transfer, arrived=settled, entry_sector=case["sector"],
                      unit_sector=cmds[settled]["sector"], prior_target_attacks=len(before))
        for i in (1, 3, 5, 6):
            stop = int(t[i]["first_step"])
            result["retained" + str(i)] = int(all(int(x["step"]) > stop for x in city_log[1:]))
            result["combat" + str(i)] = sum(int(x["step"]) <= stop for x in after)
        nxt = city_log[1] if len(city_log) > 1 else {}
        result.update(target_in=len(objective), reserve_out=len(active), reserve_in=len(hit),
                      reserve_out_damage=sum(int(x["victim_loss"]) for x in active),
                      reserve_in_damage=sum(int(x["victim_loss"]) for x in hit),
                      reserve_counter_loss=sum(int(x["actor_loss"]) for x in active),
                      reserve_falls=dead[0]["step"] if dead else "-",
                      next_transfer=nxt.get("round", "-"), next_owner=nxt.get("new_seat", "-"))
        results.append(result)
    return results


def check(rows):
    assert Counter(r["role"] for r in rows) == {"screen": 5, "capture": 5}
    total = lambda k: sum(int(r[k]) for r in rows)
    assert [total("retained" + i) for i in "1356"] == [10, 10, 9, 9]
    assert total("prior_target_attacks") == 15 and total("combat6") == 35
    assert total("target_in") == 7 and total("reserve_out") == 6 and total("reserve_in") == 10
    assert sum(r["combat6"] > 0 for r in rows) == 5
    assert sum(r["entry_sector"] != r["unit_sector"] for r in rows) == 3
    assert [r["reserve_falls"] for r in rows if r["reserve_falls"] != "-"] == ["5923", "9999"]
    assert [(r["key"], r["next_transfer"]) for r in rows if r["next_transfer"] != "-"] == [
        ("g0022-r21", "42"), ("g0059-r4", "9")]
    print("f07076c | 10 arrivals, 5 capture / 5 screen | first 1, 3, 5, 6 own-seat windows: 10, 10, 9, 9")
    print("15 attacks through clearance | 35 linked attacks after entry | 6 by reserve, 10 against reserve")


if __name__ == "__main__":
    assert __debug__
    cases = read(HERE, "soak42-entries")
    stats = summarize(cases, HERE)
    check(stats)
    assert [{k: str(v) for k, v in x.items()} for x in stats] == read(HERE, "entry54-windows")
