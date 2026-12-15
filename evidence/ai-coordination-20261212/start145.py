"""Run a saved-root 48..768 study. Keep unmodified, identity-matched baseline data separately."""
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("checks require assertions")


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def table(p):
    with p.open(encoding="utf-8") as f:
        return list(csv.reader(f, delimiter="\t"))


def run(q, assets, name, exe, cap, variant, inputs):
    root = q / name
    root.mkdir()
    data = "".join("\t".join(i) + "\n" for i in inputs).encode()
    with (root / "trace.tsv").open("xb") as out, (root / "log.tsv").open("xb") as err:
        subprocess.run([exe, assets, str(cap), str(variant), root / "detail.tsv"], input=data,
                       stdout=out, stderr=err, timeout=600, check=True)
    for _, digest, source in inputs:
        assert digest == sha(Path(source))
    assert [r[:2] for r in table(root / "trace.tsv")[1:]] == [i[:2] for i in inputs]
    log = table(root / "log.tsv")
    assert log[-1][0] == "peak" and all(x[0] == "mass" for x in log[:-1])
    receipt = dict(binary=sha(exe), cap=cap, variant=variant, n=len(inputs), peak=int(log[-1][1]),
                   brief=sha(root / "trace.tsv"), detail=sha(root / "detail.tsv"), mass=len(log) - 1)
    with (root / "identity.json").open("x") as f:
        json.dump(receipt, f, indent=2)
    print(name, cap, variant, len(inputs), receipt["mass"], flush=True)


def check_control(q):
    rows = table(q / "96/trace.tsv")
    baseline = table(q / "baseline.tsv")
    inputs = table(q / "inputs.txt")
    assert rows[0][:-1] == baseline[0] and len(rows) == len(baseline) == len(inputs) + 1
    assert len({i[1] for i in inputs}) == len({i[0] for i in inputs}) == len(inputs)
    for a, b, f in zip(rows[1:], baseline[1:], inputs):
        assert len(a) == 30 and len(b) == 29 and a[:2] == f[:2]
        assert a[:-2] == b[:-1], (a[0], [(k, x, y) for k, x, y in zip(rows[0], a[:-2], b) if x != y])
    print("matched", len(inputs), flush=True)
    return inputs, {a[0]: a for a in rows[1:]}


if __name__ == "__main__":
    q, assets = map(Path, sys.argv[1:])
    run(q, assets, "96", q / "build/probe.exe", 96, 0, table(q / "inputs.txt"))
    check_control(q)
