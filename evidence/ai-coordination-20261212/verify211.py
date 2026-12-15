"""Public accounting for the Android visual grid trial. Supply private traces optionally."""
import hashlib
import json
from pathlib import Path
import re
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from profile207 import BUILD, record


def packet(filename, expected):
    data = (HERE / filename).read_bytes().replace(b"\r\n", b"\n")
    assert hashlib.sha256(data).hexdigest() == expected
    return json.loads(data)


def check_artifact(artifact):
    assert artifact["native_head"] == "7fefbbf5f763ec4dce3c5336d6ca4b7a33c68ba7"
    assert artifact["previous_apk"] == BUILD["sha256"]["1805-Android.apk"]
    assert artifact["same_payloads"] == 2008 and set(artifact["dex"]) == {"classes.dex"}
    assert artifact["apk_sha256"] == "3c0166e0221df749b4c14d0ef77ffe00b31caf56fa67abf184bc971fe5d7985a"
    items = artifact["maps"]
    sizes = {"79": (1, 5372), "55": (2, 4180), "216": (1805, 32400),
             "world1805-theater.btl": (3205, 32400)}
    assert set(items) == set(sizes)
    assert len({x["sha256"] for x in items.values()}) == 4
    names = {"assets/visual/catalog.json", "classes.dex"}
    for key, (map_id, count) in sizes.items():
        assert (items[key]["id"], items[key]["bytes"]) == (map_id, count * 10)
        names.add(f"assets/visual/grid-{map_id}.bin")
    assert sorted(names) == artifact["changed_files"]
    assert artifact["grid_bytes"] == sum(12 + x["bytes"] for x in items.values())
    print("catalog bytes", artifact["old_catalog_bytes"], artifact["new_catalog_bytes"],
          "sidecars", artifact["grid_bytes"], "signed APK delta", artifact["after"] - artifact["before"])


def check_launch(artifact, name, row, old):
    assert row["apk"] == artifact["apk_sha256"] and old["apk"] == artifact["previous_apk"]
    assert row["abi"] == old["abi"] == ("arm64-v8a" if name == "arm" else "x86_64")
    assert row["library"] == old["library"] == BUILD["android"]["libraries"]["lib/"+row["abi"]+"/libew4_android.so"]
    assert row["ui"] == {"player_round": True, "source": True}
    assert 0 < row["display_ms"] < row["ready_ms"] and 0 < row["resume_ms"] < row["ready_ms"]
    assert row["status"] in {"ok", "timeout"} and (row["status"]=="timeout") == (row["total_ms"] is None)
    assert all(re.fullmatch(r"[0-9a-f]{64}", row[k]) for k in ("trace", "screen"))
    if len(sys.argv) == 3:
        folder = Path(sys.argv[1])/name
        actual = record(folder, sys.argv[2])
        assert actual == {k:v for k,v in row.items() if k not in ("screen","memory_kb","ui")}
        assert hashlib.sha256((folder/"scene.png").read_bytes()).hexdigest() == row["screen"]
    m, before = row["metrics"], old["metrics"]
    print(name, "display/ready ms", old["display_ms"], old["ready_ms"], row["display_ms"], row["ready_ms"])
    if name == "art-methods":
        assert m["main_us"] >= m["create_us"] >= m["art_us"] >= m["art_json_us"] > 0
        assert m["worker_us"] >= sum(m[x+"_us"] for x in ("animations", "apply", "display"))
        print("JSON sample us", before["art_json_us"], m["art_json_us"])
        return
    assert set(m) == {"startup", "create", "first_frame", "load", "map"}
    assert m["startup"]["pid"] == row["pid"] and m["startup"]["loss_stats"] == 0
    assert 0 < m["startup"]["launch_cold"] < 1e6 * row["ready_ms"]
    assert m["create"]["bitmap_count"] == before["create"]["bitmap_count"] == 66
    for key in ("create", "first_frame", "load", "map"):
        s = m[key]
        assert s["cpus"] == 2 and min(s.values()) >= 0
        assert s["duration"] == sum(v for k,v in s.items() if k.startswith("thread_"))
        assert s["cpu_main"] == s["thread_Running"]
        assert 2*s["duration"] == sum(v for k,v in s.items() if k.startswith("cpu_"))
        print(name, key, "duration/main/worker ms", *(round(s.get(k, 0)/1e6, 3)
              for k in ("duration", "cpu_main", "cpu_worker")))


def check_scene(scene):
    for name, n, size in (("initial", 4, 56), ("moved", 2, 62)):
        records = scene[name]
        assert len(records) == n and records["before"]["nodes"] == size
        assert all(v == records["before"] for v in records.values())
    saves = scene["saves"]
    assert saves["before"] == saves["arm"] and saves["arm"]["seq"] == 3
    assert saves["restored"]["seq"] == 4
    assert {(s["version"],s["bytes"]) for s in saves.values()} == {(29, 1552112)}
    assert scene["reload_changes"] == [12, *range(1552108,1552112)]
    assert scene["selection"] == {"before":62, "after":61, "reset":["undo_move"]}
    motion = scene["motion"]
    changed = scene["images"]["after_move"]["changed"]
    assert all(0 <= changed - r[2] <= r[1] <= 1920*1080 for r in motion)
    for a,b in zip(motion, motion[1:]):
        assert a[0] < b[0] and a[1] <= b[1] and a[2] >= b[2]
    assert motion[-1][0] == 18 and motion[-1][2] == len(scene["unmatched_green"]) == 4
    _, _, _, x0, y0, x1, y1 = motion[-1]
    for x,y,before,after in scene["unmatched_green"]:
        assert x0 <= x < x1 and y0 <= y < y1 and abs(before-after) == 1
    print("moved image changes", changed, "overlap", changed-motion[-1][2], "unmatched", motion[-1][2])


if __name__ == "__main__":
    if len(sys.argv) not in (1,3):
        raise SystemExit("Optional trace directory and processor path expected")
    old = packet("launch207.json", "9fc2a2d62f02795e173d25186a6308785a86791cd51c08e062f8308ae5efc7fc")
    new = packet("grid211.json", "a9c8b0c8f76c2d5e16143d42b30d22a562d6f6e3390bd9de461670acb423b54b")
    check_artifact(new["artifact"])
    assert set(new["startup"]) == set(old) == {"arm", "x64", "art-methods"}
    for name, row in new["startup"].items():
        check_launch(new["artifact"], name, row, old[name])
    check_scene(new["comparison"])
