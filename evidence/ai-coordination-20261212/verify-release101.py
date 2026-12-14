"""Check handovers, timings, step coverage and optional installed-client equivalents."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import json
import re
import sys
import zipfile

HERE = Path(__file__).resolve().parent
BUILD = "cdc7867bcabd680e7353d2c5477e1205e801d74c"


def load(name):
    with (HERE / ("release101-" + name + ".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t", strict=True))


def inputs(root):
    cfg = json.loads((HERE / "release101-build.json").read_text(encoding="utf8"))
    assert cfg["head"] == BUILD and cfg["signed_package_verified"]
    assert cfg["config"] == dict(enhanced_GU="11", comparison_nodes=96, save_version=29)
    assert not cfg["physical_phone_verified"] and not cfg["long_run_includes_this_revision"]
    assert cfg["old_release_input_equal"] == [True, False] and cfg["old_release_state_equal"] == [False, False]
    assert cfg["source_hashes"] == 648 and cfg["native_dependencies_per_abi"] == 220
    assert cfg["calibrated_model_source_sha256"] == "3addc430e3217b5f875cc95c56a1988b7664a71e422981fcbfac1bcdc2ef35bb"
    assert cfg["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"] == cfg["android"]["loaded_arm64"]
    assert cfg["android"]["signed_apk_on_device"] == cfg["sha256"]["1805-Android.apk"]
    assert cfg["windows"]["process_image"] == cfg["sha256"]["1805-Windows/TheaterDesk.exe"]
    for system in ("android", "windows"):
        assert len(set(cfg[system + "_processes"])) == 2
    events, checks, saves = load("events"), load("checks"), load("saves")
    assert [int(x["sequence"]) for x in events] == list(range(1, 90))
    assert all(x["mask"] == "3" for x in events)
    assert Counter(x["event"] for x in events) == cfg["load_events"] == {"u_considered": 64, "g_field": 25}
    assert Counter(x["mode"] for x in events) == cfg["paired_modes"] == {"normal": 43, "fast": 46}
    for mode in ("normal", "fast"):
        assert sorted(int(x["seat"]) for x in events if x["mode"] == mode and
                      x["event"] == "u_considered") == list(range(32))
    assert len(saves) == len({x["source"] for x in saves}) == 11
    assert all(x["version"] == "29" and re.fullmatch("[0-9a-f]{64}", x["sha256"]) for x in saves)
    assert len(checks) == 7 and sum(x["raw_equal"] == "before_match=1" for x in checks) == 4
    for x in checks:
        assert x["decoded_round"] == "R=" + x["round"] and x["seat"] == "seat=2" and x["version"] == "v=29"
        assert (x["raw_equal"] == "before_match=0") == (x["prompt"] == "prompt=1")
        assert all(x[k].endswith("=1") for k in ("game_state", "position", "turn", "battle_rng",
                                                "platform_rng", "strategy_rng"))
    tiles = {(r["phase"], r["tile"]): r for r in load("tiles")}
    assert len(tiles) == 12 and "59/90" in tiles["before", "7015"]["text"]
    assert "空地" in tiles["after", "7015"]["text"] and tiles["after", "7015"]["owner"] == "2"
    assert "244/290" in tiles["after", "7230"]["text"]
    if root is None:
        return
    for name in ("checks.tsv", "saves.tsv", "events.tsv", "build.json"):
        assert (root / name).read_bytes() == (HERE / ("release101-" + name)).read_bytes()
    for name, expected in cfg["sha256"].items():
        with (root / name).open("rb") as f:
            assert hashlib.file_digest(f, "sha256").hexdigest() == expected
    with zipfile.ZipFile(root / "1805-Windows.zip") as z:
        assert sorted(z.namelist()) == sorted(k for k in cfg["sha256"] if k.startswith("1805-Windows/"))
        for k in z.namelist():
            assert hashlib.sha256(z.read(k)).hexdigest() == cfg["sha256"][k]
    with zipfile.ZipFile(root / "1805-Android.apk") as z:
        assert set(k for k in z.namelist() if k.endswith(".so")) == set(cfg["android"]["libraries"])
        for k, digest in cfg["android"]["libraries"].items():
            assert hashlib.sha256(z.read(k)).hexdigest() == digest


def combat(issued):
    contacts = [r for r in issued if r["command"] in ("3", "10")]
    prior = defaultdict(set)
    linked = 0
    for r in contacts:
        a, b = r["seat"], r["opp_country"]
        assert b != "-1" and a != b and r["opp_id"] != "0"
        pair = {r["unit"], r["opp_id"]}
        linked += int(bool(pair & prior.get((a, b), set())))
        prior[b, a].update(pair)
    mutual = sum((b, a) in prior for a, b in prior) // 2
    return (len(issued), len(contacts), mutual, linked, sum(int(x["self_loss"]) > 0 for x in contacts),
            sum(int(x["self_loss"]) for x in contacts), sum(int(x["other_loss"]) for x in contacts))


def verify():
    reviews, orders, steps = map(load, ("reviews", "directives", "steps"))
    assert len(reviews) == 64 and len(orders) == 151 and len(steps) == 1204
    rounds = defaultdict(list)
    accepted = {}
    for index, summary in enumerate(load("runs"), 1):
        def cycle(seq):
            return [x for x in seq if x["cycle"] == str(index)]
        raw = cycle(steps)
        directives = {(s["seat"], s["sector"]): s for s in cycle(orders)}
        seats = {s["seat"]: s for s in cycle(reviews)}
        assert len(directives) == len(cycle(orders)) and len(seats) == len(cycle(reviews)) == 32
        assert list(map(int, seats)) == [*range(2, 32), 0, 1]
        slots = {}
        for (side, sector), d in directives.items():
            assert d["reviewed"] == d["battle_round"] == seats[side]["battle_round"]
            assert 1 <= int(d["committed"]) <= int(d["reviewed"])
            for uid in d["reserves"].split(","):
                if uid != "-":
                    assert (side, uid) not in slots
                    slots[side, uid] = sector
        n = 0
        for side, s in seats.items():
            at = int(s["tick"]) - 1
            assert at == n and s["nodes"] == raw[at]["nodes"] and raw[at]["reviews"] == "1"
            assert 0 <= int(s["nodes"]) <= 96 and int(s["battle_round"]) == index + int(side in ("0", "1"))
            n = int(s["advance"])
            assert raw[n - 1]["mode"] == "7" and all(x["seat"] == side for x in raw[at:n])
        assert n == len(raw) == int(summary["steps"])
        assert sum(int(x["reviews"]) for x in raw) == int(summary["reviews"]) == 32
        assert sum(int(x["nodes"]) for x in raw) == int(summary["nodes"]) == sum(int(x["nodes"]) for x in seats.values())
        assert max(int(x["nodes"]) for x in raw) == int(summary["peak"]) == 96
        assert summary["rejected"] == "0" and summary["endpoint_checks"] == "3"
        wait, acted, active, follow = set(), [], set(), []
        since = Counter()
        for j, x in enumerate(raw):
            assert int(x["tick"]) == j + 1 and re.fullmatch("[0-9a-f]{64}", x["rng"])
            s, key = x["seat"], (x["seat"], x["unit"])
            mode = x["mode"]
            assert mode in ("3", "5", "6", "7") and x["accepted"] == ("1" if mode == "5" else "-1")
            if j:
                assert (raw[j-1]["rng"] == x["rng"]) == (x["same_rng"] == "1")
            if mode == "7":
                assert x["unit"] == "0" and x["tick"] == seats[s]["advance"]
                continue
            if mode == "3":
                assert x["same_rng"] == "1"
                result = raw[j + 1]
                assert result["mode"] == "5"
                assert all(result[k] == x[k] for k in ("seat", "unit", "src", "dst", "command", "card"))
                continue
            if mode == "6":
                assert x["src"] == x["dst"] and x["unit"] != "0" and x["command"] == "0"
                since["waits"] += 1
                if key in slots:
                    wait.add(key)
            else:
                assert j > 0 and raw[j-1]["mode"] == "3"
                acted.append(x)
                accepted[index, int(x["tick"])] = x
                rounds[int(seats[s]["battle_round"])].append(x)
                if x["command"] in ("4", "15"):
                    assert x["sector"] == "-1"
                    since["other"] += 1
                    continue
                if raw[j-1]["prior_followup"] == "3":
                    assert j >= 3
                    start, moved, second = raw[j-3:j]
                    assert start["mode"] == second["mode"] == "3" and moved["mode"] == "5"
                    assert start["command"] == moved["command"] == "1" and x["command"] in ("3", "10")
                    assert all((t["seat"], t["unit"]) == key for t in (start, moved, second))
                    assert moved["dst"] == second["src"] and start["next_followup"] == moved["next_followup"] == "3"
                    assert x["sector"] == "-1" and x["next_followup"] == "-1"
                    follow.append(x)
                    continue
                assert x["command"] in ("1", "3", "10")
                if x["command"] == "1":
                    assert x["uid_match"] == "1"
                since["direct"] += 1
                if key in slots:
                    active.add(key)
            order = directives[s, x["sector"]]
            assert order["mission"] == x["mission"] and order["target"] == x["target"]
            assert int(x["assigned"]) == int(key in slots)
            if key in slots:
                assert slots[key] == x["sector"]
        assert set(slots) == active | wait
        assert all(x["same_rng"] == "1" for x in raw if x["mode"] == "6")
        economic = [x for x in acted if x["command"] in ("4", "15")]
        bill = [sum(int(x[k+"0"]) - int(x[k+"1"]) for x in economic) for k in ("money", "industry", "food")]
        assert bill == [[2820, 90, 0], [4445, 175, 0]][index-1]
        assert (len(slots), len(active)) == [(47, 42), (52, 36)][index-1]
        assert (since["waits"], since["other"], since["direct"]) == [(107, 39, 138), (135, 48, 158)][index-1]
        assert len(follow) == sum(x["next_followup"] == "3" for x in acted) == 33
        assert sum(x["oep"] == "oep_explicit_wait" for x in raw if x["mode"] == "6") == (30, 34)[index-1]
        assert len(acted) == int(summary["settled"]) and 2*len(acted) + len(seats) + since["waits"] == n
        assert combat(acted) == [(210, 55, 15, 24, 37, 906, 1482), (239, 62, 12, 15, 43, 825, 1590)][index-1]
        print("handover", index, combat(acted), dict(since), "reserves", len(active), len(slots))
    assert [combat(rounds[i])[:4] for i in (1, 2, 3)] == [(176, 43, 10, 18), (233, 61, 13, 21), (40, 13, 0, 0)]
    assert len(accepted) == 449
    assert accepted[2, 94]["command"] == "10"
    seat = reviews[1]
    assert (seat["seat"], seat["nodes"], seat["candidates"], seat["surge"], seat["score"]) == ("3", "95", "12", "0", "595")
    assert accepted[1, 23]["target"] == "19249" and accepted[1, 23]["assigned"] == "1"
    cut = load("cut")
    assert [int(r["mask"]) for r in cut] == list(range(8))
    assert len({r["input"] for r in cut}) == 1
    for r in cut:
        assert (r["seat"], r["anchor"], r["goal"], r["end_follow"]) == ("3", "19680", "19249", "1")
        k = int(r["mask"]) >= 4
        parts = (r["unit"], r["src"], r["land"], r["target"], r["total"])
        assert parts == [("34", "19684", "19466", "19249", "117"), ("36", "20113", "20115", "20331", "145")][k]
        assert f'{r["land"]},{r["target"]},0,0' in r["portfolio"].split("|")
    for j, uid, dst in [(19, "36", "20115"), (21, "36", "20331"), (23, "34", "19250"),
                        (25, "34", "19249"), (538, "21", "20115"), (542, "17", "19250")]:
        assert (accepted[1, j]["unit"], accepted[1, j]["dst"]) == (uid, dst)
    print("64 reviews, 151 orders, 66 follow-ups, 8 first-step controls")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Use Python without -O")
    inputs(Path(sys.argv[1]) if len(sys.argv) == 2 else None)
    verify()
