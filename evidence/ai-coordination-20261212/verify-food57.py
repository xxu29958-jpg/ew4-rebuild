"""Verify the published joins and samples; the game and full logs are not inputs."""
from collections import Counter
from pathlib import Path
import csv
import re

ROOT = Path(__file__).resolve().parent


def table(name):
    with (ROOT / (name + ".tsv")).open(encoding="utf8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def key(row):
    return row["game"], int(row["seat"])


def by_seat(rows):
    ans = {key(r): r for r in rows}
    assert len(ans) == len(rows)
    return ans


def check():
    archive = by_seat([r for r in table("renew56-seats") if r["arm"] == "new"])
    supply = by_seat(table("food57-income"))
    history = by_seat(table("food57-history"))
    sites = table("food57-sites")
    samples = table("food57-windows")
    events = table("food57-events")
    hashes = table("food57-files")
    control = ("g0022-0-2302638773", 4)
    shortage = {k for k in archive if archive[k]["food_before"] == "0" and archive[k]["food"] == "0"}
    assert len(shortage) == 31 and set(supply) == shortage | {control}
    assert len({g for g, _ in supply}) == 19
    assert len(sites) == len({(key(r), r["tile"]) for r in sites}) == 425
    assert {key(r) for r in sites} == set(supply)
    assert len(history) == 4 and set(history) == {k for k, r in supply.items() if int(r["panic"])}
    assert len(hashes) == 20 and all(re.fullmatch(r"[a-f0-9]{64}", r["sha256"]) for r in hashes)
    assert {(r["game"], r["file"]) for r in hashes} == {
        (g, n) for g, _ in history for n in ("commands", "rounds", "country-turns", "exchanges", "cities")}
    assert len(events) == 305 and len(samples) == 86
    assert {key(r) for r in samples} == {key(r) for r in events} == set(history)

    for k, s in supply.items():
        comp = archive[k]
        for a, b in (("before", "food_before"), ("food", "food"), ("pressure", "pressure"),
                     ("units", "troops"), ("panic", "broken")):
            assert s[a] == comp[b]
        rows = [r for r in sites if key(r) == k]
        assert int(s["income"]) == 18 + sum(int(t["food"]) for t in rows)
        assert s["admin"] == "3" and s["tech"] == "0"
        assert int(s["food"]) == int(s["before"]) + int(s["income"]) - int(s["paid"])
        assert int(s["paid"]) == min(int(s["before"]) + int(s["income"]), int(s["upkeep"]))
        for name, kind in (("cities", "0"), ("farms", "4")):
            assert int(s[name]) == sum(t["type"] == kind for t in rows)
        assert int(s["markets"]) == sum(int(t["market"]) for t in rows)
        if k == control:
            assert (s["source"], s["card"]) == (comp["from"], comp["card"]) == ("2073", "3")
            assert comp["cmd"] == "13" and comp["ok"] == "1"
            assert (s["affordable"], s["spent"], s["stock_change"]) == ("4", "150", "250")
            continue
        assert s["kind"] == "-1" and all(s[f] == "0" for f in (
            "markets", "affordable", "improve", "repair_gain", "develop", "stock_change", "spent"))
        assert all(t["can_develop"] == t["repair_gain"] == t["can_upgrade"] == "0" for t in rows)
        assert all((t["level"], t["food"]) == ("3", "60") for t in rows if t["type"] == "4")
        if k in history:
            assert s["units"] == s["panic"] and s["money"] == s["industry"] == "9999"
            assert s["income"] == s["paid"] == "18" and 4 * int(s["paid"]) < int(s["upkeep"])
            assert all((t["type"], t["level"], t["facility"]) == ("0", "6", "0") for t in rows)

    assert sum(int(supply[k]["farms"]) for k in shortage) == 54
    assert Counter(int(supply[k]["pressure"]) for k in shortage) == {0: 1, 1: 23, 2: 2, 3: 1, 4: 4}
    assert Counter(int(archive[k]["cmd"]) for k in shortage) == {-1: 29, 1: 2}
    assert sum(int(supply[k]["units"]) for k in history) == 61
    assert sum(int(supply[k]["cities"]) for k in history) == 31
    assert sorted(int(r["silent_rounds"]) for r in history.values()) == [305, 721, 728, 906]

    for k, h in history.items():
        w = {int(r["round"]): r for r in samples if key(r) == k}
        e = [r for r in events if key(r) == k]
        own = [r for r in e if int(r["who"]) == k[1]]
        for name, field in (("last_stock", "stock"), ("last_port_opening", "ports")):
            end = int(h[name])
            assert int(w[end][field]) > 0 and w[end + 1][field] == "0"
            assert all(t <= end or v[field] == "0" for t, v in w.items())
        assert int(h["last_command"]) + int(h["silent_rounds"]) == int(h["final"]) - 1 == 999
        assert int(w[int(h["last_command"])]["cmd"]) > 0
        assert all(v["cmd"] == "0" for t, v in w.items() if t > int(h["last_command"]))
        assert h["trades_after_port"] == "0"
        assert any(v["step"] == h["trade_step"] and v["round"] == h["last_trade"]
                   and v["kind"] == "buy" and v["origin"] == h["market"] == v["target"] for v in own)
        assert any(v["step"] == h["command_step"] and v["round"] == h["last_command"] for v in own)
        assert any(v["round"] == h["last_march"] and v["kind"] == "move" for v in own)
        assert any(v["round"] == h["last_attack"] and v["kind"] == "attack" for v in own)
        assert int(h["last_march"]) <= int(h["last_stock"])
    print("32 seats, 425 sites, 4 campaign extracts, 86 round samples, 305 events verified")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without -O")
    check()
