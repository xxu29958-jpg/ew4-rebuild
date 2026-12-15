"""Verify the public timing ledger. Optional private trace directory regenerates the aggregates."""
import collections
import csv
import datetime
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
HERE = Path(__file__).resolve().parent
BUILD = json.loads((HERE / "release206-build.json").read_text(encoding="utf8"))


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def methods(trace, pid):
    raw = trace.read_bytes()
    offset = raw.index(b"SLOW")
    meta = raw[:offset].decode("utf8")
    header, listed = meta.split("*methods\n")
    assert "data-file-overflow=false" in header and "clock=dual" in header
    assert f"pid={pid}\n" in header and header.startswith("*version\n3\n")
    version, begin, _, stride = struct.unpack_from("<HHQH", raw, offset + 4)
    assert (version, begin, stride) == (3, 32, 14)
    threads = {int(i): t for i, t in (line.split("\t") for line in
               header.split("*threads\n")[1].splitlines())}
    names = {}
    for line in listed.split("*end")[0].splitlines():
        key, cls, name, *_ = line.split("\t")
        names[int(key, 16)] = (cls, name)
    expected = int(re.search(r"num-method-calls=(\d+)", header)[1])
    assert len(raw) - offset - begin == stride * expected
    main, = [x for x in threads if threads[x] == "main"]
    worker, = [x for x in threads if threads[x].startswith("pool-")]
    stack = collections.defaultdict(list)
    prev = {}
    totals = collections.Counter()
    for tid, tagged, cpu, elapsed in struct.iter_unpack("<HIII", raw[offset+begin:]):
        if tid not in (main, worker):
            continue
        before, wall = prev.get(tid, (cpu, elapsed))
        assert 0 <= before <= cpu
        # CPU time is the sole clock used for the sampled costs.
        if wall > elapsed:
            totals[("main" if tid == main else "worker")+"_wall_regressions"] += 1
        if cpu > before:
            # A sample changes several frames at a common time. Bill the previous
            # stack once. First/last unsampled intervals are outside this total.
            us = cpu - before
            path = [names[i] for i in stack[tid] if names[i][0].startswith("org.ew4.rebuild.")]
            def contains(cls, fn):
                return ("org.ew4.rebuild." + cls, fn) in path
            key = "main" if tid == main else "worker"
            totals[key+"_intervals"] += 1
            totals[key+"_us"] += us
            if tid == main and contains("MainActivity", "onCreate"):
                totals["create_us"] += us
                if contains("BattlefieldArt", "<init>"):
                    totals["art_us"] += us
                    if contains("BattlefieldArt", "json"):
                        totals["art_json_us"] += us
            if tid == worker:
                if contains("BattlefieldArt", "prepareAnimations"):
                    totals["animations_us"] += us
                elif contains("DisplaySnapshot", "apply"):
                    totals["apply_us"] += us
                elif contains("MainActivity", "nativeDisplaySnapshot"):
                    totals["display_us"] += us
        prev[tid] = cpu, elapsed
        op = tagged & 3
        method = tagged - op
        if not op:
            stack[tid].append(method)
        else:
            assert op in (1, 2) and stack[tid].pop() == method
    return dict(totals)


def perfetto(trace, processor):
    result = subprocess.check_output([processor, "query", "--format", "csv", trace,
                                      (HERE / "launch207.sql").read_text("utf8")], timeout=90)
    rows = [s for s in csv.reader(result.decode("utf8").splitlines()) if s]
    assert rows[0] == ["stage", "metric", "value"]
    stages = {}
    for stage, key, value in rows[1:]:
        assert key not in stages.setdefault(stage, {})
        stages[stage][key] = int(value)
    return stages


def record(folder, processor=None):
    r = json.loads((folder / "summary.json").read_text(encoding="utf8"))
    profiling = folder.name == "art-methods"
    trace, = folder.glob("*.trace" if profiling else "*.pftrace")
    assert r["bytes"] == trace.stat().st_size and r["trace"] == digest(trace)
    log = (folder / "launch-timeline.log").read_text(encoding="utf8").splitlines()
    def stamp(part):
        row, = [row for row in log if part in row]
        return datetime.datetime.strptime("2026-" + row[:18], "%Y-%m-%d %H:%M:%S.%f")
    start = stamp("START u0 ")
    for name, part in [("display", "Displayed org.ew4."), ("resume", "EW4Rebuild: resume "),
                       ("ready", "EW4Challenge: ready ")]:
        r[name+"_ms"] = round((stamp(part) - start).total_seconds()*1000)
    assert not any(re.search("ANR in|FATAL EXCEPTION|EW4Candidate:|player-move|end-turn ", line) for line in log)
    info = (folder / "start.log").read_text(encoding="utf8")
    fields = dict(re.findall(r"^(\w+): (.+)$", info, re.M))
    r["status"] = fields["Status"]
    r["wait_ms"] = int(fields["WaitTime"])
    r["total_ms"] = int(fields["TotalTime"]) if "TotalTime" in fields else None
    r["metrics"] = (methods(trace, r["pid"]) if profiling else
                    perfetto(trace, processor) if processor else
                    json.loads((folder / "metrics.json").read_text(encoding="utf8")))
    return r


def check(row, name):
    assert row["apk"] == BUILD["sha256"]["1805-Android.apk"]
    assert row["abi"] == ("arm64-v8a" if name == "arm" else "x86_64")
    assert row["library"] == BUILD["android"]["libraries"]["lib/"+row["abi"]+"/libew4_android.so"]
    assert all(0 < row[k] < row["ready_ms"] for k in ("display_ms", "resume_ms"))
    assert (row["status"] == "timeout") == (row["total_ms"] is None) == (name == "arm")
    assert len(row["trace"]) == 64
    stages = row["metrics"]
    if name == "art-methods":
        assert stages["main_us"] >= stages["create_us"] >= stages["art_us"] >= stages["art_json_us"] > 0
        assert stages["worker_us"] >= sum(stages[k+"_us"] for k in ("animations", "apply", "display"))
        print(name, stages)
        return
    start = stages["startup"]
    assert start["loss_stats"] == 0 and row["pid"] == start["pid"]
    assert 0 < start["launch_cold"] < row["ready_ms"] * 1000000
    assert set(stages) == {"startup", "create", "first_frame", "load", "map"}
    for key in ("create", "first_frame", "load", "map"):
        s = stages[key]
        assert s["cpus"] == 2 and all(v >= 0 for v in s.values())
        assert s["duration"] == sum(v for k, v in s.items() if k.startswith("thread_"))
        assert s["cpu_main"] == s["thread_Running"]
        assert s["duration"] * 2 == sum(v for k, v in s.items() if k.startswith("cpu_"))
        print(name, key, "ms", *(round(v/1e6, 2) for v in (
            s["duration"], s["cpu_main"], s.get("thread_R", 0)+s.get("thread_R+", 0), s.get("cpu_worker", 0))))


if __name__ == "__main__":
    packet = HERE / "launch207.json"
    assert hashlib.sha256(packet.read_bytes().replace(b"\r\n", b"\n")).hexdigest() == (
        "9fc2a2d62f02795e173d25186a6308785a86791cd51c08e062f8308ae5efc7fc")
    values = json.loads(packet.read_text(encoding="utf8"))
    assert set(values) == {"arm", "x64", "art-methods"}
    if len(sys.argv) not in (1, 3):
        raise SystemExit("Optional trace directory and trace processor path expected")
    for name, row in values.items():
        check(row, name)
        if len(sys.argv) == 3:
            assert row == record(Path(sys.argv[1]) / name, sys.argv[2])
