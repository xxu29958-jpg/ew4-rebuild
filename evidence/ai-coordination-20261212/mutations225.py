"""Build bad variants in separate directories. No source tree modification."""

from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import json
import subprocess
import sys
import os

cases = {
    "early": ("held += hits;", "held += 0;"),
    "unreserved": ("reserve || !additional || !exact", "!additional || !exact"),
    "legacy": ("reserve || !additional || !exact", "reserve || !exact"),
    "width": ("exact && tree_payments_only(model)", "exact"),
    "no_limit_proof": ("config.reject_unresolved && resolves_at_limit(model)", "config.reject_unresolved"),
    "lost_tail": ("if (physical - held < min_tail)", "if (false)"),
    "double_discount": ("budget - held - deferred;", "budget - 2 * held - deferred;"),
    "never_spend": ("const bool hold = reserve || !additional || !exact;", "const bool hold = true;"),
}
repo, dest = map(lambda p: Path(p).resolve(), sys.argv[1:3])
path = repo / "src" / "search"
header = (path / "bounded_search.hpp").read_text(encoding="utf8")
test = repo / "tests" / "paired_replies_test.cpp"


def mutate(k):
    old, new = cases[k]
    if header.count(old) != 1:
        raise RuntimeError(k)
    d = dest / k
    d.mkdir(parents=True)
    (d / "bounded_search.hpp").write_text(header.replace(old, new), encoding="utf8")
    exe = d / ("reject.exe" if os.name == "nt" else "reject")
    if os.name == "nt":
        command = [
            "cl.exe",
            "/nologo",
            "/O2",
            "/std:c++20",
            "/EHsc",
            "/MD",
            "/DNDEBUG",
            "/utf-8",
            f"/I{d}",
            f"/I{path}",
            test,
            f"/Fe:{exe}",
        ]
    else:
        command = [
            os.getenv("CXX", "c++"),
            "-std=c++20",
            "-O2",
            "-DNDEBUG",
            "-I",
            d,
            "-I",
            path,
            test,
            "-o",
            exe,
        ]
    r = subprocess.run(command, cwd=d, capture_output=True, timeout=120)
    if r.returncode:
        raise RuntimeError((k, r.stdout[-600:], r.stderr[-380:]))
    args = [exe] if k != "unreserved" else [exe, "--reserved"]
    v = subprocess.run(args, cwd=d, capture_output=True, timeout=25)
    if v.returncode not in (0, 1):
        raise RuntimeError((k, v.returncode))
    return k, v.returncode, v.stderr.decode("utf8").strip(), v.stdout.decode("utf8").strip()


if __name__ == "__main__":
    with ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(mutate, cases))
    with (dest / "result.json").open("x", encoding="utf8") as fh:
        json.dump(results, fh)
    for k, code, error, output in results:
        print(k, error if code else output)
    if not all(code == 1 and error for _, code, error, _ in results):
        raise SystemExit(1)
