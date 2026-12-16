"""Assemble signed-off aggregate counts only, without identities or raw transfers."""
import hashlib
import json
from pathlib import Path
import sys


def read(x, name):
    f = x/name
    bill = json.loads((x/(name+".bill")).read_text())
    if bill["code"] or bill["stderr"] or hashlib.sha256(f.read_bytes()).hexdigest() != bill["sha"]:
        raise ValueError(name)
    return f, bill


def summary(x):
    readouts = ("selection.tsv", "selection-reconciled.json", "held.tsv", "held.json", "oracle.txt", "battles.json")
    bills = {name: read(x, name)[1] for name in readouts}
    development = json.loads((x/"selection-reconciled.json").read_text())
    del development["starts"]
    return dict(bills=bills, development=development,
                held=json.loads((x/"held.json").read_text()),
                finite=list(map(int, (x/"oracle.txt").read_text().split())),
                world=json.loads((x/"battles.json").read_text()))


if __name__ == "__main__":
    print(json.dumps(summary(Path(sys.argv[1])), sort_keys=True, indent=2))
