"""Produce an observation-only TU and match the fixed pre-decision inputs."""
from pathlib import Path
from read149 import rows
import subprocess
import sys


def generate(repo, here, out):
    src = (repo / 'src/rules/theater_ismcts.cpp').read_text(encoding='utf-8')
    line = "    ew4::search::run(model, limits, canonical_count, trace);"
    if src.count(line) != 1:
        raise RuntimeError("unexpected entry")
    with (out / 'look150.cpp').open("x", encoding="utf-8", newline="\n") as f:
        f.write('#include "probe149.hpp"\n#include "rules/theater_joint_tree.hpp"\n#include <sstream>\n')
        f.write(src.replace(line, (here / 'snapshot150.inc').read_text(encoding='utf-8').rstrip()))


def read(out, b, assets):
    refs = {r[0]: r for r in rows(b / "96/trace.tsv") if r[0] != "key" and int(r[14])}
    entries = [[k, h, refs[k][4], p] for k, h, p in rows(b / "inputs.txt") if k in refs]
    raw = "".join("\t".join(row)+"\n" for row in entries).encode()
    with (out / "roots.tsv").open("xb") as f:
        subprocess.run([out / "roots.exe", assets], stdout=f, input=raw, timeout=480, check=True)


if __name__ == "__main__":
    if sys.argv[1] == "build":
        generate(Path(sys.argv[2]), Path(__file__).resolve().parent, Path(sys.argv[3]))
    else:
        read(*map(Path, sys.argv[1:]))
