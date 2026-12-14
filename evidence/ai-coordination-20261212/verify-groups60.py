"""Rebuild the full ordered offer trace and compare it to the two private run hashes."""
import csv
import hashlib
from collections import Counter
from itertools import groupby
from pathlib import Path

base = Path(__file__).resolve().parent


def rows(name):
    with (base / (name + ".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def key(row):
    return row["sample"], row["seat"]


def check():
    raw = []
    options = rows("groups60-options")
    seats = []
    total = paid = 0
    for pair, records in groupby(options, key):
        seats.append(pair)
        raw.append(" ".join(pair))
        scores = []
        closed = False
        for r in records:
            assert not closed
            stage, site, card = r["stage"], r["site"], r["card"]
            bill = [r[k] for k in ("money", "industry", "food")]
            if stage in ("land", "navy"):
                assert not scores
                values = [] if r["cards_by_rank"] == "-" else r["cards_by_rank"].split(",")
                total += len(values)
                line = ["site", str(int(stage == "navy")), site, "0", r["room"], *values]
            elif stage == "score":
                scores.append((int(r["score"]), [site, card, *bill]))
                line = ["rank", site, card, r["score"], *bill]
            else:
                assert stage == "settle"
                closed = True
                line = ["front"]
                if site != "-":
                    assert max(scores, key=lambda x: x[0])[1] == [site, card, *bill]
                    paid += 1
                    line.extend([site, card, *bill])
                else:
                    assert not scores
            raw.append("\t".join(line))
        assert closed
    assert len(seats) == len(set(seats)) == 113 and set(seats) == set(map(key, rows("rations58-inputs")))
    assert Counter(r["stage"] for r in options) == {"land": 87, "navy": 2, "score": 522, "settle": 113}
    assert (total, paid) == (111, 15)
    digest = hashlib.sha256(("\n".join(raw) + "\n").encode()).hexdigest()
    previous = {(r["version"], r["mode"]): r["current"] for r in rows("sites59-manifest")}
    manifest = rows("groups60-manifest")
    assert Counter(r["class"] for r in manifest) == {"category": 2, "first": 2, "events": 1}
    for r in manifest:
        assert r["before"] == r["after"]
        if r["class"] == "events":
            assert digest == r["before"] and int(r["rows"]) == len(raw)
        else:
            assert previous["chosen" if r["mode"] == "ON" else "disabled", r["class"]] == r["before"]
    tests = rows("groups60-checks")
    assert all(r["result"] == "pass" for r in tests) and len(tests) == 70
    enabled, disabled = ({r["test"] for r in tests if r["mode"] == v} for v in ("ON", "OFF"))
    assert enabled == disabled and len(enabled) == 35 and "group-selection-independent" in enabled
    print(f"{len(seats)} seat queries, {total} eligible options, {paid} conditional purchases, {len(raw)} matching events")


if __name__ == "__main__":
    check()
