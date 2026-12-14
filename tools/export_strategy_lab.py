"""Export an isolated C++20 / Python research kit from committed sources, never the worktree."""
from __future__ import annotations

import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
RECORDS = "evidence/ai-coordination-20261212/"
FIXTURES = ("bounded_search", "group_selection", "evolution", "portfolio",
            "risk_random", "probability", "spatial", "allocation", "forecast", "methods", "itinerary", "cover", "mixture")
INCLUDE = {"cmake/StrategyLab.cmake", "tools/export_strategy_lab.py", "tests/portable_panels.py",
           "tests/portable_calibration.py", "tests/portable_calibration_test.cpp",
           "examples/dispatch/CMakeLists.txt", "examples/dispatch/README.md",
           "examples/dispatch/events.tsv", "examples/dispatch/networks.txt",
           "examples/dispatch/review.html.in",
           *(f"tests/{test}_test.cpp" for test in FIXTURES),
           *(RECORDS + "relay90-" + name for name in ("tune.tsv", "held.tsv", "fit.json",
                                                      "results.json", "selection.json"))}
MODULES = (r"src/(?:search|algorithms)/[a-z0-9_]+\.hpp",
           r"tools/strategy_lab/[a-z0-9_]+\.py",
           r"examples/dispatch/[a-z0-9_]+\.(?:cpp|hpp|py)")


def accepts(name):
    return name in INCLUDE or any(re.fullmatch(pattern, name) for pattern in MODULES)


def check(condition, message):
    if not condition:
        raise ValueError(message)


def git(*args, data=None):
    return subprocess.run(["git", "-C", ROOT, *args], check=True, input=data, stdout=subprocess.PIPE).stdout


def collect(revision):
    commit = git("rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    check(re.fullmatch("[0-9a-f]{40,64}", commit), "bad revision")
    # No archive extraction, checkout filters, unstaged content, links or submodules.
    objects = {}
    for line in git("ls-tree", "-rz", commit, "--", "src/algorithms", "src/search", "cmake", "tests",
                    "tools", "examples/dispatch", RECORDS).split(b"\0"):
        if not line:
            continue
        meta, path = line.split(b"\t", 1)
        name = path.decode("utf8", "surrogateescape")
        if not accepts(name):
            continue
        mode, kind, oid = meta.split()
        check(mode in {b"100644", b"100755"} and kind == b"blob", f"non-regular entry {name}")
        objects[name] = oid
    check(INCLUDE <= objects.keys(), f"missing inputs {sorted(INCLUDE - objects.keys())}")
    content = BytesIO(git("cat-file", "--batch", data=b"\n".join(objects.values()) + b"\n"))
    files = {}
    for name, oid in objects.items():
        actual, kind, size = content.readline().split()
        body = content.read(int(size))
        check(actual == oid and kind == b"blob" and content.read(1) == b"\n", f"bad Git blob {name}")
        check(b"\0" not in body, f"binary input {name}")
        body.decode("utf8")
        files[name] = body.replace(b"\r\n", b"\n")
    return commit, files


def verify(folder):
    doc = json.loads((folder / "SOURCE.json").read_bytes())
    check(doc["format"] == 1 and re.fullmatch("[0-9a-f]{40,64}", doc["commit"]), "bad manifest")
    check(INCLUDE <= doc["inputs"].keys(), "missing manifest entries")
    for name, digest in doc["inputs"].items():
        check(accepts(name), "invalid source path")
        path = folder / name
        check(path.resolve().is_relative_to(folder.resolve()) and not path.is_symlink(), "linked source")
        check(sha256(path.read_bytes()).hexdigest() == digest, "changed source " + name)
    for sub in ("src", "tools", "examples", "cmake", "tests", "evidence"):
        for path in (folder / sub).rglob("*"):
            if path.is_file() and "__pycache__" not in path.parts:
                check(path.relative_to(folder).as_posix() in doc["inputs"], "unrecorded input " + str(path))
    print("verified source", doc["commit"], len(doc["inputs"]), "files")


def export(folder, revision):
    commit, files = collect(revision)
    folder.mkdir(parents=True, exist_ok=False)
    info = dict(format=1, commit=commit, inputs={})
    for name, body in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as handle:
            handle.write(body)
        info["inputs"][name] = sha256(body).hexdigest()
    (folder / "SOURCE.json").write_text(json.dumps(info, indent=2, sort_keys=True) + "\n",
                                        encoding="utf8", newline="\n")
    verify(folder)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    option = parser.add_mutually_exclusive_group()
    option.add_argument("--verify", action="store_true", help="Offline source check, no Git required")
    option.add_argument("--revision", default="HEAD")
    args = parser.parse_args()
    if args.verify:
        verify(args.folder)
    else:
        export(args.folder, args.revision)
