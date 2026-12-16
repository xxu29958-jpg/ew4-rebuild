"""Rebuild the unchanged order fields plus measured search charges.
Run with Python 3.11+, optionally followed by a complete delivery directory.
No game, platform process, executable or remote data needed.
"""

from collections import Counter
from pathlib import Path
import csv
import hashlib
import io
import json
import runpy
import sys
import zipfile

if not __debug__:
    raise RuntimeError("assertions required")
here = Path(__file__).resolve().parent
old = runpy.run_path(str(here / "verify-release206.py"))
prior = old["table"]
HERE = here
reference = "06f202a5b85ffab17127996f8f6e138e96d8801d"


def load(name):
    with (here / name).open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f, delimiter="\t", strict=True))
        assert rows and all(None not in r and None not in r.values() for r in rows)
        return rows


def digest(data):
    return hashlib.sha256(data).hexdigest()


def render(rows):
    data = io.StringIO(newline="")
    writer = csv.DictWriter(data, list(rows[0]), delimiter="\t", lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return data.getvalue().encode()


def key(r):
    return r["cycle"], r["tick"]


def get(name):
    if name in {"directives", "events", "checks"}:
        return prior(name)
    if name == "steps":
        prices = {key(r): r["nodes"] for r in get("reviews")}
        return [dict(x, nodes=prices.get(key(x), "0")) for x in prior("steps")]
    return load("release220-" + name + ".tsv")


def check_archive():
    old["packet"]()
    identity = json.loads((here / "release220-digests.json").read_text("utf8"))
    for name in ("directives", "events", "checks", "steps", "reviews", "options", "runs", "tiles", "saves"):
        assert digest(render(get(name))) == identity.pop(name)
    assert digest(render(load("save-pairs220.tsv"))) == identity.pop("pairs")
    assert digest((here / "release220-build.json").read_bytes().replace(b"\r\n", b"\n")) == identity.pop(
        "build"
    )
    assert not identity


def compare(before, after, mutable):
    assert set(before) == set(after)
    assert {k for k in after if after[k] != before[k]} <= set(mutable)


def verify_plans():
    stats = Counter()
    choices = {}
    for a, b in zip(prior("options"), get("options"), strict=True):
        compare(a, b, ("mean", "tail", "total", "nodes", "visits", "replies"))
        delta = int(b["visits"]) - int(a["visits"])
        assert delta >= 0
        if b["feasible"] == "0":
            assert all(b[k] == "0" for k in ("visits", "depth", "stage", "chosen", "nodes"))
        else:
            assert int(b["visits"]) > 0
        g = choices.setdefault(key(b), {})
        assert b["id"] not in g
        g[b["id"]] = b
        stats.update(options=1, extra=delta, more=delta > 0, score=b["total"] != a["total"])
    for a, b in zip(prior("reviews"), get("reviews"), strict=True):
        compare(a, b, ("nodes", "score", "draws"))
        group = choices.pop(key(b))
        assert len(group) == int(b["candidates"]) and all(r["seat"] == b["seat"] for r in group.values())
        assert sum(int(r["nodes"]) for r in group.values()) == int(b["nodes"]) <= 96
        (winner,) = [r for r in group.values() if r["chosen"] == "1"]
        assert (winner["feasible"], winner["id"], winner["label"], winner["total"]) == (
            "1",
            b["winner"],
            b["label"],
            b["score"],
        )
        d = int(b["draws"]) - int(a["draws"])
        assert d >= 0
        stats.update(
            seats=1,
            old=int(a["draws"]),
            draws=int(b["draws"]),
            extra_panels=d > 0,
            charged=a["nodes"] != b["nodes"],
            changed=b["score"] != a["score"],
        )
    assert not choices
    assert stats == dict(
        options=516,
        extra=52,
        more=40,
        score=18,
        seats=64,
        old=257,
        draws=278,
        extra_panels=16,
        charged=25,
        changed=7,
    )
    print("national decisions", dict(stats))


def verify_traces():
    rows = get("steps")
    assert len(rows) == 1215
    for row, a in zip(rows, prior("steps"), strict=True):
        compare(a, row, ("nodes",))
    for index, (new, base) in enumerate(zip(get("runs"), prior("runs"), strict=True), 1):
        compare(base, new, ("nodes", "input_sha", "output_sha", "raw_steps_sha", "raw_log_sha"))
        assert all((new[field] == base[field]) == (index == 1) for field in ("input_sha", "output_sha"))
        assert new["rejected"] == "0" and new["endpoint_checks"] == "3"
        steps = [v for v in rows if int(v["cycle"]) == index]
        assert len(steps) == int(new["steps"])
        assert sum(int(r["nodes"]) for r in steps) == int(new["nodes"]) and int(new["peak"]) == 96
        assert sum(int(r["reviews"]) for r in steps) == int(new["reviews"]) == 32
        assert all(r["same_rng"] == "1" for r in steps if r["mode"] == "6")
        orders = [r for r in steps if r["accepted"] == "1"]
        result = old["combat"](orders)
        assert result[0] == int(new["settled"])
        print("window", index, new["nodes"], result)


def verify_saves():
    pairs = load("save-pairs220.tsv")
    assert [int(r["pair"]) for r in pairs] == list(range(1, 10))
    assert [r["raw"] for r in pairs] == [r["viewport"] for r in pairs] == list("111100010")
    assert all(
        r[k] == "1"
        for r in pairs
        for k in (
            "state",
            "turn",
            "position",
            "platform",
            "strategy",
            "battle",
            "old_view_rebuilds",
            "new_view_rebuilds",
        )
    )
    changed = set()
    for a, b in zip(prior("saves"), get("saves"), strict=True):
        compare(a, b, ("sha256",))
        if a != b:
            changed.add(b["source"])
        assert b["version"] == "29"
    assert changed == {"arm/" + k + ".ew4save" for k in ("r2attack", "r3wait", "r3ready")}
    assert all(
        all(
            row[k].endswith("=1")
            for k in ("game_state", "position", "turn", "battle_rng", "platform_rng", "strategy_rng")
        )
        for row in get("checks")
    )
    files = {v["source"]: v["sha256"] for v in get("saves")}
    assert len(files) == 11
    for v, k in zip(get("runs"), ("r1relocated", "r2attack"), strict=True):
        assert v["input_sha"] == files["arm/" + k + ".ew4save"]
    tiles = {(r["phase"], r["tile"]): r for r in get("tiles")}
    base = {(r["phase"], r["tile"]): r for r in prior("tiles")}
    assert len(tiles) == 18 and len(tiles.keys() & base.keys()) == 15
    for k in tiles.keys() & base.keys():
        compare(base[k], tiles[k], ("xml_sha",))
    for phase in ("target", "before", "after"):
        assert tiles[phase, "7015"]["owner"] == "2" and tiles[phase, "6797"]["owner"] == "14"
        assert ("143/143" if phase == "target" else "116/143") in tiles[phase, "6797"]["text"]
        assert "290/290" in tiles[phase, "7230"]["text"]


def verify_build(root=None):
    cfg = json.loads((HERE / "release220-build.json").read_text("utf8"))
    assert cfg["head"] == reference and cfg["previous_engine"] == old["BUILD"]
    assert cfg["config"] == dict(enhanced_GU="11", comparison_nodes=96, save_version=29)
    assert cfg["source_hashes"] == 663 and cfg["native_dependencies_per_abi"] == 227
    assert cfg["android_launcher_command"] == ["ok", "ok"] and cfg["signed_package_verified"]
    assert cfg["android"]["signed_apk_on_device"] == cfg["sha256"]["1805-Android.apk"]
    assert cfg["windows"]["process_image"] == cfg["sha256"]["1805-Windows/TheaterDesk.exe"]
    assert cfg["android"]["loaded_arm64"] == cfg["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"]
    assert cfg["paired_modes"] == dict(normal=43, fast=44)
    assert cfg["load_events"] == dict(u_considered=64, g_field=23)
    assert not cfg["physical_phone_verified"] and not cfg["long_run_includes_this_revision"]
    assert cfg["requires_owner_acceptance"] and cfg["old_release_state_equal"] == [True, True]
    assert cfg["old_release_input_bytes_equal"] == cfg["old_release_endpoint_bytes_equal"] == [True, False]
    assert len(set(cfg["windows_processes"])) == len(set(cfg["android_processes"])) == 2
    events = get("events")
    assert len(events) == 87 and all(v["mask"] == "3" for v in events)
    assert Counter(v["mode"] for v in events) == cfg["paired_modes"]
    assert Counter(v["event"] for v in events) == cfg["load_events"]
    if root is None:
        return
    for name in ("checks", "saves", "events"):
        assert (root / (name + ".tsv")).read_bytes().replace(b"\r\n", b"\n") == render(get(name))
    assert (root / "build.json").read_bytes().replace(b"\r\n", b"\n") == (
        here / "release220-build.json"
    ).read_bytes().replace(b"\r\n", b"\n")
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

    print("ZIP, APK, libraries, application files and recorded executable identity verified.")


if __name__ == "__main__":
    if len(sys.argv) > 2:
        raise SystemExit("expected optional delivery directory")
    check_archive()
    verify_plans()
    verify_traces()
    verify_saves()
    verify_build(Path(sys.argv[1]) if len(sys.argv) == 2 else None)
