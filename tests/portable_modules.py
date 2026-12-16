"""Check the portable library in isolation, with no game, example or installed Python packages."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from strategy_modules import closure, local_cpp, local_py, select  # noqa: E402


def suite_cases():
    from export_strategy_lab import ADDITIONAL_TESTS, INCLUDE, check_test_inputs
    cmake = "cmake/StrategyLab.cmake"
    files = {name: b"" for name in INCLUDE | ADDITIONAL_TESTS if (ROOT / name).is_file()}
    files[cmake] = (ROOT / cmake).read_bytes()
    check_test_inputs(files)
    stripped = dict(files)
    del stripped["tests/shared_draw_test.cpp"]
    old = dict(stripped)
    old[cmake] = old[cmake].replace(b" shared-draw ", b" ")
    check_test_inputs(old)  # A previously issued kit has no such registration.
    no_stop_test = dict(files)
    del no_stop_test["tests/portable_stopping.py"]
    no_pair = dict(files)
    del no_pair["tests/paired_replies_test.cpp"]
    check_test_inputs({**no_pair, cmake: no_pair[cmake].replace(b" paired-replies ", b" ")})
    for broken in (stripped, no_stop_test, no_pair,
                   {**files, cmake: old[cmake]},
                   {**files, cmake: files[cmake].replace(b"shared-draw", b"undisclosed-test")},
                   {**files, cmake: files[cmake].replace(b"shared-draw", b"${variable}")},
                   {**files, cmake: files[cmake].replace(b"portable_computation.py", b"unapproved.py")}):
        try:
            check_test_inputs(broken)
        except ValueError:
            continue
        raise AssertionError("unsafe or incomplete portable test list accepted")


def cases():
    for parse, bad in (
            (local_cpp, ['#include "../rules/private.hpp"', '# include <rules/types.hpp>',
                         '# include UNKNOWN_HEADER', '#include "stale.hpp"', '#include\\\n "outside.hpp"']),
            (local_py, ["import game", "from .. import secret", "if False:\n    import adapter",
                        "from .gone import f", "from solver.rules import test"])):
        for text in bad:
            try:
                parse(text, set())
            except ValueError:
                continue
            raise AssertionError(text)
    if local_cpp('# include "a.hpp"\n#include <span>', {"a.hpp"}) != {"a.hpp"}:
        raise AssertionError("local C++ dependency")
    if local_py("from . import a as local\nfrom pathlib import Path", {"a.py"}) != {"a.py"}:
        raise AssertionError("local Python dependency")


def subset_cases():
    files = {p.relative_to(ROOT).as_posix(): p.read_bytes()
             for base, pattern in (("src/search", "*.hpp"), ("src/algorithms", "*.hpp"),
                                   ("tools/strategy_lab", "*.py"), ("cmake", "StrategyLab.cmake"))
             for p in (ROOT / base).glob(pattern)}
    _, picker = select(files, ["search/bounded_search.hpp"])
    _, audit = select(files, ["strategy_lab/coupling.py"])
    if ("tools/strategy_lab/continuation.py" not in audit or "tools/strategy_lab/batches.py" not in audit or
            any(name.startswith("src/") for name in audit)):
        raise AssertionError("the offline coupling comparator needs only its Python dependencies")
    _, exporter = select(files, ["strategy_lab/cpp_export.py"])
    if ("src/search/risk.hpp" not in picker or "src/search/results.hpp" not in picker or
            "src/search/continuation.hpp" not in picker or "src/search/paired_replies.hpp" not in picker or
            any(key.startswith("tools/") for key in picker) or "src/algorithms/bayesian.hpp" not in exporter or
            "tools/strategy_lab/bayesian.py" not in exporter):
        raise AssertionError("incomplete or unrelated dependencies")
    for name in ("../rules", "strategy_lab/unknown.py", "algorithms/bounded_search.hpp"):
        try:
            select(files, [name])
        except ValueError:
            continue
        raise AssertionError(name)


def collect(folder, suffix, parse):
    files = {p.name: p.read_text(encoding="utf8") for p in folder.glob("*" + suffix)}
    if not files:
        raise ValueError("empty library: " + folder.name)
    edges = {}
    for name, body in files.items():
        try:
            edges[name] = parse(body, files.keys())
        except ValueError as e:
            raise ValueError(name + ": " + str(e)) from e
    return files, edges


def check(folder, args, area, *, python=False):
    files, edges = collect(folder, ".py" if python else ".hpp", local_py if python else local_cpp)
    report = {}
    for name in sorted(files):
        if name == "__init__.py":
            continue
        dependencies = closure(edges, name, python)
        report[name] = [f for f in dependencies if f != name]
        if not python and args.compiler is None:
            continue
        path = area / folder.name / Path(name).stem
        destination = path / "strategy_lab" if python else path
        destination.mkdir(parents=True)
        for dep in dependencies:
            (destination / dep).write_text(files[dep], encoding="utf8")
        if python:
            code = ("import importlib,sys,pathlib; sys.path.insert(0, str(pathlib.Path.cwd())); "
                    "m=importlib.import_module(sys.argv[1]); "
                    "assert pathlib.Path(m.__file__).resolve().parent == pathlib.Path.cwd()/'strategy_lab'")
            cmd = [sys.executable, "-I", "-S", "-B", "-c", code, "strategy_lab." + Path(name).stem]
        else:
            probe = path / "standalone.cpp"
            probe.write_text(f'#include "{name}"\n#include "{name}"\n', encoding="utf8")
            msvc = Path(args.compiler).stem.lower() in ("cl", "clang-cl")
            flags = (["/nologo", "/permissive-", "/std:c++20", "/EHsc", "/Zs", "/W4", "/WX", "/utf-8"] if msvc
                     else ["-std=c++20", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", "-Wpedantic"])
            cmd = [args.compiler, *flags, *args.flag, probe.name]
        run = subprocess.run(cmd, cwd=path, capture_output=True, timeout=120)
        if run.returncode:
            raise RuntimeError(f"{name} failed standalone\n" +
                               (run.stdout + run.stderr).decode("utf8", "replace")[:2000])
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", help="Optionally compile one independent input per C++ header")
    parser.add_argument("--flag", action="append", default=[], help="Extra cross-compiler option")
    parser.add_argument("--json", action="store_true", help="List the files each component needs")
    args = parser.parse_args()
    cases()
    subset_cases()
    suite_cases()
    with tempfile.TemporaryDirectory(prefix="strategy modules ") as temp:
        directory = Path(temp)
        report = {name: check(ROOT / "src" / name, args, directory) for name in ("algorithms", "search")}
        report["strategy_lab"] = check(ROOT / "tools/strategy_lab", args, directory, python=True)
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print("isolated imports", len(report["strategy_lab"]), "headers",
              len(report["algorithms"]) + len(report["search"]), "compiled", bool(args.compiler))


if __name__ == "__main__":
    main()
