"""Reconcile the two clients and check the first different decision.
Run from this directory with Python 3.11+, optionally passing the delivered folder.
This checks evidence only. No simulation, executable or network access is used.
"""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import json
import re
import sys
import zipfile

if not __debug__:
    raise RuntimeError("Assertions required")
HERE = Path(__file__).resolve().parent
BUILD = "d24a49090a004c1604e539472ddbdaf7a38b502e"
PREVIOUS = "1364ccb8abec32144778eea57a5512481013d445"
SHARED = {"steps", "reviews", "directives"}


def table(label, rev=123):
    with (HERE / f"release{rev}-{label}.tsv").open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f, delimiter="\t", strict=True))
        assert rows and all(None not in row and None not in row.values() for row in rows)
        return rows


def legacy(name):
    rows = table(name, 120)
    if name in SHARED:
        return [x for x in table(name, 101) if x["cycle"] == "1"] + rows
    return rows


def packet():
    # The Git snapshot anchors these recorded bytes. Check semantics separately below.
    names = sorted(f.name for f in HERE.glob("release123-*.tsv")) + ["release123-build.json"]
    names += ["release120-"+k+".tsv" for k in ("steps", "directives", "reviews", "runs", "events")]
    names += ["release101-"+k+".tsv" for k in sorted(SHARED)]
    h = hashlib.sha256()
    for name in names:
        data = (HERE / name).read_bytes().replace(b"\r\n", b"\n")
        h.update(name.encode("ascii") + b"\0" + hashlib.sha256(data).digest())
    assert h.hexdigest() == "01324e52c5b1fc350f15320cd827d0d7780ccbe7f598b81748d7fa2a4255cc13"


def inputs(root):
    cfg = json.loads((HERE / "release123-build.json").read_text(encoding="utf8"))
    assert cfg["head"] == BUILD and cfg["previous_engine"] == PREVIOUS and cfg["signed_package_verified"]
    assert cfg["config"] == dict(enhanced_GU="11", comparison_nodes=96, save_version=29)
    assert cfg["requires_owner_acceptance"] and not cfg["physical_phone_verified"]
    assert not cfg["long_run_includes_this_revision"] and cfg["old_release_input_equal"] == [True, False]
    assert cfg["old_release_state_equal"] == [False, False] and cfg["old_release_input_bytes_equal"] == [True, False]
    assert cfg["source_hashes"] == 653 and cfg["native_dependencies_per_abi"] == 225
    assert cfg["calibrated_model_source_sha256"] == "3addc430e3217b5f875cc95c56a1988b7664a71e422981fcbfac1bcdc2ef35bb"
    assert cfg["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"] == cfg["android"]["loaded_arm64"]
    assert cfg["android"]["signed_apk_on_device"] == cfg["sha256"]["1805-Android.apk"]
    assert cfg["windows"]["process_image"] == cfg["sha256"]["1805-Windows/TheaterDesk.exe"]
    assert cfg["android_end_turn_to_player_log_ms"] == [37859, 13602]
    assert cfg["windows_return_s"] == [2.14, 2.594]
    assert cfg["android_translated_process_p95_ms"] == [73, 81]
    for system in ("android", "windows"):
        assert len(set(cfg[system + "_processes"])) == 2
    events, checks, saves = table("events"), table("checks"), table("saves")
    assert [int(x["sequence"]) for x in events] == list(range(1, 88))
    assert all(x["mask"] == "3" for x in events)
    assert Counter(x["event"] for x in events) == cfg["load_events"] == {"u_considered": 64, "g_field": 23}
    assert Counter(x["mode"] for x in events) == cfg["paired_modes"] == {"normal": 42, "fast": 45}
    for mode in ("normal", "fast"):
        assert sorted(int(x["seat"]) for x in events if x["mode"] == mode and
                      x["event"] == "u_considered") == list(range(32))
    def keys(seq):
        return [(r["mode"], r["seat"], r["event"]) for r in seq]
    old = set(keys(legacy("events")))
    now = set(keys(events))
    assert old - now == {("fast", "17", "g_field"), ("normal", "22", "g_field")}
    assert now - old == {("fast", "28", "g_field")}
    files = {x["source"]: x["sha256"] for x in saves}
    assert len(saves) == len(files) == 11
    assert all(x["version"] == "29" and re.fullmatch("[0-9a-f]{64}", x["sha256"]) for x in saves)
    assert len(checks) == 7 and sum(x["raw_equal"] == "before_match=1" for x in checks) == 4
    for x in checks:
        assert x["decoded_round"] == "R=" + x["round"] and x["seat"] == "seat=2" and x["version"] == "v=29"
        assert (x["raw_equal"] == "before_match=0") == (x["prompt"] == "prompt=1")
        assert all(x[k].endswith("=1") for k in ("game_state", "position", "turn", "battle_rng",
                                                "platform_rng", "strategy_rng"))
    for i, key in enumerate(("r1relocated", "r2attack")):
        cur, prev = table("runs")[i], legacy("runs")[i]
        assert cur["input_sha"] == files["arm/" + key + ".ew4save"]
        assert (cur["input_sha"] == prev["input_sha"]) == (i == 0)
        assert cur["output_sha"] != prev["output_sha"]
    tiles = {(r["phase"], r["tile"]): r for r in table("tiles")}
    assert len(tiles) == 18
    for phase in ("target", "before", "after"):
        assert "60/90" in tiles[phase, "7015"]["text"] and "290/290" in tiles[phase, "7230"]["text"]
        assert tiles[phase, "6797"]["owner"] == "14" and tiles[phase, "7015"]["owner"] == "2"
        assert ("143/143" if phase == "target" else "116/143") in tiles[phase, "6797"]["text"]
    if root is None:
        return
    for name in ("checks.tsv", "saves.tsv", "events.tsv", "build.json"):
        assert (root / name).read_bytes() == (HERE / ("release123-" + name)).read_bytes()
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
    reviews, orders, steps = map(table, ("reviews", "directives", "steps"))
    assert len(reviews) == 64 and len(orders) == 151 and len(steps) == 1201
    rounds = defaultdict(list)
    accepted = {}
    hold_stats = []
    for index, summary in enumerate(table("runs"), 1):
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
        assert bill == [[2810, 65, 0], [4445, 235, 0]][index-1]
        assert (len(slots), len(active)) == [(47, 42), (49, 36)][index-1]
        assert (since["waits"], since["other"], since["direct"]) == [(106, 38, 141), (141, 52, 153)][index-1]
        assert len(follow) == sum(x["next_followup"] == "3" for x in acted) == (33, 28)[index-1]
        assert sum(x["oep"] == "oep_explicit_wait" for x in raw if x["mode"] == "6") == (26, 40)[index-1]
        assert len(acted) == int(summary["settled"]) and 2*len(acted) + len(seats) + since["waits"] == n
        assert combat(acted) == [(212, 57, 15, 25, 39, 934, 1536), (233, 55, 11, 12, 35, 721, 1498)][index-1]
        print("handover", index, combat(acted), dict(since), "reserves", len(active), len(slots))
    assert [combat(rounds[i])[:4] for i in (1, 2, 3)] == [(179, 45, 10, 19), (231, 59, 12, 21), (35, 8, 0, 0)]
    assert len(accepted) == 445
    assert [sum(col) for col in zip(*hold_stats)] == [18, 10, 8]
    assert accepted[2, 90]["command"] == "10"
    assert len(table("runs")) == 2
    build = accepted[2, 569]
    assert [build[k] for k in ("unit", "src", "command", "card", "money0", "money1", "industry0", "industry1")] == [
        "11", "7013", "4", "43", "302", "292", "148", "123"]
    assert not any("11" in r["reserves"].split(",") for r in orders if r["seat"] == "0")
    old, new = legacy("steps"), table("steps")
    assert len(old) == 1195
    assert new[:89] == old[:89] and {k for k in old[89] if old[89][k] != new[89][k]} == {"nodes"}
    def first(cols):
        return next(int(a["tick"]) for a, b in zip(old, new) if any(a[k] != b[k] for k in cols))
    assert first(("seat", "unit", "command", "src", "dst", "card", "accepted")) == 234
    assert first(["rng"]) == 337
    for i, expected in enumerate([(210, 55, 15, 24, 37, 906, 1482), (233, 58, 9, 12, 39, 701, 1576)], 1):
        assert combat([r for r in old if r["cycle"] == str(i) and r["accepted"] == "1"]) == expected
    print("87 paired events, 7 decoded pairs, 445 settlements, 61 completed follow-ups")


def choices():
    options = table("options")
    assert len(options) == 516
    by_step = {}
    for review in table("reviews"):
        index = (review["cycle"], review["tick"])
        group = [r for r in options if (r["cycle"], r["tick"]) == index]
        assert index not in by_step and len(group) == int(review["candidates"])
        by_step[index] = group
        assert sum(int(r["nodes"]) for r in group) == int(review["nodes"])
        assert all(r["seat"] == review["seat"] and r["u"] == "0" for r in group)
        winner, = [r for r in group if r["chosen"] == "1"]
        assert winner["feasible"] == "1" and winner["id"] == review["winner"]
        assert winner["label"] == review["label"] and winner["total"] == review["score"]
    assert len(by_step) == 64 and sum(map(len, by_step.values())) == len(options)

    pairs = table("pairs")
    opt = table("alternatives")
    assert len(pairs) == 6 and len(opt) == 36
    for tick, winners in (("1", ("4", "0")), ("234", ("3", "8")), ("332", ("2", "1"))):
        a, b = [r for r in pairs if r["tick"] == tick]
        assert (a["arm"], b["arm"]) == ("0", "B")
        assert all(a[k] == b[k] for k in ("input", "seat", "info", "rng0", "rng1", "rng2", "nodes"))
        assert (a["choice"], b["choice"]) == winners
        assert (a["command"] != b["command"]) == (tick == "234")
        assert a["planned"] != b["planned"] and a["settled"] != b["settled"]
        base = []
        for row in (a, b):
            group = [r for r in opt if r["arm"] == row["arm"] and r["tick"] == tick]
            assert sum(int(r["nodes"]) for r in group) == int(row["nodes"]) <= 96
            chosen, = [r for r in group if r["chosen"] == "1"]
            assert (chosen["id"], chosen["feasible"]) == (row["choice"], "1")
            base.append([(r["id"], r["label"], r["feasible"], r["base"]) for r in group])
            if row is b:
                for rec, rr in zip(group, by_step["1", tick], strict=True):
                    assert all(rec[k] == rr[k] for k in rec if k != "arm")
            if tick == "234":
                assert row["draw_lengths"] == "0,53,53"
                x, y = [r for r in group if r["id"] in {"3", "8"}]
                assert (x["base"], y["base"]) == ("424", "429")
                assert (x["total"], y["total"]) == (("413", "412") if row is a else ("412", "412"))
        assert base[0] == base[1]
    print("516 candidates, three isolated position pairs, identical first-step random streams")


if __name__ == "__main__":
    if len(sys.argv) > 2:
        raise SystemExit("Expected an optional delivered folder")
    packet()
    inputs(Path(sys.argv[1]) if len(sys.argv) == 2 else None)
    verify()
    choices()
