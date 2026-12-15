"""Add per-visit accounting to the existing ring-of-seven sampler, no search changes."""
import csv
import hashlib
from pathlib import Path
import subprocess
import sys


def unit(root):
    src = (root / "budget125.cpp").read_text(encoding="utf-8")
    header = (root / "dump145.hpp").read_text(encoding="utf-8")
    emit = header[header.index("static void emit(std::ostream& os, const TreeVisit"):header.index("// Hash")]
    for old, replacement in (
        ("struct Log {", "struct Log {\n    std::vector<ew4::search::TreeVisit> visits;"),
        ("} // namespace ew4::search",
         "void record_event(rules::JointDecisionTrace&, const TreeVisit& v) {\n"
         "    observation::pending.back().visits.push_back(v);\n}\n"
         + emit + "} // namespace ew4::search"),
        ("q.pop_front();", "for (const auto& v : log.visits) emit(std::cout, v);\n    q.pop_front();"),
        ("n != 8 && !ring", "!ring"),
    ):
        if src.count(old) != 1:
            raise ValueError(old)
        src = src.replace(old, replacement)
    return src


def samples(root, idx):
    index = {k: (h, Path(p)) for k, h, p in
             (line.split("\t") for line in idx.read_text(encoding="utf-8").splitlines())}
    with (root / "portfolio84-inputs.tsv").open(encoding="utf-8") as f:
        for row in csv.DictReader(f, delimiter="\t"):
            h, p = index[row["case"]]
            if hashlib.sha256(p.read_bytes()).hexdigest() != h or h != row["sha256"]:
                raise ValueError(p.name)
            yield p


if __name__ == "__main__":
    root, out = map(Path, sys.argv[1:3])
    if len(sys.argv) == 3:
        with (out / "depth177.cpp").open("x", encoding="utf-8", newline="\n") as f:
            f.write(unit(root))
    else:
        index, assets, label = sys.argv[3:]
        args = [out / (label + ".exe"), assets, *samples(root, Path(index))]
        with (out / (label + ".tsv")).open("xb") as f:
            subprocess.run(args, stdout=f, check=True, timeout=180)
