"""Mutants are built outside the repository and checked on public inputs alone."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import itertools
import json
import os
import subprocess
import sys
import reviews227 as bench


changes = {
    "zero": ("if (!row.paid) return {};", "return {};"),
    "guard_subsidy": ("} else if (row.refill) {", "} else if (false) {"),
    "guard_shift": ("if (!prior->ordinary && !prior->refill) ++spent;", "if(false) ++spent;"),
    "allow_partial": ("if (row.full) saved", "if (true) saved"),
    "identity": ("else if (ordinary && !requests_[i].ordinary)", "else if (ordinary)"),
    "credit_all": ("if (ordinary) ++row->ordinary;", "++row->ordinary;"),
    "reuse_credit": ("++spent;\n            if (auto rank", "if(false) ++spent;\n            if (auto rank"),
    "tie": ("rank && *rank > incumbent", "rank && *rank >= incumbent"),
    "late_entry": (
        "if (offered == limit && !better(proposal, offers_[offered - 1].proposal))",
        "if (offered == limit)",
    ),
    "early_stop": ("if (!row.paid) return {};", "if (!row.paid) continue;"),
    "conflict": ("if (row.key != key) limit = 0;", "if (row.key != key) return;"),
    "no_upgrade": ("if (!better(proposal, offers_[at].proposal)) return;", "return;"),
    "role_order": ("else if (ordinary && !requests_[i].ordinary)", "else if (false)"),
    "double_charge": ("if (row->paid) {", "if (false) {"),
}


def check(name):
    before, after = changes[name]
    if source.count(before) != 1:
        raise ValueError(("marker", name))
    folder = dest / name
    folder.mkdir(parents=True)
    (folder / "deferred_reviews.hpp").write_text(source.replace(before, after), "utf8")
    exe = folder / "probe.exe"
    if os.name == "nt":
        command = [
            "cl.exe",
            "/nologo",
            "/O2",
            "/EHsc",
            "/std:c++20",
            "/utf-8",
            "/I" + str(folder),
            str(file),
            "/Fe:" + str(exe),
        ]
    else:
        command = ["c++", "-O2", "-std=c++20", "-I" + str(folder), str(file), "-o", str(exe)]
    b = subprocess.run(command, cwd=folder, capture_output=True, timeout=120)
    if b.returncode:
        raise RuntimeError((name, b.stdout[-560:], b.stderr[-380:]))
    result = subprocess.run([exe], cwd=folder, input=data, capture_output=True, timeout=90)
    if result.returncode:
        raise RuntimeError((name, result.stderr[-180:]))
    found = [tuple(map(int, s.split())) for s in result.stdout.splitlines()]
    if len(found) != len(expected):
        raise ValueError("rows")
    fail = [i for i, z in enumerate(found) if z != expected[i]]
    return name, dict(count=len(fail), first=fail[0] if fail else None)


if __name__ == "__main__":
    repo, dest = map(lambda p: Path(p).resolve(), sys.argv[1:])
    source = (repo / "src/search/deferred_reviews.hpp").read_text("utf8")
    file = Path(bench.__file__).with_suffix(".cpp").resolve()
    rows = list(
        itertools.chain(
            bench.exhaustive(), bench.edges(), bench.safeguards(), (bench.sample(i) for i in range(2048))
        )
    )
    data = "".join(map(bench.wire, rows)).encode()
    expected = list(map(bench.oracle, rows))
    with ThreadPoolExecutor(max_workers=3) as pool:
        results = dict(pool.map(check, changes))
    report = dict(rows=len(expected), results=results)
    with (dest / "result.json").open("x", encoding="utf8") as out:
        json.dump(report, out, sort_keys=True)
    print(json.dumps(report, sort_keys=True))
    if not all(x["count"] for x in results.values()):
        raise ValueError("mutant survived")
