"""Check archived game outcomes without disclosing any hidden reply to a solver."""
import csv
import json
from pathlib import Path
import subprocess
import sys

from receipt161 import inspect

if not __debug__:
    raise RuntimeError("checks required")


def call(exe, rows, *args):
    data = ''.join(' '.join(map(str, row)) + '\n' for row in rows).encode("ascii")
    return subprocess.run([exe, *args], input=data, capture_output=True,
                          check=True, timeout=60).stdout.decode("ascii").splitlines()


def flat(exe, archive):
    counts, distinct, examples = inspect(archive)
    with archive.open(encoding="ascii", newline="") as f:
        tape = list(csv.DictReader(f))
    # Only these two observed columns reach the consumer.
    outputs = call(exe, ((r["first"], r["observed_reply"]) for r in tape))
    seen = {}
    for row, text in zip(tape, outputs, strict=True):
        bits, invalidated, settled = text.split()
        assert bits == row["actual_bits"] == row["query_bits"]
        assert seen.setdefault(row["view_id"], bits) == bits
        counts["checked"] += len(bits)
        counts["affected_vertices"] += int(invalidated)
        counts["settled_vertices"] += int(settled)
        counts["cases_with_repairs"] += int(invalidated) > 0
    assert len(seen) == distinct
    return dict(counts=counts, views=distinct, checks=examples)


def relay(exe, folder, roads):
    def read(name):
        with (folder / (name + ".tsv")).open(encoding="ascii", newline="") as f:
            return list(csv.DictReader(f, delimiter="\t"))
    assert read("results")[0]["network"] == "canal"
    loads, issued = {}, []
    for j in read("jobs"):
        facts = tuple(int(j[f]) for f in ("destination", "load", "due", "fare"))
        assert loads.setdefault(j["id"], facts) == facts
    for r in read("receipts"):
        k = r["job"]
        v, n, due, fee = loads[k]
        assert (v, due, fee) == (int(r["to"]), int(r["due"]), int(r["fare"]))
        issued.append((r["from"], r["start"], r["cost"], k, v, n, due, fee))
    line, = call(exe, issued, roads)
    names = "networks changes pairs different receipts quotes deadline".split()
    result = dict(zip(names, map(int, line.split()), strict=True))
    assert result["receipts"] == len(issued) > 0
    return result


if __name__ == "__main__":
    program, csv_path, folder, networks, destination = map(Path, sys.argv[1:])
    items = dict(flat=flat(program, csv_path), relay=relay(program, folder, networks))
    with destination.open("x", encoding="utf8", newline="\n") as f:
        json.dump(items, f, indent=2)
        f.write("\n")
    print(items)
