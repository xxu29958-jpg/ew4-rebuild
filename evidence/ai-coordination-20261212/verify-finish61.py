"""Check the published decision counts, V29 output hashes and order-balanced timings."""
import csv
import math
import re
import statistics
from collections import Counter
from pathlib import Path

base = Path(__file__).resolve().parent


def read(name):
    with (base / (name + ".tsv")).open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def check():
    old = {r["sample"]: r for r in read("sites59-decisions")}
    cases = read("finish61-cases")
    assert len(cases) == len(old) == 38
    assert [r["sample"] for r in cases] == list(old)
    assert sum(int(r["steps"]) for r in cases) == 491
    assert sum(int(r["delegated"]) for r in cases) == 4
    assert sum(int(r["prompt"]) != 0 for r in cases) == 1
    diff = []
    for row in cases:
        reference = old[row["sample"]]
        for col in ("seat", "steps", "country"):
            assert row[col] == reference[col]
        assert row["followup"] == "0"
        assert row["old"] == row["old_seeds"] == "2"
        assert row["new"] == row["instant"] == row["new_seeds"] == row["instant_seeds"] == "1"
        assert row["off_before"] == row["off_after"] == "2"
        assert row["off_before_seeds"] == row["off_after_seeds"] == "0"
        assert row["old_sha256"] == row["new_sha256"] == row["instant_sha256"]
        assert row["off_before_sha256"] == row["off_after_sha256"]
        assert all(re.fullmatch("[a-f0-9]{64}", val) for k, val in row.items() if k.endswith("_sha256"))
        if row["off_after_sha256"] != row["new_sha256"]:
            diff.append(row["sample"])
    assert diff == ["g0025-0-2119981987_1", "g0025-0-2119981987_7"]
    times = read("finish61-times")
    assert [r["sample"] for r in times] == list(old)
    assert Counter(r["order"] for r in times) == {"AB": 19, "BA": 19}
    assert sum(int(t["before_us"]) > int(t["after_us"]) for t in times) == 37
    for col in ["before_us", "after_us"]:
        v = sorted(int(t[col]) for t in times)
        assert v[0] > 0
        print(col, "median", statistics.median(v), "p95", v[math.ceil(0.95 * len(v)) - 1], "sum", sum(v))
    tests = read("finish61-tests")
    assert all(t["result"] == "pass" for t in tests)
    for issue, n in (("100", 31), ("101", 24)):
        on, off = ({t["name"] for t in tests if t["issue"] == issue and t["mode"] == flag} for flag in ("ON", "OFF"))
        assert on == off and len(on) == n
    print("38 handoffs, 76 -> 38 planning calls, post-state matched within each configuration")


if __name__ == "__main__":
    check()
