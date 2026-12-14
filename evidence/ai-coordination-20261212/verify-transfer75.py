"""Verify public commitments or compare a fresh pair of private V29 traces."""
from collections import Counter
import argparse
import csv
import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from strategy_lab.artifacts import file_sha256, fingerprint
from strategy_lab.replay import compare_traces, read_tsv

KEYS = ("input", "key")
COLUMNS = ("key input version prompts ready round seat contacts support hypotheses virtual belief worlds candidates "
           "nodes screen deepen final draws choice plans command applied rng0 rng1 rng2 planned settled ns").split()
PUBLIC = ("input round seat contacts support hypotheses virtual candidates nodes screen deepen final draws choice "
          "applied planned_rng settled_rng prior_ns new_ns prior_sha256 new_sha256").split()
PAIRS = HERE / "transfer75-pairs.tsv"
TOTALS = {"contacts": 912, "support": 16711, "hypotheses": 26162, "virtual": 43720,
          "candidates": 3165, "nodes": 32469, "planned_rng": 3, "settled_rng": 3}


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def is_digest(value):
    return bool(re.fullmatch(r"[0-9a-f]{64}", value))


def summarize(rows):
    require(len(rows) == len({r["input"] for r in rows}) == 439, "coverage")
    for row in rows:
        require(list(row) == PUBLIC and is_digest(row["input"]), "schema")
        require(is_digest(row["prior_sha256"]) and row["prior_sha256"] == row["new_sha256"], "commitment")
        require(0 <= int(row["nodes"]) <= 96 and min(int(row[k]) for k in ("screen", "deepen", "final")) >= 0
                and int(row["nodes"]) == sum(int(row[k]) for k in ("screen", "deepen", "final")), "billing")
    require({k: sum(int(r[k]) for r in rows) for k in TOTALS} == TOTALS, "counts")
    require(Counter(r["applied"] for r in rows) == {"1": 422, "-1": 17}, "settlement")
    require(sum(r["choice"] != "-1" for r in rows) == 382, "choices")
    print("Matched V29 records", len(rows), "ordered digest", fingerprint([r["prior_sha256"] for r in rows]))
    for k in ["prior_ns", "new_ns"]:
        t = sorted(int(r[k]) for r in rows)
        print(k, "median / p95 / maximum", t[len(t)//2], t[math.ceil(.95 * len(t)) - 1], t[-1])


def compare(paths):
    left, right = map(read_tsv, paths)
    pairs = compare_traces(left, right, identity=KEYS, measured=("ns",))
    results = []
    for a, b, (x, y) in zip(left, right, pairs, strict=True):
        require(list(a) == list(b) == COLUMNS and a["version"] == "29", "input format")
        require(a["ready"] == a["input"] and a["prompts"] == "-", "unexpected prefix")
        require(all(is_digest(a[k]) for k in ("belief", "worlds", "plans", "rng0", "rng1", "rng2",
                                               "planned", "settled")), "incomplete observation")
        results.append({**{k: a[k] for k in PUBLIC if k in a},
                        "planned_rng": str(int(a["rng0"] != a["rng1"])),
                        "settled_rng": str(int(a["rng1"] != a["rng2"])),
                        "prior_ns": a["ns"], "new_ns": b["ns"], "prior_sha256": x, "new_sha256": y})
    summarize(results)
    return results


def self_check():
    rows = [{"input": "a", "key": i, "stream": 11, "time": 3} for i in [1, 2]]
    replay = [dict(r, time=4) for r in rows]
    compare_traces(rows, replay, identity=KEYS, measured=("time",))
    for left, right in [(rows, replay[::-1]), (rows, replay[:-1]), (rows, [replay[0], dict(replay[1], stream=10)]),
                        (rows, [replay[0], dict(replay[1], extra=0)]), (rows * 2, replay * 2), ([], [])]:
        try:
            compare_traces(left, right, identity=KEYS, measured=("time",))
        except ValueError:
            continue
        raise AssertionError("accepted invalid comparison")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compare", nargs=2, type=Path, metavar=("BASE", "NEW"))
    parser.add_argument("--export", type=Path, help="new commitment file (with --compare only)")
    args = parser.parse_args()
    self_check()
    if args.compare:
        verified = compare(args.compare)
        if args.export:
            with args.export.open("x", encoding="utf8", newline="") as out:
                writer = csv.DictWriter(out, delimiter="\t", fieldnames=PUBLIC, lineterminator="\n")
                writer.writeheader()
                writer.writerows(verified)
        else:
            require([r["prior_sha256"] for r in verified] ==
                    [r["prior_sha256"] for r in read_tsv(PAIRS)], "different reference results")
    else:
        require(not args.export, "must supply traces to export")
        require(file_sha256(PAIRS) == "1eb0d8d86257fc9a4c685d2a1965483b9756fb1233c3c226f3a4df302d6db00e", "table integrity")
        summarize(read_tsv(PAIRS))
        print("Public commitments only. Raw decisions require both local observer outputs.")
