"""Build compact public receipts from a completed private QA pair. Does not run the game."""
import csv
import hashlib
import json
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET
import zlib

ref, old, now, old_arm, arm, proof, packaged, out = map(Path, sys.argv[1:])
if not __debug__:
    raise RuntimeError("Use Python without -O")


def text(path):
    return path.read_text(encoding="utf-8-sig")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read(path):
    return list(csv.DictReader(text(path).splitlines(), delimiter="\t"))


def write(leaf, rows):
    with (out / ("release63-" + leaf + ".tsv")).open("x", encoding="utf8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def viewport(first, second):
    data, other = first.read_bytes(), second.read_bytes()
    for x in (data, other):
        assert x[:8] == b"EW4CPPS\0" and struct.unpack_from("<I", x, 8)[0] == 29
        assert zlib.crc32(x[:-4]) == int.from_bytes(x[-4:], "little")
        assert x[-17] == 1 and struct.unpack_from("<f", x, len(x) - 8)[0] == 1
    # Last fields for a present V29 BattleViewport are three floats before the CRC.
    assert data[:-16] == other[:-16] and data[-8:-4] == other[-8:-4]
    return dict(file=second.name, prior=sha(first), actual=sha(second),
                common=hashlib.sha256(data[:-16] + data[-8:-4]).hexdigest(),
                before_x=data[-16:-12].hex(), before_y=data[-12:-8].hex(),
                after_x=other[-16:-12].hex(), after_y=other[-12:-8].hex())


previous = {x["group"]: x for x in read(ref / "blocked53-runs.tsv")}
prior_moves = read(ref / "blocked53-moves.tsv")
camera = [viewport(old_arm / f.name, f) for f in sorted(arm.glob("*.ew4save"))]
assert len(camera) == 7
runs = []
for r, name in enumerate(["r1relocated.ew4save", "r2attack.ew4save"], 1):
    group, base = f"play{r}", f"actual-{r}"
    row = previous[group].copy()
    assert row["engine"] == "cc2f141"
    row["engine"] = "84ace85"
    for leaf, field in [(".tsv", "raw_steps_sha"), (".log", "raw_log_sha")]:
        assert sha(old / (base + leaf)) == row[field] == sha(now / (base + leaf))
    assert sha(old_arm / name) == row["input_sha"]
    row["input_sha"] = sha(arm / name)
    end = base + ".ew4save"
    assert sha(old / end) == row["output_sha"]
    camera.append(viewport(old / end, now / end))
    row["output_sha"] = sha(now / end)
    raw = read(now / (base + ".tsv"))
    assert len(raw) == int(row["steps"])
    assert sum(int(x["reviews"]) for x in raw) == int(row["reviews"])
    assert sum(int(x["nodes"]) for x in raw) == int(row["total_nodes"])
    assert max(int(x["nodes"]) for x in raw) == int(row["peak"])
    assert all(x["accepted"] in {"-1", "1"} for x in raw)
    pub = [x for x in prior_moves if x["group"] == group]
    assert sum(x["accepted"] == "1" for x in raw) == sum(x["accepted"] == "1" for x in pub)
    for y in pub:
        x = raw[int(y["tick"]) - 1]
        assert all(y[k] == x[k] for k in x.keys() & y.keys())
    checks = text(proof / (base + ".log")).splitlines()
    assert len(checks) == 3
    assert all(f"R={r+1}\tseat=2\tall=1\tpos=1\tturn=1\tbattle=1\tplatform=1\tstrategy=1" in x for x in checks)
    assert [int("before_match=1" in x) for x in checks] == [0, 0, 1]
    # Earlier and current replays stop at round notice, the old desktop has acknowledged it.
    row.update(old_desk_full=1, prior_replay_full=1, actual_replay_full=1)
    runs.append(row)

old_tiles = [x for x in read(ref / "blocked53-tiles.tsv") if x["engine"] == "cc2f141"]
tiles = []
for when, name in [("before", "advance-0.xml"), ("after", "ready3-0.xml")]:
    xml = arm / name
    labels = [n.attrib.get("content-desc", "") for n in ET.parse(xml).iter("node")]
    for item in old_tiles:
        if item["phase"] == when:
            suffix = f"地块 {item['tile']} "
            choices = [x for x in labels if x.startswith(suffix)]
            assert len(choices) == 1 and choices[0] == item["text"], (when, suffix, choices, item["text"])
            tiles.append(dict(item, engine="84ace85", xml_sha=sha(xml)))

assert len(tiles) == 14
cfg = json.loads(text(packaged / "build.json"))
assert cfg["head"] == "84ace85d03394d8a769d269af395585e504f90fa"
assert read(packaged / "events.tsv") == read(ref / "blocked53-events.tsv")
for leaf in ["build.json", "checks.tsv", "events.tsv", "saves.tsv"]:
    value = text(packaged / leaf)
    assert ":\\" not in value and not {"home", "users"}.intersection(value.lower().split("/")) and "scratch" not in value.lower()
    with (out / ("release63-" + leaf)).open("x", encoding="utf8", newline="\n") as f:
        f.write(value)
write("runs", runs)
write("camera", camera)
write("tiles", tiles)
print("Wrote two linked trace digests, nine camera checks and fourteen actual tile readings.")
