"""Check public traces offline. Optional first argument is the local release directory."""
import csv
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import re
import sys
import zipfile

if not __debug__:
    raise RuntimeError("Use Python without -O")
base = Path(__file__).resolve().parent


def rows(suffix, prefix="release63"):
    with (base / f"{prefix}-{suffix}.tsv").open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def valid(value):
    return re.fullmatch("[0-9a-f]{64}", value) is not None


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def check():
    cfg = json.loads((base / "release63-build.json").read_text(encoding="utf8"))
    assert cfg["head"] == "84ace85d03394d8a769d269af395585e504f90fa"
    assert cfg["config"] == {"enhanced_GU": "11", "comparison_nodes": 96, "save_version": 29}
    assert cfg["source_hashes"] == 629 and cfg["signed_package_verified"]
    assert cfg["requires_owner_acceptance"] and not cfg["physical_phone_verified"]
    assert not cfg["long_run_includes_this_revision"]
    assert cfg["old_release_state_equal"] == [True, True]
    assert cfg["old_release"] == cfg["java_from"][:7] == cfg["previous_engine"][:7] == "cc2f141"
    ids = cfg["android"]
    assert ids["unchanged_payloads"] == 2008
    assert ids["loaded_arm64"] == ids["libraries"]["lib/arm64-v8a/libew4_android.so"]
    hashes = cfg["sha256"]
    assert len(hashes) == 6 and all(map(valid, hashes.values()))
    assert hashes["1805-Android.apk"] == ids["signed_apk_on_device"]
    assert hashes["1805-Windows/TheaterDesk.exe"] == cfg["windows"]["process_image"]
    assert hashes["1805-Windows/challenge.ew4save"] == cfg["challenge_sha256"]
    for os_name in ("android", "windows"):
        assert len(set(cfg[os_name + "_processes"])) == 2
    assert cfg["android_launcher_command"] == ["ok", "ok"]
    assert cfg["android_end_turn_to_player_log_ms"] == [32543, 10876]
    assert cfg["android_start_to_challenge_ready_ms"] == [14823, 6807]

    events = rows("events")
    assert events == rows("events", "blocked53")
    assert [int(e["sequence"]) for e in events] == list(range(1, 95))
    assert all(e["mask"] == "3" for e in events)
    assert [e["mode"] for e in events] == ["normal"] * 45 + ["fast"] * 49
    assert Counter(e["mode"] for e in events) == cfg["paired_modes"]
    assert Counter(e["event"] for e in events) == cfg["load_events"] == {
        "u_considered": 64, "u_forecast": 1, "g_field": 29}
    assert [(e["mode"], e["seat"]) for e in events if e["event"] == "u_forecast"] == [("fast", "25")]

    saves = {x["source"]: x for x in rows("saves")}
    past = {x["source"]: x for x in rows("saves", "blocked53")}
    assert len(saves) == 11 and past.keys() == saves.keys()
    assert all(x["version"] == "29" and valid(x["sha256"]) for x in saves.values())
    diffs = {k for k in past if past[k] != saves[k]}
    assert diffs == {"arm/" + k + ".ew4save" for k in cfg["android_camera_changed"]}
    cam = {x["file"]: x for x in rows("camera")}
    assert len(cam) == 9 and len(diffs) == 3
    changed = set()
    for key, x in cam.items():
        assert all(valid(x[k]) for k in ("prior", "actual", "common"))
        if not key.startswith("actual"):
            assert x["actual"] == saves["arm/" + key]["sha256"]
            assert x["prior"] == past["arm/" + key]["sha256"]
        shift = any(x["before_" + axis] != x["after_" + axis] for axis in "xy")
        assert shift == (x["actual"] != x["prior"])
        if shift:
            changed.add(key)
    assert changed == {"r2attack.ew4save", "r3wait.ew4save", "r3ready.ew4save", "actual-2.ew4save"}

    checks = rows("checks")
    assert len(checks) == 7 and Counter(x["round"] for x in checks) == {"2": 4, "3": 3}
    assert len({x["peer"] for x in checks}) == 7
    for x in checks:
        key = ("win" + x["round"] if x["peer"].startswith("slot") else "arm") + "/" + x["peer"]
        assert x["peer_generation"] == x["decoded_generation"] == "gen=" + saves[key]["generation"]
        assert x["version"] == "v=29" and x["seat"] == "seat=2" and x["decoded_round"] == "R=" + x["round"]
        waiting = x["peer"] in ("coldBefore.ew4save", "r2wait.ew4save", "r3wait.ew4save")
        assert x["prompt"] == "prompt=" + str(int(waiting))
        assert x["raw_equal"] == "before_match=" + str(int(not waiting))
        keys = "game_state position turn battle_rng platform_rng strategy_rng".split()
        assert [x[k] for k in keys] == "all=1 pos=1 turn=1 battle=1 platform=1 strategy=1".split()

    runs = rows("runs")
    old = {x["group"]: x for x in rows("runs", "blocked53")}
    moves = rows("moves", "blocked53")
    assert [x["group"] for x in runs] == ["play1", "play2"]
    for i, x in enumerate(runs, 1):
        y = old[x["group"]]
        assert x["engine"] == "84ace85" and y["engine"] == "cc2f141"
        assert all(x[k] == y[k] for k in y if k not in ("engine", "input_sha", "output_sha"))
        for name, role in [(("r1relocated", "r2attack")[i-1], "input_sha"), (f"actual-{i}", "output_sha")]:
            record = cam[name + ".ew4save"]
            assert record["actual"] == x[role] and record["prior"] == y[role]
        assert x["actual_replay_full"] == x["prior_replay_full"] == x["old_desk_full"] == "1"
        assert int(x["peak"]) <= 96
        actions = [m for m in moves if m["group"] == x["group"] and m["accepted"] == "1"]
        fights = [m for m in actions if m["command"] in ("3", "10")]
        past_fights = defaultdict(set)
        linked = 0
        for event in fights:
            src, dst = event["seat"], event["opp_country"]
            pair = {event["unit"], event["opp_id"]}
            linked += int(bool(past_fights.get((src, dst), set()) & pair))
            past_fights[dst, src].update(pair)
        both = sum((a, b) in past_fights for b, a in past_fights) // 2
        losses = tuple(sum(int(m[k]) for m in actions) for k in ("self_loss", "other_loss"))
        observed = len(actions), len(fights), both, linked, *losses
        assert observed == tuple(int(x[k]) for k in "accepted battles mutual linked self_loss other_loss".split())
        assert observed == [(206, 54, 13, 19, 801, 1455), (222, 52, 12, 13, 599, 1209)][i-1]
    tiles = rows("tiles")
    prev = [x for x in rows("tiles", "blocked53") if x["engine"] == "cc2f141"]
    assert len(tiles) == len(prev) == 14
    assert all(x["engine"] == "84ace85" and valid(x["xml_sha"]) for x in tiles)
    assert len({x["xml_sha"] for x in tiles}) == 2
    for x, y in zip(tiles, prev):
        assert all(x[k] == y[k] for k in ("phase", "tile", "owner", "text"))
    print("84ace85: 94 paired events, 7 state checks, 1172 steps, 428 accepted, 106 attacks, 25 reciprocal pairs, 32 linked")
    return hashes


if __name__ == "__main__":
    expected = check()
    if len(sys.argv) == 2:
        path = Path(sys.argv[1])
        for leaf, value in expected.items():
            assert digest(path / leaf) == value, leaf
        with zipfile.ZipFile(path / "1805-Windows.zip") as z:
            assert sorted(z.namelist()) == sorted(k for k in expected if k.startswith("1805-Windows/"))
            for name in z.namelist():
                assert hashlib.sha256(z.read(name)).hexdigest() == expected[name]
        for name in ("build.json", "events.tsv", "checks.tsv", "saves.tsv"):
            assert (path / name).read_text(encoding="utf8") == (base / ("release63-" + name)).read_text(encoding="utf8")
        print("Local release payloads, ZIP contents and receipts match.")
