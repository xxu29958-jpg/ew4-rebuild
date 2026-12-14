"""Reconcile the published rows and existing input fingerprints. No engine or private assets required."""
import csv
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
here = Path(__file__).resolve().parent
ref = Path(sys.argv[1]) if len(sys.argv) == 2 else here


def read(p):
    with p.open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


inputs = {x["id"]: x["input_sha"] for x in read(ref / "blocked53-cuts.tsv")}
inputs.update({"EGY" + x["start"]: x["source_sha"] for x in read(ref / "vacancy67-windows.tsv")
               if x["start"] in ("428", "429")})
all_rows = read(here / "evolution69-decisions.tsv")
assert len(all_rows) == 122 and len(inputs) == 61
for mode in ("on", "off"):
    data = [x for x in all_rows if x["config"] == mode]
    assert {x["case"]: x["source"] for x in data} == inputs and len(data) == 61
    for x in data:
        assert x["ledger0"] == x["ledger1"] and len(x["ledger0"]) == 64
        assert x["trace0"] == x["trace1"] and int(x["nodes"]) <= 96
        assert (x["command"] == "-") == (x["accepted"] == "-1")
        assert x["accepted"] in {"1", "-1"}
        if x["trace0"] == "-":
            assert mode == "off" and x["case"] == "mix-r26-191" and x["outcome"] == "none"
            continue
        assert len(x["trace0"]) == 64 and 1 <= int(x["final"]) <= int(x["admitted"]) <= 8
        assert x["seed"].isdigit() and x["local_rng"].isdigit()
        if x["complete"] == "1":
            assert mode == "on" and x["case"] == "EGY429" and x["rounds"] == "0"
            assert x["seed"] == x["local_rng"] and x["score"] == "69"
        else:
            assert x["rounds"] == "5"
    sums = [sum(int(x[field]) for x in data) for field in "rounds first replies admitted final".split()]
    sums += [sum(x["accepted"] == "1" for x in data), sum(x["trace0"] != "-" for x in data)]
    assert sums == {"on": [300, 1745, 297, 260, 245, 52, 61], "off": [300, 3134, 303, 253, 253, 42, 60]}[mode]
    print(mode, *sums)
