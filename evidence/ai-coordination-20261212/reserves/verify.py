"""Check the published development tables without constraining future gameplay."""
import csv
from collections import defaultdict
from pathlib import Path


def read(name):
    with Path(__file__).with_name(name + ".tsv").open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


groups = defaultdict(dict)
for r in read("allocation"):
    trial = groups[r["case"], r["arm"]]
    mode = int(r["mode"])
    assert mode not in trial and 0 <= int(r["nodes"]) <= 96
    trial[mode] = r
assert len(groups) == 52
for trial in groups.values():
    assert set(trial) == {0, 15, 16, 32, 48, 63}
    for mode, r in trial.items():
        base = trial[mode & 15]
        assert r["info"] == base["info"] and r["fee_diff"] == "0"
        assert r["nodes"] == base["nodes"]
        if mode >= 16:
            assert r["dark_tested"] == "1"
for mode in (0, 16, 32, 48, 15, 63):
    batch = [trial[mode] for trial in groups.values()]
    counts = {k: sum(int(row[k]) for row in batch)
              for k in ("records", "anchor_mismatch", "overdraw", "counters", "unbalanced", "score_diff")}
    print(mode, counts, "changed choices", sum(row["same"] == "0" for row in batch))

roots = defaultdict(dict)
for r in read("choices"):
    key = r["case"], r["arm"], int(r["mode"])
    assert r["id"] not in roots[key]
    roots[key][r["id"]] = r
for (name, arm, mode), candidates in roots.items():
    result = groups[name, arm][mode]
    original = roots[name, arm, 0]
    assert candidates.keys() == original.keys()
    assert candidates[result["pick"]]["feasible"] == "1"
    assert sum(int(c["nodes"]) for c in candidates.values()) == int(result["nodes"])
    assert sum(c["score"] != original[i]["score"] for i, c in candidates.items()) == int(result["score_diff"])
    for i, c in candidates.items():
        assert all(c[k] == original[i][k] for k in ("nodes", "dirs", "feasible"))

windows = defaultdict(list)
for r in read("window"):
    assert r["not_applied"] == "0"
    windows[r["arm"], r["variant"]].append(r)
for key, data in windows.items():
    assert [int(r["rd"]) for r in data] == [12, 13, 14]
    print(key, "AUS attacks", [int(r["attacks"]) for r in data])
assert len(windows) == 4
