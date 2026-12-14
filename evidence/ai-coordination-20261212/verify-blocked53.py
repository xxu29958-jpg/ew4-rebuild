"""Offline check of the published #96 ledger. Does not open a game or require a save."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import json
import re

BASE = Path(__file__).resolve().parent


def rows(name):
    with (BASE / f"blocked53-{name}.tsv").open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def fields(r, keys):
    return tuple(r[k] for k in keys.split())


def totals(table, keys):
    return tuple(sum(int(r[k]) for r in table) for k in keys.split())


def pairs(table, keys):
    group = defaultdict(dict)
    for r in table:
        g = group[fields(r, keys)]
        assert r["arm"] not in g
        g[r["arm"]] = r
    for g in group.values():
        assert set(g) == {"0", "1"}
        yield g["0"], g["1"]


def parse(trace):
    # Count equal failures separately from the subsequent effective action string.
    for item in trace.split("|"):
        stage, failures, sequence, *scores = item.split("/")
        assert stage in "gmfdbr" and len(stage) == 1 and len(scores) == 6
        active = tuple(int(k) for k in sequence.split(",") if k)
        drop = int(failures)
        assert 0 <= drop <= len(active) <= 8
        assert all(1 <= x >> 8 <= 8 for x in active)
        assert len(set(x >> 8 for x in active)) == len(active)
        yield stage, (drop, active[drop:]), active, tuple(map(int, scores))


def audit_requests():
    all_rows = rows("requests")
    by_key = {(r["group"], r["id"]): r for r in all_rows}
    assert len(by_key) == len(all_rows) == 1090
    for r in all_rows:
        assert all(r[x + "0"] == r[x + "1"] for x in ("pool", "admission", "sig", "rank"))
        prior = list(parse(r["trace0"]))
        revised = list(parse(r["trace1"]))
        assert len(prior) == int(r["paid0"]) and all(x[0] in "gmfd" for x in prior)
        assert len({x[2] for x in prior}) == len(prior)
        # Every old request, including each score, must still be present in order.
        retained = [x for x in revised if x[0] != "r"]
        assert [x[1:] for x in prior] == [x[1:] for x in retained]
        known = set()
        for old, new in zip(prior, retained, strict=True):
            assert new[0] == ("b" if old[1] in known else old[0])
            if new[0] == "b":
                assert new[1][0] > 0
            known.add(old[1])
        paid = [x for x in revised if x[0] != "b"]
        assert len({x[1] for x in paid}) == len(paid) == int(r["paid1"]) <= len(prior)
        fresh = sum(x[0] == "r" for x in paid)
        saved = len(prior) - len(known)
        assert 0 <= fresh <= saved
        assert (saved, fresh, int(saved > 0)) == tuple(map(int, fields(r, "shared added changed")))
        assert all(x[3][4] <= int(r["rank1"]) for x in paid if x[0] == "r")
    expected = {
        "cut": (59, 355, 346, 14, 5, 9),
        "board": (96, 671, 671, 0, 0, 0),
        "36": (290, 1582, 1553, 73, 44, 46),
        "86": (250, 1137, 963, 189, 15, 101),
        "106": (395, 1956, 1757, 249, 50, 135),
    }
    for group, values in expected.items():
        part = [r for r in all_rows if r["group"] == group]
        assert (len(part),) + totals(part, "paid0 paid1 shared added changed") == values
    haiti = by_key["cut", "base-r66-new-1963"]
    assert [x[3][4] for x in parse(haiti["trace1"]) if x[0] in "fbr"] == [-377, -383, -383, -202, -262]
    dropped = rows("rejected")
    assert [r["id"] for r in dropped if r["lost"]] == ["r31-53"]
    assert [r["id"] for r in dropped if r["sig0"] != r["sig_trial"]] == ["r66-424"]
    for r in dropped:
        assert by_key[r["group"], r["id"]]["trace0"] == r["trace0"]
    decisions = rows("decisions")
    assert len({fields(r, "group id") for r in decisions}) == len(decisions) == 935
    for r in decisions:
        q = by_key[fields(r, "group id")]
        assert fields(q, "seat seed rank0 rank1") == fields(r, "seat seed rank0 rank1")
        assert r["same"] == "1"
        assert all(r[k + "0"] == r[k + "1"] for k in "actors first shallow rank kind src via dst".split())
        for arm in "01":
            limit = 10 if int(r["actors" + arm]) <= 3 else 7
            assert int(q["paid" + arm]) == 1 + int(r["replay" + arm]) <= limit
            for k in ("ply2", "ply3"):
                assert int(r[k + arm]) <= int(q["paid" + arm])
                assert int(r[k + "1"]) <= int(r[k + "0"])
    assert totals(decisions, "first0 replay0 replay1 ply20 ply21 ply30 ply31") == (20885, 3740, 3338, 3140, 2984, 4660, 4258)


def audit_controls():
    tests = rows("tests")
    for scope, count in (("admissions", 40), ("counter", 4)):
        a, b = ({r["test"] for r in tests if r["build"] == s and r["scope"] == scope} for s in ("ON", "OFF"))
        assert len(a) == count and a == b and "oep-tactics" in a
    assert len(tests) == 88
    cuts = rows("cuts")
    assert len(cuts) == 236
    for a, b in pairs(cuts, "config id"):
        assert all(a[k] == b[k] for k in a if k not in ("arm", "ns"))
        assert a["pre_rng"] == a["rng"]
        assert a["ok"] in ("1", "-1")
    for config, ok in (("OFF", 42), ("ON", 50)):
        arm = [x for x in cuts if x["config"] == config and x["arm"] == "1"]
        assert len(arm) == 59 and sum(x["ok"] == "1" for x in arm) == ok
    directed = rows("GU")
    assert len(directed) == 128
    for a, b in pairs(directed, "id"):
        assert all(a[k] == b[k] for k in a if k not in ("arm", "replay", "ply2", "ply3", "hit_deep"))
        assert a["fields"] == a["seeds"] == "1"
        assert 0 <= int(a["replay"]) - int(b["replay"]) <= int(b["hit_deep"]) - int(a["hit_deep"])
    for arm, expected in (("0", (394, 384, 426, 36)), ("1", (378, 368, 410, 55))):
        group = [r for r in directed if r["arm"] == arm]
        assert totals(group, "replay ply2 ply3 hit_deep") == expected
        assert sum("u_seed_selected" in r["events"] for r in group) == 17
    spain = rows("spain")
    assert [x["engine"] for x in spain] == ["854f034", "adb40f5", "cc2f141"]
    a, b, c = spain
    assert all(b[k] == c[k] for k in b if k not in ("engine", "ns"))
    assert a["source_sha"] == c["source_sha"] and a["pre_rng"] == c["pre_rng"]
    assert a["unit"] == "30" and c["unit"] == "29" and a["total"] == c["total"] == "-3"
    assert all(x["ok"] == "1" for x in spain)
    parents = rows("spain-parents")
    assert [r["effective"] for r in parents] == ["1", "0"]
    assert [r["deep"] for r in parents] == ["6", "7"]
    assert len({fields(r, "seed s1 s2 s3 total rank") for r in parents}) == 1


def audit_rounds():
    moves, turns = rows("moves"), rows("turns")
    runs = {r["group"]: r for r in rows("runs")}
    assert len(runs) == 5 and len(moves) == 2248
    assert totals(runs.values(), "accepted battles") == (1635, 192)
    for name, run in runs.items():
        acts = [x for x in moves if x["group"] == name]
        steps = [x for x in turns if x["group"] == name]
        assert int(run["reviews"]) == len(steps) and int(run["peak"]) == max(int(x["nodes"]) for x in steps) == 96
        assert totals(steps, "nodes") == (int(run["total_nodes"]),)
        assert len({x["tick"] for x in acts}) == len(acts)
        done = [x for x in acts if x["accepted"] == "1"]
        assert all(int(x["tick"]) == int(x["issued"]) + 1 and x["rng_end"] for x in done)
        assert int(run["accepted"]) == len(done)
        assert int(run["wait"]) == sum(x["oep"] == "oep_explicit_wait" for x in acts) == len(acts) - len(done)
        assert all(x["uid_match"] == "1" for x in done if x["command"] == "1")
        metrics = "self_loss other_loss splash claims cities ports"
        assert totals(done, metrics) == totals([run], metrics)
        combat = [x for x in done if x["command"] in ("3", "10")]
        sides = Counter((x["seat"], x["opp_country"]) for x in combat)
        assert sides == {(x["seat"], x["opponent"]): int(x["hits"]) for x in rows("duels") if x["group"] == name}
        prior = defaultdict(set)
        linked = 0
        for x in combat:
            a, b = x["seat"], x["opp_country"]
            linked += int(x["unit"] in prior[a, b] or x["opp_id"] in prior[a, b])
            prior[b, a].update([x["unit"], x["opp_id"]])
        mutual = sum((b, a) in sides for a, b in sides) // 2
        counter = sum(int(x["self_loss"]) > 0 for x in combat)
        assert totals([run], "battles directions mutual linked counter") == (len(combat), len(sides), mutual, linked, counter)

    roots = rows("egypt-roots")
    a, b = rows("egypt-decisions")
    assert fields(a, "seat info choice orders command settled account rng") == fields(b, "seat info choice orders command settled account rng")
    assert a["arm"] == "10" and b["arm"] == "11"
    for arm in (a, b):
        subset = [x for x in roots if x["arm"] == arm["arm"]]
        assert len(subset) == int(arm["finalists"]) and totals(subset, "nodes winner") == (96, 1)
        assert all(r["legal"] == "1" and r["stage"] == "3" for r in subset)
    plain, enabled = ([r for r in roots if r["arm"] == which and r["type"] == "P"] for which in ("10", "11"))
    assert len(plain) == len(enabled) == 5
    assert all(fields(x, "plan base winner stage") == fields(y, "plan base winner stage") for x, y in zip(plain, enabled))
    assert [int(x["nodes"]) - int(y["nodes"]) for x, y in zip(plain, enabled)] == [0, 0, 14, 9, 0]
    surge, = [r for r in roots if r["type"] == "U"]
    assert fields(surge, "nodes score winner") == ("23", "258", "0")
    actual, = [r for r in rows("ballots") if r["group"] == "play2" and r["seat"] == "25"]
    assert fields(actual, "info nodes admitted label total") == (*fields(b, "info nodes surge best"), "270")
    game = {(r["group"], int(r["tick"])): r for r in moves}
    assert fields(game["play2", 420], "src card money0 money1 industry0 industry1") == ("15897", "33", "154", "54", "54", "34")
    assert [fields(game["play2", k], "unit dst other_loss") for k in (424, 427)] == [("144", "15902", "13"), ("142", "15902", "18")]
    assert [fields(game["play1", k], "unit opp_id") for k in (8, 12, 283, 289, 523)] == [("29", "118"), ("30", "120"), ("120", "30"), ("121", "30"), ("13", "30")]
    assert sum(int(game["play1", k]["other_loss"]) for k in (283, 289, 523)) == 124
    assert game["play2", 16]["src_hp"] == "56"
    assert fields(game["106", 1297], "unit src dst") == ("1855", "14239", "14672")
    assert game["106", 1299]["opp_id"] == "1865"
    assert game["86", 352]["cities"] == "1" and runs["86"]["mutual"] == "0"


def audit_prior():
    with (BASE / "draw50-actions.tsv").open(encoding="utf-8", newline="") as f:
        old = list(csv.DictReader(f, delimiter="\t"))
    for tag, expected in (("new1", (203, 49, 14, 17, 639, 1367)), ("new2", (220, 49, 10, 11, 603, 1319))):
        acts = [x for x in old if x["tag"] == tag]
        combat = [x for x in acts if x["command"] in ("3", "10")]
        seen = defaultdict(set)
        linked = 0
        for x in combat:
            a, b = x["seat"], x["opp_country"]
            actors = {x["unit"], x["opp_id"]}
            linked += int(bool(actors & seen.get((a, b), set())))
            seen[b, a].update(actors)
        mutual = sum((b, a) in seen for a, b in seen) // 2
        assert (len(acts), len(combat), mutual, linked, *totals(acts, "self_loss other_loss")) == expected
    prior = [x for x in old if x["tag"] == "new1"][:3]
    current = [x for x in rows("moves") if x["group"] == "play1" and x["accepted"] == "1"][:3]
    cols = "tick seat src dst unit command card self_loss other_loss"
    assert [fields(x, cols) for x in prior[:2]] == [fields(x, cols) for x in current[:2]]
    assert prior[-1]["unit"] == "30" and current[-1]["unit"] == "29"


def audit_bavaria():
    crossed = rows("bavaria")
    assert len(crossed) == 6
    for tick, expected in ((245, ("7017", "-626")), (256, ("7448", "-425"))):
        subset = [r for r in crossed if int(r["tick"]) == tick]
        assert {r["engine"] for r in subset} == {"854f034", "adb40f5", "cc2f141"}
        assert len({fields(r, "sha src stop s1 s2 total") for r in subset}) == 1
        assert fields(subset[0], "stop total") == expected
    sites = {int(r["tick"]): r for r in rows("sites")}
    assert set(sites) == {256, 258, 260} and sites[256]["sha"] == subset[0]["sha"]
    assert [sites[k]["defense"] for k in sorted(sites)] == ["2.196", "1.8", "1.8"]
    assert {fields(r, "city_value threatened fire") for r in sites.values()} == {("141", "1", "0")}
    legal = rows("legal")
    assert [fields(r, "tick unit from to before after") for r in legal] == [
        ("256", "100", "7017", "7448", "2", "14"),
        ("256", "101", "7018", "7017", "14", "14"),
        ("256", "182", "8095", "7663", "2", "14"),
        ("258", "101", "7018", "7017", "14", "14"),
        ("258", "182", "8095", "7663", "2", "14"),
        ("260", "101", "7018", "7017", "14", "14"),
    ]
    prices = {}
    for r in rows("prices"):
        key = (int(r["tick"]), r["stage"], int(r["slot"]))
        assert r["seed"] == sites[key[0]]["seed"]
        if key[1] in ("cover", "selected", "final"):
            assert key not in prices
            prices[key] = r
    for tick, expected in (
        (256, ("-425", "7017/7448/-1/-,7018/7017/-1/-,8095/7663/-1/-")),
        (258, ("-634", "8095/8528/-1/-,7018/7018/6803/-")),
        (260, ("-498", "7018/6586/6803/-")),
    ):
        assert fields(prices[tick, "selected", 0], "total orders") == expected
    assert [prices[t, "cover", i]["total"] for t in (256, 258) for i in (2, 3)] == ["-755", "-425", "-672", "-675"]
    assert fields(prices[258, "final", 0], "total orders") == ("-671", "8095/8528/-1/-,7018/7017/-1/-")
    assert [prices[260, "final", k]["total"] for k in (1, 3, 5)] == ["-498", "-684", "-677"]
    assert prices[260, "final", 3]["orders"] == "7018/7017/-1/-"
    assert "7018/7017/90/90/0" in prices[260, "cover", 1]["ours_after_reply"].split(",")
    plays = {(r["group"], int(r["tick"])): r for r in rows("moves") if r["group"].startswith("play")}
    assert [fields(plays["play2", k], "unit src dst accepted") for k in (257, 259, 261, 263)] == [
        ("100", "7017", "7448", "1"), ("182", "8095", "8528", "1"),
        ("101", "7018", "6586", "1"), ("101", "6586", "6803", "1"),
    ]
    assert fields(plays["play2", 263], "opp_id self_loss other_loss") == ("42", "0", "30")
    assert [fields(plays[key], "unit opp_id opp_hp other_loss") for key in (("play1", 481), ("play2", 542), ("play2", 548))] == [
        ("5", "24", "90", "31"), ("2", "24", "59", "55"), ("11", "24", "4", "4"),
    ]
    tiles = {fields(r, "engine phase tile"): r for r in rows("tiles")}
    for name, owner, label in (("cc2f141", "14", "迪罗伊"), ("854f034", "0", "内伊")):
        assert tiles[name, "before", "7448"]["owner"] == "2"
        assert tiles[name, "after", "7448"]["owner"] == owner and label in tiles[name, "after", "7448"]["text"]
        assert tiles[name, "after", "7017"]["owner"] == "14"
    assert "兵力" not in tiles["cc2f141", "after", "7017"]["text"]
    assert "迪罗伊" in tiles["854f034", "after", "7017"]["text"]


def audit_release():
    app = json.loads((BASE / "blocked53-build.json").read_text(encoding="utf-8"))
    assert app["head"] == "cc2f141ef68005664bc0ac92fc211e822cbdb1ee"
    assert app["config"] == {"enhanced_GU": "11", "comparison_nodes": 96, "save_version": 29}
    assert not app["physical_phone_verified"] and not app["long_run_includes_this_revision"]
    assert app["requires_owner_acceptance"] and app["signed_package_verified"]
    assert app["android"]["signed_apk_on_device"] == app["sha256"]["1805-Android.apk"]
    assert app["android"]["loaded_arm64"] == app["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"]
    assert app["windows"]["process_image"] == app["sha256"]["1805-Windows/TheaterDesk.exe"]
    assert app["android_launcher_command"][0] == "timeout after 11590 ms"
    for k in ("windows_processes", "android_processes"):
        assert len(set(app[k])) == len(app[k]) == 2
    events = rows("events")
    assert Counter(x["mode"] for x in events) == app["paired_modes"] == {"normal": 45, "fast": 49}
    assert len({fields(x, "mode seat event") for x in events}) == 94 and all(x["mask"] == "3" for x in events)
    assert Counter(x["event"] for x in events) == app["load_events"]
    assert [fields(x, "mode seat") for x in events if x["event"] == "u_forecast"] == [("fast", "25")]
    checks, saves = rows("checks"), rows("saves")
    assert len(checks) == 7 and len(saves) == 11 and all(x["version"] == "29" for x in saves)
    for check in checks:
        assert fields(check, "version seat") == ("v=29", "seat=2")
        assert all(check[k].endswith("=1") for k in "game_state position turn battle_rng platform_rng strategy_rng".split())
    assert all(re.fullmatch("[0-9a-f]{64}", r["sha256"]) for r in saves)
    print("cc2f141 | 935 matched decisions, 59 states, 96 boards, 64 G/U cases")
    print("511 duplicate requests, 109 different alternatives, 402 saved")
    print("1207 archive settlements + 428 played settlements | 94 activations | 7 V29 checks")


if __name__ == "__main__":
    assert __debug__, "Run without -O"
    audit_requests()
    audit_controls()
    audit_rounds()
    audit_prior()
    audit_bavaria()
    audit_release()
