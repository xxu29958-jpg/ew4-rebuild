"""Run only a frozen 1805 final on Windows, or audit one existing run offline."""
import argparse
import ctypes as ct
import datetime as dt
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import time

from soak_report import (DAY, SCENARIO, digest, entry_log, exchange_log, report, schedule,
                         verify_activation, verify_opening, verify_saves)

ASSETS = {SCENARIO, "combat-catalog.txt", "content-id.txt", "theater/world1805.bin",
          "theater/command-centers.txt", "theater/command-roster.txt",
          "theater/1805-1.btl", "theater/1805-2.btl"}


def frozen(path):
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    if (data.get("release") != "final" or not re.fullmatch("[0-9a-f]{40}", data.get("build", ""))
            or data.get("operators") != "11" or set(data.get("assets", {})) != ASSETS):
        raise ValueError("requires a frozen final build, G/U 11 and the complete asset manifest")
    files = {}
    for role in ("observer", "windows", "android"):
        entry = data[role]
        files[role] = (path.parent / entry["path"]).resolve(strict=True)
        if digest(files[role]) != entry["sha256"]:
            raise ValueError("frozen file mismatch " + role)
    receipt = (path.parent / data["activation"]["path"]).read_bytes()
    verify_activation(receipt, data["build"], data["observer"]["sha256"], client_hashes(data))
    assets = (path.parent / data["asset_root"]).resolve(strict=True)
    for name, expected in data["assets"].items():
        if digest(assets / name) != expected:
            raise ValueError("asset mismatch " + name)
    if files["observer"].name != "ew4-playthrough.exe":
        raise ValueError("unexpected observer")
    return data, files["observer"], assets, receipt


def client_hashes(data):
    return {k: data[k]["sha256"] for k in ("windows", "android", "activation")}


def disk_snapshot(root, *, startup=False):
    # Keep the original run floors. At admission allow 3 GiB for logs and
    # another 3 GiB on each volume for unrelated writes during the day.
    scratch = shutil.disk_usage(root).free
    system = shutil.disk_usage(os.environ["SystemDrive"] + "/").free
    scratch_floor = (38 if startup else 32) * 2**30
    system_floor = (23 if startup else 20) * 2**30
    low = []
    if scratch <= scratch_floor:
        low.append("scratch")
    if system <= system_floor:
        low.append("system")
    return dict(scratch_free_bytes=scratch, system_free_bytes=system,
                scratch_floor_bytes=scratch_floor, system_floor_bytes=system_floor, low=low)


def preflight(output):
    root = Path(os.environ["GAME_BUILD_SCRATCH"]).resolve(strict=True)
    if os.name != "nt" or root.drive.lower() != "e:" or root.name != "ew4-1805":
        raise ValueError("run the EW4 disk preflight first")
    if output.resolve().parent != root or output.exists():
        raise ValueError("choose a fresh direct child of GAME_BUILD_SCRATCH")
    disk = disk_snapshot(root, startup=True)
    if disk["low"]:
        raise RuntimeError(f"insufficient disk reserve: {json.dumps(disk)}")
    # Only inspect names/arguments. Never stop unrelated devices or jobs.
    check = ("$ErrorActionPreference='Stop'\n"
             "if (Get-CimInstance Win32_Process | Where-Object {"
             "$_.Name -eq 'ew4-playthrough.exe' -or "
             "($_.Name -match '^(qemu-system-.*|emulator)\\.exe$' -and $_.CommandLine -match 'EW4')"
             "}) { exit 2 }")
    sp.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", check],
           check=True, timeout=30, creationflags=sp.CREATE_NO_WINDOW)
    return root, disk


def awake_time():
    ticks = ct.c_uint64()
    if not ct.windll.kernel32.QueryUnbiasedInterruptTime(ct.byref(ticks)):
        raise OSError("cannot check awake time")
    return ticks.value / 1e7


class Memory(ct.Structure):
    _fields_ = [("cb", ct.c_ulong), ("faults", ct.c_ulong), ("peak", ct.c_size_t),
                ("rss", ct.c_size_t), ("other", ct.c_size_t * 6)]


def sample(proc):
    info = Memory()
    info.cb = ct.sizeof(info)
    handle = ct.c_void_p(int(proc._handle))
    if not ct.windll.psapi.GetProcessMemoryInfo(handle, ct.byref(info), info.cb):
        raise OSError("process memory sample failed")
    return dict(peak=info.peak, rss=info.rss)


def last_round(folder):
    try:
        with (folder / "rounds.tsv").open("rb") as f:
            f.seek(max(0, f.seek(0, 2) - 2048))
            for line in reversed(f.read().splitlines()):
                fields = line.split(b"\t")
                if len(fields) > 30 and fields[0].isdigit():
                    return int(fields[0])
    except (FileNotFoundError, PermissionError):
        pass
    return 0


def monitor(proc, folder, elapsed, emit, seat):
    last = 0
    opening_version = None
    progress = time.monotonic()
    next_sample = 0
    try:
        while proc.poll() is None:
            wall, awake = elapsed()
            now = time.monotonic()
            if abs(wall - awake) > 20:
                return "sleep_or_time_discontinuity"
            disk = disk_snapshot(folder.parent)
            if disk["low"]:
                emit("space_floor", disk=disk)
                return "space_floor"
            current = last_round(folder)
            if current > last:
                progress, last = now, current
            if now - progress > 600:
                return "round_stall_600s"
            if wall >= DAY:
                return "deadline_current_game_incomplete"
            # The observer closes the initial checkpoint before its first snapshot.
            # Checking a file just because it exists could race that first write.
            if last and opening_version is None:
                try:
                    opening_version = verify_opening(folder, seat)
                except ValueError:
                    return "opening_save_verification_failed"
                try:
                    entry_log(folder)
                    exchange_log(folder)
                except (OSError, ValueError):
                    return "observer_evidence_failed"
                next_sample = 0
            if now >= next_sample:
                emit("sample", round=last, opening_version=opening_version, disk=disk, **sample(proc))
                next_sample = now + 30
            try:
                proc.wait(timeout=max(0.01, min(4, DAY - wall)))
            except sp.TimeoutExpired:
                pass
        return "game_error" if proc.returncode else "game_end"
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=15)


def run_games(root, exe, assets, expected, elapsed, emit):
    index = 0
    while elapsed()[0] < DAY:
        disk = disk_snapshot(root)
        if disk["low"]:
            emit("space_floor", disk=disk)
            return "space_floor"
        if digest(exe) != expected:
            return "binary_changed"
        name, seat, seed = schedule(index)
        dest = root / name
        cmd = [exe, "observe", assets, SCENARIO, str(seat), str(seed), "enhanced",
               "enhanced", "steady", "domination", "1000000", dest, "standard"]
        log = root / (name + ".log")
        emit("game_start", name=name, seat=seat, seed=seed)
        with log.open("xb") as out:
            proc = sp.Popen(cmd, cwd=root, stdout=out, stderr=sp.STDOUT,
                            creationflags=sp.CREATE_NO_WINDOW | sp.BELOW_NORMAL_PRIORITY_CLASS)
            result = monitor(proc, dest, elapsed, emit, seat)
        if result != "game_end":
            if result != "space_floor":  # Already emitted at the failing measurement.
                emit(result, code=proc.returncode)
            return "deadline" if result == "deadline_current_game_incomplete" else result
        info = json.loads(log.read_text(encoding="utf-8").splitlines()[-1])
        recorded = dict(result=info, initial_sha256=digest(dest / "initial.ew4save"),
                        terminal_sha256=digest(dest / "final.ew4save"))
        # A quick game may have finished before the first sample.
        try:
            recorded["entry_sha256"] = digest(entry_log(dest))
            recorded["exchange_sha256"] = digest(exchange_log(dest))
        except (OSError, ValueError):
            emit("game_end", **recorded)
            return "observer_evidence_failed"
        emit("game_end", **recorded)
        if type(info.get("player_won")) is not bool:
            return "nonterminal_limit"
        try:
            verify_saves(dest, seat, recorded)
        except ValueError:
            return "save_verification_failed"
        index += 1
    return "deadline"


def run_final(manifest, output):
    data, source, assets, receipt = frozen(manifest)
    root, disk = preflight(output)
    output = output.resolve()
    # Windows closes the exclusive file on process exit, including exceptions.
    lock = root / "natural-1805.lock"
    with open(lock, "xb", opener=lambda p, f: os.open(p, f | os.O_TEMPORARY)):
        output.mkdir()
        (output / "activation.json").write_bytes(receipt)
        exe = output / source.name
        shutil.copyfile(source, exe)
        expected = data["observer"]["sha256"]
        start, up = time.time(), awake_time()

        def elapsed():
            return time.time() - start, awake_time() - up

        def emit(event, **extra):
            wall, awake = elapsed()
            record = dict(event=event, utc=dt.datetime.now(dt.timezone.utc).isoformat(),
                          wall_s=round(wall, 3), awake_s=round(awake, 3), **extra)
            with (output / "timeline.jsonl").open("a", encoding="utf-8") as f:
                print(json.dumps(record), file=f)

        emit("begin", release="final", build=data["build"], sha256=expected, script=digest(Path(__file__)),
             operators=data["operators"], assets=data["assets"], manifest_sha256=digest(manifest),
             client_hashes=client_hashes(data), disk=disk)
        reason = "supervisor_error"
        try:
            reason = run_games(output, exe, assets, expected, elapsed, emit)
            if frozen(manifest)[0] != data:
                reason = "manifest_changed"
        except BaseException:
            reason = "supervisor_error"
            raise
        finally:
            emit("finished", reason=reason)
            result = report(output, output / "report")
        return result["final_run_verified"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    offline = actions.add_parser("report", help="only read existing logs and saves")
    offline.add_argument("run", type=Path)
    offline.add_argument("output", type=Path)
    for name in ("check", "run-final"):
        cmd = actions.add_parser(name)
        cmd.add_argument("manifest", type=Path)
        cmd.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.action == "report":
        report(args.run, args.output)
    elif args.action == "check":
        frozen(args.manifest)
        _, disk = preflight(args.output)
        print("Final files and disk checked. No game started.", json.dumps(disk))
    else:
        return 0 if run_final(args.manifest, args.output) else 1


if __name__ == "__main__":
    raise SystemExit(main())
