"""Reconcile the two clients and check the first different decision.
Run from this directory with Python 3.11+, optionally passing the delivered folder.
This checks evidence only. No simulation, executable or network access is used.
"""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import itertools
import json
import math
import re
import sys
import zipfile

if not __debug__:
    raise RuntimeError("Assertions required")
HERE = Path(__file__).resolve().parent
BUILD = "1364ccb8abec32144778eea57a5512481013d445"
PREVIOUS = "cdc7867bcabd680e7353d2c5477e1205e801d74c"
SHARED = {"steps", "reviews", "directives"}


def table(label, rev=120):
    with (HERE / f"release{rev}-{label}.tsv").open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f, delimiter="\t", strict=True))
        assert rows and all(None not in row and None not in row.values() for row in rows)
        return rows


def load(name):
    rows = table(name)
    if name in SHARED:
        assert all(x["cycle"] == "2" for x in rows)
        rows = [x for x in table(name, 101) if x["cycle"] == "1"] + rows
    return rows


def packet():
    # The Git snapshot anchors these recorded bytes. Check semantics separately below.
    names = sorted(f.name for f in HERE.glob("release120-*.tsv")) + ["release120-build.json"]
    names += ["release101-"+k+".tsv" for k in ("steps", "directives", "reviews", "runs", "events")]
    h = hashlib.sha256()
    for name in names:
        data = (HERE / name).read_bytes().replace(b"\r\n", b"\n")
        h.update(name.encode("ascii") + b"\0" + hashlib.sha256(data).digest())
    assert h.hexdigest() == "4364a167163131f88767f5b5914e9344d455eaf16d67de0c18d1e73106713657"


def inputs(root):
    cfg = json.loads((HERE / "release120-build.json").read_text(encoding="utf8"))
    assert cfg["head"] == BUILD and cfg["previous_engine"] == PREVIOUS and cfg["signed_package_verified"]
    assert cfg["config"] == dict(enhanced_GU="11", comparison_nodes=96, save_version=29)
    assert cfg["requires_owner_acceptance"] and not cfg["physical_phone_verified"]
    assert not cfg["long_run_includes_this_revision"] and cfg["old_release_input_equal"] == [True, True]
    assert cfg["old_release_state_equal"] == cfg["old_release_input_bytes_equal"] == [True, False]
    assert cfg["source_hashes"] == 653 and cfg["native_dependencies_per_abi"] == 225
    assert cfg["calibrated_model_source_sha256"] == "3addc430e3217b5f875cc95c56a1988b7664a71e422981fcbfac1bcdc2ef35bb"
    assert cfg["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"] == cfg["android"]["loaded_arm64"]
    assert cfg["android"]["signed_apk_on_device"] == cfg["sha256"]["1805-Android.apk"]
    assert cfg["windows"]["process_image"] == cfg["sha256"]["1805-Windows/TheaterDesk.exe"]
    assert cfg["android_end_turn_to_player_log_ms"] == [38664, 12443]
    assert cfg["windows_return_s"] == [3.156, 2.375]
    assert cfg["android_translated_process_p95_ms"] == [73, 77]
    for system in ("android", "windows"):
        assert len(set(cfg[system + "_processes"])) == 2
    events, checks, saves = load("events"), load("checks"), load("saves")
    assert [int(x["sequence"]) for x in events] == list(range(1, 89))
    assert all(x["mask"] == "3" for x in events)
    assert Counter(x["event"] for x in events) == cfg["load_events"] == {"u_considered": 64, "g_field": 24}
    assert Counter(x["mode"] for x in events) == cfg["paired_modes"] == {"normal": 43, "fast": 45}
    for mode in ("normal", "fast"):
        assert sorted(int(x["seat"]) for x in events if x["mode"] == mode and
                      x["event"] == "u_considered") == list(range(32))
    def keys(seq):
        return [(r["mode"], r["seat"], r["event"]) for r in seq]
    old = keys(table("events", 101))
    removed = old.index(("fast", "28", "g_field"))
    assert keys(events) == old[:removed] + old[removed + 1:]
    files = {x["source"]: x["sha256"] for x in saves}
    assert len(saves) == len(files) == 11
    assert all(x["version"] == "29" and re.fullmatch("[0-9a-f]{64}", x["sha256"]) for x in saves)
    assert len(checks) == 7 and sum(x["raw_equal"] == "before_match=1" for x in checks) == 4
    for x in checks:
        assert x["decoded_round"] == "R=" + x["round"] and x["seat"] == "seat=2" and x["version"] == "v=29"
        assert (x["raw_equal"] == "before_match=0") == (x["prompt"] == "prompt=1")
        assert all(x[k].endswith("=1") for k in ("game_state", "position", "turn", "battle_rng",
                                                "platform_rng", "strategy_rng"))
    views = table("viewport")
    assert len(views) == 2
    for i, key in enumerate(("r1relocated", "r2attack")):
        view, cur, prev = views[i], table("runs")[i], table("runs", 101)[i]
        assert cur["input_sha"] == files["arm/" + key + ".ew4save"]
        assert view["state"] == view["swap_xy_scale"] == "1"
        assert view["cycle"] == str(i + 1) and view["generation"] == ("3", "8")[i]
        assert view["same_bytes"] == str(int(not i)) and (cur["input_sha"] == prev["input_sha"]) == (not i)
        assert all(view["old_" + k] == view["new_" + k] for k in ("x", "y", "scale")) == (not i)
        if not i:
            assert cur == prev
    tiles = {(r["phase"], r["tile"]): r for r in load("tiles")}
    assert len(tiles) == 12 and all("59/90" in tiles[p, "7015"]["text"] for p in ("before", "after"))
    assert "250/290" in tiles["after", "7230"]["text"] and tiles["after", "7015"]["owner"] == "2"
    assert "121/143" in tiles["before", "6797"]["text"] and "126/143" in tiles["after", "6797"]["text"]
    if root is None:
        return
    for name in ("checks.tsv", "saves.tsv", "events.tsv", "build.json"):
        assert (root / name).read_bytes() == (HERE / ("release120-" + name)).read_bytes()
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
    assert len(reviews) == 64 and len(orders) == 151 and len(steps) == 1195
    rounds = defaultdict(list)
    accepted = {}
    hold_stats = []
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
        held = [x for x in raw if x["mode"] == "6" and (x["seat"], x["unit"]) in (wait-active)]
        hold_stats.append(tuple(len({(x["seat"], x["unit"]) for x in held if test(x)})
                                for test in (lambda x: True, lambda x: x["oep"] == "oep_explicit_wait",
                                             lambda x: int(x["closer"]) > 0)))
        assert all(x["same_rng"] == "1" for x in raw if x["mode"] == "6")
        economic = [x for x in acted if x["command"] in ("4", "15")]
        bill = [sum(int(x[k+"0"]) - int(x[k+"1"]) for x in economic) for k in ("money", "industry", "food")]
        assert bill == [[2820, 90, 0], [4485, 175, 0]][index-1]
        assert (len(slots), len(active)) == [(47, 42), (52, 34)][index-1]
        assert (since["waits"], since["other"], since["direct"]) == [(107, 39, 138), (138, 49, 153)][index-1]
        assert len(follow) == sum(x["next_followup"] == "3" for x in acted) == (33, 31)[index-1]
        assert sum(x["oep"] == "oep_explicit_wait" for x in raw if x["mode"] == "6") == (30, 41)[index-1]
        assert len(acted) == int(summary["settled"]) and 2*len(acted) + len(seats) + since["waits"] == n
        assert combat(acted) == [(210, 55, 15, 24, 37, 906, 1482), (233, 58, 9, 12, 39, 701, 1576)][index-1]
        print("handover", index, combat(acted), dict(since), "reserves", len(active), len(slots))
    assert [combat(rounds[i])[:4] for i in (1, 2, 3)] == [(176, 43, 10, 18), (229, 60, 10, 21), (38, 10, 0, 0)]
    assert len(accepted) == 443
    assert [sum(col) for col in zip(*hold_stats)] == [23, 15, 8]
    assert accepted[2, 92]["command"] == "10"
    assert len(load("runs")) == 2
    b = [r for r in table("steps", 101) if r["cycle"] == "2"]
    t = table("steps")
    assert t[:10] == b[:10]
    assert [r["rng"] for r in t[:13]] == [r["rng"] for r in b[:13]]
    assert t[13]["rng"] != b[13]["rng"]
    assert {k for k in t[10] if t[10][k] != b[10][k]} == {"dst", "plan_kind", "next_followup"}
    assert [x["dst"] for x in (b[10], t[10])] == ["13255", "13257"]
    assert all((x["seat"], x["anchor"], x["target"], x["legal"], x["closer"], x["before"], x["after"])
               == ("3", "13256", "11315", "10", "5", "9", "9") for x in (b[10], t[10]))
    assert combat([r for r in b if r["accepted"] == "1"]) == (239, 62, 12, 15, 43, 825, 1590)
    def engagement(rows, tick):
        r = rows[tick - 1]
        assert r["accepted"] == "1"
        return tuple(int(r[k]) for k in ("unit", "dst", "opp_id", "self_loss", "other_loss"))
    assert engagement(b, 14) == (31, 13254, 177, 17, 13)
    assert engagement(b, 636) == (14, 13255, 31, 4, 27)
    assert engagement(t, 602) == (14, 13257, 31, 0, 37)
    assert t[601]["opp_hp"] == "44" and b[635]["opp_hp"] == "27"
    assert engagement(t, 164) == (68, 12389, 94, 12, 26) and engagement(t, 168) == (70, 12389, 94, 10, 25)
    assert engagement(t, 473) == (154, 22638, 133, 11, 23) and engagement(t, 475) == (153, 22638, 133, 9, 20)
    assert engagement(t, 563) == (11, 7230, 23, 29, 40)
    assert engagement(b, 561) == (2, 7015, 24, 22, 56) and engagement(b, 575) == (5, 7015, 24, 3, 3)
    assert not any(r["dst"] == "7015" and r["accepted"] == "1" for r in t)
    review, = (r for r in table("reviews") if r["seat"] == "3")
    assert (review["nodes"], review["winner"], review["candidates"], review["score"]) == ("85", "7", "12", "759")
    assert review["surge"] == "0"
    for item in ("reviews", "directives"):
        def local(rows):
            return [{k: v for k, v in x.items() if k != "advance"} for x in rows
                    if x["cycle"] == "2" and x["seat"] == "3"]
        assert local(table(item)) == local(table(item, 101))
    print("64 reviews, 151 directives, 64 follow-ups, 443 settled commands")


def controls():
    cut = table("cut")
    assert [int(x["mask"]) for x in cut] == list(range(8))
    assert {r["input"] for r in cut} == {"bd06863587bab038472ee5f242173d6665f074779b74c52d3e6ae9c1fe325254"}
    for number, row in enumerate(cut):
        group = int(number >= 4)
        assert (row["seat"], row["anchor"], row["goal"], row["end_follow"]) == ("3", "13256", "11315", str(1-group))
        assert row["unit"] == "31" and row["hp"] == "44" and row["order"] == "1" and row["ok"] == "1"
        assert (row["seed"], row["actors"], row["population"], row["generations"]) == ("2898489028179177841", "5", "12", "5")
        assert (row["saved_first"], row["saved_deep"]) == ("14", "1")
        baseline = cut[4 * group]
        assert all(row[k] == baseline[k] for k in row if k != "mask")
        assert (row["land"], row["target"], row["total"]) == (("13255", "13254", "-10"), ("13257", "-1", "57"))[group]
        assert row["events"] == ("-", "oep_vacant_checked,oep_vacant_extended,oep_vacant_selected")[group]
        assert row["cmd"].split(",")[:4] == ["1", "3", "13256", row["land"]]
        assert row["initial"] == "-240" and row["rng"] == cut[0]["rng"]
        assert all(row[k] == cut[0][k] for k in row if k.startswith("prior_"))
        assert row["prior_actions"].split("|")[1:] == row["final_actions"].split("|")[1:]
        assert row["prior_actions"].split("|")[0] == "13256,3,13255,13254,-1,0,-1,-1"
        for phase in ("prior", "final"):
            suffixes = ["first", "response", "third", "total", "potential", "rank", "ply2", "ply3"]
            scores = tuple(int(row[phase+"_"+k]) for k in suffixes)
            assert scores == ((207, -437, 343, -10, 0, -10, 1, 1), (235, -389, 339, 57, 0, 57, 1, 1))[group if phase == "final" else 0]
        assert row["s1"] == row["final_first"] and row["s2"] == row["final_response"] and row["total"] == row["final_total"]
        assert f'{row["land"]},{row["target"]},0,0' in row["portfolio"].split("|")
    a, b = (cut[n]["portfolio"].split("|") for n in (0, 7))
    assert len(a) == len(b) == 12 and [i for i in range(12) if a[i] != b[i]] == [10]
    assert (a[10], b[10]) == ("13041,-1,0,1", "13257,-1,0,0")
    helpers = []
    locations = set()
    counts = table("counts")
    assert [x["kind"] for x in counts] == ["LEGAL", "CLEAR"] + ["MENU"]*4 + ["EXPECT", "CENSUS"]
    legal = list(map(int, counts[0]["values"].split(",")))
    assert legal[0] == 13256 and len(set(legal)) == len(legal) == 11 and 13257 in legal and 13041 not in legal
    assert counts[1]["values"] == "13256,10,13041,-1,13257,77"
    for row in counts[2:6]:
        start, actions, follow = map(int, row["values"].split(","))
        assert actions > 0 and follow > 0 and start != 13256
        locations.add(start)
        helpers.append(actions * follow)
    assert len(locations) == 4
    total = sum(math.prod(choice) for length in range(5) for choice in itertools.permutations(helpers, length))
    assert total == int(counts[-2]["values"]) == 187817 and counts[-1]["values"] == f"{total},63"
    print("Identical roots, 8 controls, 187817 action prefixes, minimum remaining 63")


if __name__ == "__main__":
    if len(sys.argv) > 2:
        raise SystemExit("Expected an optional delivered folder")
    packet()
    inputs(Path(sys.argv[1]) if len(sys.argv) == 2 else None)
    verify()
    controls()
