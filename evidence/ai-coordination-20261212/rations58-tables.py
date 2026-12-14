"""Publish the compact tables for #98. Expects the 4 x 2 TSVs and two private price traces."""
from pathlib import Path
import csv
import hashlib
import re
import sys

root, out = map(Path, sys.argv[1:3])


def sha(b):
    return hashlib.sha256(b).hexdigest()


def write(name, rows):
    with (out / ("rations58-" + name + ".tsv")).open("x", encoding="utf8", newline="") as file:
        d = csv.DictWriter(file, list(rows[0]), delimiter="\t", lineterminator="\n")
        d.writeheader()
        d.writerows(rows)


tables, manifest = {}, []
for mode in ("category", "first"):
    for arm in ("before", "after", "old-disabled", "new-disabled"):
        path = root / (arm + "-" + mode + ".tsv")
        with path.open(encoding="utf8", newline="") as stream:
            table = list(csv.DictReader(stream, delimiter="\t"))
        for row in table:
            for field in ("land_draw", "navy_draw", "battle", "strategy", "platform"):
                if field in row:
                    row[field] = sha(row[field].encode("ascii"))
        tables[mode, arm] = table
        manifest.append(dict(mode=mode, arm=arm, records=len(table),
                             sha256=sha(path.read_bytes().replace(b"\r\n", b"\n"))))
    assert tables[mode, "old-disabled"] == tables[mode, "new-disabled"]
    if mode == "first":
        assert tables[mode, "before"] == tables[mode, "after"]
        arms = ["after", "new-disabled"]
    else:
        assert tables[mode, "before"] == tables[mode, "old-disabled"]
        arms = ["before", "after"]
    write(mode, [dict(arm=arm, **row) for arm in arms for row in tables[mode, arm]])
write("manifest", manifest)

prices = []
for arm in ("before", "after"):
    pool = []
    for line in (root / ("draw-" + arm + ".log")).read_text(encoding="utf8").splitlines():
        fields = line.split()
        if fields[0] == "PRICE":
            pool.append(dict(arm=arm, sample=sample, seat=seat, site=fields[1], card=fields[2],
                             upkeep=int(fields[3]), rank=0, admitted=0))
        elif fields[0] == "KEEP":
            assert pool[-1]["card"] == fields[1]
            pool[-1].update(rank=int(fields[2]), admitted=int(fields[3]))
        elif fields[0] == "PICK":
            site, count, picked, card = fields[1:]
            options = [x for x in pool if x["admitted"]]
            assert len(options) == int(count) and options[int(picked)]["card"] == card
            for row in pool:
                assert site == row["site"]
                row.update(finalists=int(count), draw=int(picked), selected=int(row is options[int(picked)]))
                prices.append(row)
            pool = []
        else:
            assert not pool
            sample, seat = fields
    assert not pool
write("draws", prices)

tests = []
for mode in ("ON", "OFF"):
    log = (root / ("guard-" + mode + ".log")).read_text(encoding="utf-8-sig")
    assert "100% tests passed, 0 tests failed out of 8" in log
    for name, seconds in re.findall(r"Test #\d+: (\S+) [ .]+Passed +([0-9.]+) sec", log):
        tests.append(dict(candidate=mode, test=name, outcome="passed", seconds=seconds))
assert len(tests) == 16
write("checks", tests)
