"""Exercise presentation cell packing and the JVM reader without game data."""
import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from visual_grid import filename, pack_maps, unpack_map


def check(condition, message):
    if not condition:
        raise ValueError(message)


def rejects(call, *args):
    try:
        call(*args)
    except ValueError:
        return
    raise AssertionError("accepted bad data")


def compare(folder, original, packed, read):
    check(original.keys() == packed.keys(), "missing maps")
    report = {}
    for key, old in original.items():
        meta = packed[key]
        fields = {k: v for k, v in old.items() if k != "cells"}
        check(fields == {k: v for k, v in meta.items() if k != "cellTable"}, "metadata changed")
        image = read(filename(old["id"]))
        values = bytes(v for row in old["cells"] for v in row)
        check(values == unpack_map(old, read) == unpack_map(meta, read), "different map")
        (folder / "packed").write_bytes(image)
        (folder / "expected").write_bytes(values)
        run = subprocess.run(["java", "-cp", str(folder), "org.ew4.rebuild.VisualGridTest",
                              str(folder / "packed"), str(folder / "expected"), str(old["id"])],
                             check=True, text=True, capture_output=True, timeout=30)
        check(run.stdout.strip() == f"{old['id']} {len(old['cells'])}", "reader")
        report[key] = dict(id=old["id"], bytes=len(values), sha256=hashlib.sha256(values).hexdigest())
    print(json.dumps(report, sort_keys=True))


def fixture(folder):
    rows = [[(j * 10 + i) % 256 for i in range(10)] for j in range(27)]
    source = {"9": dict(id=5, cells=rows), "second": dict(id=6, cells=rows[::-1])}
    before = deepcopy(source)
    tables, grids = pack_maps(source)
    check(source == before and len(tables) == len(grids) == 2, "mutation or collision")
    compare(folder, source, tables, grids.__getitem__)
    a, b = grids.values()
    for blob in (b, a[:-1], a+b"x", b"X"+a[1:], a[:-1]+bytes([a[-1]^1])):
        rejects(unpack_map, tables["9"], lambda _: blob)
    rejects(unpack_map, dict(tables["9"], cells=rows), grids.__getitem__)
    rejects(pack_maps, {"one": source["9"], "two": source["9"]})
    for cell in ([], rows[0][:-1], rows[0] + [0], [-1]*10, [256]*10, [False]*10, [1.0]*10):
        rejects(pack_maps, {"a": dict(id=1, cells=[cell])})
    for bad in (0, 1.5, True, -1, 2**31):
        rejects(pack_maps, {"a": dict(id=bad, cells=rows)})


def actual(folder, legacy, candidate):
    name = "assets/visual/catalog.json"
    with ZipFile(legacy) as src, ZipFile(candidate) as dest:
        old, new = (json.loads(archive.read(name)) for archive in (src, dest))
        before, after = old.pop("maps"), new.pop("maps")
        check(old == new, "non-map metadata changed")
        expected, files = pack_maps(before)
        check(expected == after, "descriptor mismatch")
        for f, raw in files.items():
            check(dest.read("assets/visual/"+f) == raw, "wrong payload")
        compare(folder, before, after, lambda f: dest.read("assets/visual/"+f))
        # Match both equal-width maps to their own board, never by width alone.
        labels = {1:"europe.bin", 2:"america.bin", 1805:"global/world1805.bin", 3205:"theater/world1805.bin"}
        for key, record in after.items():
            board = dest.read("assets/"+labels[record["id"]])
            width, height = struct.unpack_from("<ii", board, 8)
            check(record["cellTable"]["count"] == width*height, "wrong board dimensions")
            check(key == ("world1805-theater.btl" if record["id"] == 3205 else str(width)), "scenario key")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apk-pair", nargs=2, metavar=("INLINE", "PACKED"), type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        subprocess.run(["javac", "--release", "8", "-encoding", "UTF-8", "-d", str(folder),
                        str(ROOT / "android/java/org/ew4/rebuild/VisualGrid.java"),
                        str(ROOT / "tests/VisualGridTest.java")], check=True, timeout=60)
        fixture(folder)
        if args.apk_pair:
            actual(folder, *args.apk_pair)


if __name__ == "__main__":
    main()
