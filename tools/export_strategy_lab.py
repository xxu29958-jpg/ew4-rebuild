"""Export a C++20 / Python research kit or a library subset from Git or a verified kit."""
from __future__ import annotations

import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from strategy_modules import select  # noqa: E402

RECORDS = "evidence/ai-coordination-20261212/"
FIXTURES = ("bounded_search", "continuation", "conditional_changes", "group_selection", "evolution", "portfolio",
            "risk_bounds", "paired_bounds", "risk_random", "probability", "spatial", "distance_snapshot", "allocation", "forecast", "methods", "itinerary", "cover", "mixture")
INCLUDE = {"cmake/StrategyLab.cmake", "tools/export_strategy_lab.py", "tests/portable_panels.py",
           "tests/portable_continuation.py", "tests/portable_recourse.py", "tests/portable_computation.py",
           "tests/portable_coupling.py", "tests/portable_paired_bounds.py",
           "tools/strategy_modules.py", "tests/portable_modules.py", "tests/portable_research.py",
           "tests/portable_calibration.py", "tests/portable_calibration_test.cpp", "tests/portable_pooling.py",
           "examples/dispatch/CMakeLists.txt", "examples/dispatch/README.md",
           "examples/dispatch/events.tsv", "examples/dispatch/networks.txt",
           "examples/dispatch/review.html.in",
           *(f"tests/{test}_test.cpp" for test in FIXTURES),
           *(RECORDS + "relay90-" + name for name in ("tune.tsv", "held.tsv", "fit.json",
                                                      "results.json", "selection.json"))}
# Later suites extend the original manifest. Older verified kits remain readable.
ADDITIONAL_TESTS = {"tests/portable_awards.py", "tests/portable_resupply.py", "tests/portable_timeline.py",
                    "tests/recourse_test.cpp", "tests/portable_contingent.py", "tests/portable_channels.py",
                    "tests/shared_draw_test.cpp", "tests/portable_stopping.py", "tests/paired_replies_test.cpp",
                    "tests/conditional_paths_test.cpp", "tests/connection_test.cpp", "tests/replenishment_test.cpp",
                    "tests/matching_test.cpp", "tests/portable_staffing.py",
                    "tests/switching_test.cpp", "tests/portable_identification.py", "tests/portable_monitoring.py",
                    "tests/portable_reports.py"}
FAIR = {"examples/fair/" + filename for filename in
        ("CMakeLists.txt", "README.md", "audit.py", "changes.cpp", "days.tsv", "fair.html.in",
         "illustrate.py", "market.py", "planner.py", "sample.py")}
MODULES = (r"src/(?:search|algorithms)/[a-z0-9_]+\.hpp",
           r"tools/strategy_lab/[a-z0-9_]+\.py",
           r"examples/dispatch/[a-z0-9_]+\.(?:cpp|hpp|py)")


def accepts(name):
    return name in INCLUDE or name in ADDITIONAL_TESTS or name in FAIR or name == "examples/dispatch/priority.relay" or any(
        re.fullmatch(pattern, name) for pattern in MODULES)


def check(condition, message):
    if not condition:
        raise ValueError(message)


def git(*args, data=None):
    return subprocess.run(["git", "-C", ROOT, *args], check=True, input=data, stdout=subprocess.PIPE).stdout


def collect(revision, *, library=False):
    commit = git("rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    check(re.fullmatch("[0-9a-f]{40,64}", commit), "bad revision")
    # No archive extraction, checkout filters, unstaged content, links or submodules.
    objects = {}
    for line in git("ls-tree", "-rz", commit, "--", "src/algorithms", "src/search", "cmake", "tests",
                    "tools", "examples/dispatch", "examples/fair", RECORDS).split(b"\0"):
        if not line:
            continue
        meta, path = line.split(b"\t", 1)
        name = path.decode("utf8", "surrogateescape")
        if not accepts(name) or (library and not (name == "cmake/StrategyLab.cmake" or
                                                   any(re.fullmatch(p, name) for p in MODULES[:2]))):
            continue
        mode, kind, oid = meta.split()
        check(mode in {b"100644", b"100755"} and kind == b"blob", f"non-regular entry {name}")
        objects[name] = oid
    if not library:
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
    check_fair(files)
    if not library:
        check_test_inputs(files)
    return commit, files


def check_test_inputs(files):
    """Check the portable suite's literal input lists without running CMake.

    Keep authorization separate. A new test named by CMake is not itself
    permission to include arbitrary files in a public kit.
    """
    text = files["cmake/StrategyLab.cmake"].decode("utf8")
    search = re.findall(r"\bset\(\s*search_only\s+([^)]+)\)", text)
    suite = re.findall(r"\bforeach\(\s*test\s+IN\s+ITEMS\s+\$\{search_only\}\s+([^)]+)\)", text)
    check(len(search) == len(suite) == 1, "unrecognized StrategyLab test list")
    names = search[0].split() + suite[0].split()
    check(len(names) == len(set(names)) and all(re.fullmatch(r"[a-z0-9-]+", n) for n in names),
          "invalid portable test name")
    required = {"tests/" + n.replace("-", "_") + "_test.cpp" for n in names}
    required.update(re.findall(r'/(tests/[a-z0-9_]+\.(?:py|cpp))"', text))
    unknown = required - INCLUDE - ADDITIONAL_TESTS
    check(not unknown, f"unapproved portable tests {sorted(unknown)}")
    check(required <= files.keys(), f"missing portable tests {sorted(required - files.keys())}")
    check(not ((ADDITIONAL_TESTS & files.keys()) - required), "orphaned portable test")


def check_fair(files):
    # Earlier revisions and pure library subsets do not contain this example.
    if FAIR.intersection(files) or b"../fair" in files.get("examples/dispatch/CMakeLists.txt", b""):
        check(FAIR <= files.keys(), "incomplete fair example")


def verify(folder):
    doc = json.loads((folder / "SOURCE.json").read_bytes())
    check(doc["format"] in (1, 2) and re.fullmatch("[0-9a-f]{40,64}", doc["commit"]), "bad manifest")
    if doc["format"] == 1:
        check(INCLUDE <= doc["inputs"].keys(), "missing manifest entries")
    files = {}
    for name, digest in doc["inputs"].items():
        check(accepts(name), "invalid source path")
        path = folder / name
        check(path.resolve().is_relative_to(folder.resolve()) and not path.is_symlink(), "linked source")
        files[name] = path.read_bytes()
        check(sha256(files[name]).hexdigest() == digest, "changed source " + name)
    check_fair(files)
    if doc["format"] == 1:
        check_test_inputs(files)
    if doc["format"] == 2:
        components, expected = select(files, doc["components"])
        check(components == doc["components"] and expected == files, "invalid library contents")
    for sub in ("src", "tools", "examples", "cmake", "tests", "evidence"):
        for path in (folder / sub).rglob("*"):
            if path.is_file() and "__pycache__" not in path.parts:
                check(path.relative_to(folder).as_posix() in doc["inputs"], "unrecorded input " + str(path))
    print("verified source", doc["commit"], len(files), "files")
    return doc["commit"], files


def export(folder, revision="HEAD", *, library=None, from_kit=None):
    commit, files = collect(revision, library=library is not None) if from_kit is None else verify(from_kit)
    info = dict(format=1, commit=commit, inputs={})
    if library is not None:
        roots, files = select(files, library)
        info.update(format=2, components=roots)
    elif from_kit is not None:
        raise ValueError("use --library to select components from an existing kit")
    folder.mkdir(parents=True, exist_ok=False)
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
    option.add_argument("--from-kit", type=Path, help="Use an already exported and verified source directory")
    parser.add_argument("--library", nargs="*", metavar="MODULE",
                        help="Only the library (all, or e.g. search/bounded_search.hpp strategy_lab/calibration.py)")
    args = parser.parse_args()
    if args.verify and args.library is not None:
        parser.error("use either --verify or --library")
    if args.verify:
        verify(args.folder)
    else:
        export(args.folder, args.revision, library=args.library, from_kit=args.from_kit)
