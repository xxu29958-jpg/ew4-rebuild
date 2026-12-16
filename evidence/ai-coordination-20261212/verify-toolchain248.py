"""Audit portable build metadata. Pass a build evidence folder to compare local receipts."""
import hashlib
import json
from pathlib import Path
import re
import sys


def check(ok, what):
    if not ok:
        raise ValueError(what)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def observed(root):
    receipts = {}
    for build, mode, compiler, count, logs in (
        ("gcc-build", "ON", "GNU", 150, ["gcc-tests", "gcc-fixed-test"]),
        ("win-ON", "ON", "MSVC", 21, ["win-ON-tests", "win-ON-wave"]),
        ("win-OFF", "OFF", "MSVC", 21, ["win-OFF-tests", "win-OFF-wave"])
    ):
        folder = root / build
        cache = (folder / "CMakeCache.txt").read_text(encoding="utf-8").splitlines()
        for name, val in (("EW4_1805_CANDIDATE", mode), ("EW4_WITH_GLOBAL_EXPANSION", "ON")):
            check([s for s in cache if s.startswith(name + ":")] == [name + ":BOOL=" + val], name)
        inputs = json.loads((folder / "compile_commands.json").read_bytes())
        flags = {"-Wall", "-Wextra", "-Wpedantic", "-Werror", "-O3"} if compiler == "GNU" else {"/W4", "/WX", "/O2"}
        enabled = []
        for item in inputs:
            command = item["command"]
            words = set(command.split())
            check(flags <= words and "-Wno-" not in command and "/WX-" not in command, "strict flags")
            if "EW4_1805_CANDIDATE" in command:
                check(mode == "ON" and ("-DEW4_1805_CANDIDATE=1" in words or
                      "/DEW4_1805_CANDIDATE=1" in words), "candidate macro")
                enabled.append(Path(item["file"]).name)
        check(len(inputs) == 227 and len(enabled) == (187 if mode == "ON" else 0), "unit counts")
        if mode == "ON":
            check({"ai_execution.cpp", "ai_oep_rollout.cpp", "ai_front_economy.cpp"} <= set(enabled), "missing runtime")
        observed_tests = {}
        log_ids = {}
        for i, name in enumerate(logs):
            log = root / (name + ".log")
            log_ids[name] = digest(log)
            rows = re.findall(r"Test\s+#(\d+): (\S+) \.+(\*{3}Failed| +Passed)", log.read_text(encoding="utf-8-sig"))
            check(rows, name)
            for n, test, outcome in rows:
                key = n + ":" + test
                passed = outcome.strip() == "Passed"
                if key in observed_tests:
                    check(i == 1 and compiler == "GNU" and not observed_tests[key] and passed, "repeat")
                if not passed:
                    check(compiler == "GNU" and i == 0 and key == "84:duel-record-same-round-recruit", "failure")
                observed_tests[key] = passed
        check(len(observed_tests) == count and all(observed_tests.values()), "test coverage")
        info = dict(mode=mode, compiler=compiler, tests=count, units=len(inputs),
                    enabled=len(enabled), logs=log_ids, binary=digest(folder / "ew4-playthrough.exe"))
        if mode == "ON":
            replay = root / (build + "-first.log")
            bill = json.loads(replay.with_suffix(".log.bill").read_bytes())
            check(bill["code"] == bill["stderr"] == 0 and bill["sha"] == digest(replay), "child bill")
            check(replay.read_text(encoding="utf8").strip() ==
                  "Replayed 41991 steps, complete state and battle, platform and strategy random states match",
                  "missing verified replay")
            info["replay"] = bill
        receipts[build] = info
    return receipts


if __name__ == "__main__":
    here = Path(__file__).resolve().parent
    record = json.loads((here / "toolchain248.json").read_bytes())
    for path, sha in record["sources"].items():
        # Git may materialize text files with platform line endings.
        data = (here.parents[1] / path).read_bytes().replace(b"\r\n", b"\n")
        check(hashlib.sha256(data).hexdigest() == sha, path)
    if len(sys.argv) == 2:
        check(observed(Path(sys.argv[1])) == record["observations"], "local observations")
    elif len(sys.argv) != 1:
        raise SystemExit("usage: verify-toolchain248.py [evidence]")
    print("source snapshot checked", "and local build receipts checked" if len(sys.argv) == 2 else "(no local logs)")
