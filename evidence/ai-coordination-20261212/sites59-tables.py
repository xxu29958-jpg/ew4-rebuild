"""Summarise private #99 probes without disclosing local paths, random states or saves."""
from collections import Counter
from pathlib import Path
import csv
import hashlib
import re
import sys

previous, root, out = map(Path, sys.argv[1:4])


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as s:
        return list(csv.DictReader(s, delimiter="\t"))


def write(name, data):
    with (out / ("sites59-" + name + ".tsv")).open("x", encoding="utf8", newline="") as s:
        writer = csv.DictWriter(s, list(data[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(data)


def sha(b):
    return hashlib.sha256(b).hexdigest()


manifest = []
changes = []
for label, arm in (("early_skip", "default1"), ("chosen", "stable2"), ("disabled", "disabled")):
    for mode in ("first", "category"):
        a = previous / (("new-disabled" if arm == "disabled" else "after") + "-" + mode + ".tsv")
        b = root / (arm + "-" + mode + ".tsv")
        diff = 0
        for source, target in zip(read(a), read(b), strict=True):
            if source == target:
                continue
            assert arm != "disabled" and mode == "category"
            assert all(source[f] == target[f] for f in source if not (f.startswith("land_") or f == "navy_draw"))
            diff += 1
            entry = dict(version=label, sample=source["sample"], seat=source["seat"], country=source["country"])
            for prefix, row in (("old", source), ("new", target)):
                for f in ("land_card", "land_site", "land_ok", "land_extra", "land_cash", "land_steel",
                          "land_draw", "navy_draw"):
                    entry[prefix + "_" + f] = sha(row[f].encode()) if f.endswith("_draw") else row[f]
            changes.append(entry)
        manifest.append(dict(version=label, mode=mode, rows=len(read(b)), different=diff,
                             previous=sha(a.read_bytes()), current=sha(b.read_bytes())))
write("manifest", manifest)
write("changes", changes)

seats = []
for name in ("early", "late"):
    folder = root / name
    steps = read(folder / "actions.tsv")
    for r in read(folder / "exit.tsv"):
        group = [v for v in steps if v["sample"] == r["sample"]]
        assert r["boundary"] == "boundary" and len(group) == int(r["steps"])
        assert all(s["after"] == "0" and s["prior"] == s["next"] and s["same_draw"] != "0" for s in group)
        assert all(s["ok"] == "1" and s["no_draw"] == "1" for s in group if s["cmd"] != "-1")
        orders = Counter(int(s["cmd"]) for s in group)
        calls = sum(int(s["calls"]) for s in group)
        options = [p for s in group for p in s["prior"].split("|") if p != "-"]
        assert all(int(p.split(",")[-1]) >= 37 for p in options)
        seats.append(dict(sample=r["sample"], seat=group[0]["seat"], country=group[0]["country"],
                          sha256=r["sha256"], steps=len(group), paired_calls=calls, proposals=len(options),
                          changed=0, private_draw_changed=0, moves=orders[1], attacks=orders[3], cards=orders[4],
                          trades=orders[13], waits=sum(s["status"] == "6" for s in group),
                          nodes=sum(int(s["nodes"]) for s in group), ending_calls=int(group[-1]["calls"])))
write("decisions", seats)

checks = []
for mode in ("ON", "OFF"):
    template = r"Test #\d+: (\S+) [ .]+Passed +([0-9.]+) sec"
    log = (root / ("guard-" + mode + ".log")).read_text(encoding="utf-8-sig")
    for title, elapsed in re.findall(template, log):
        checks.append(dict(mode=mode, test=title, result="pass", seconds=elapsed))
    if mode == "ON":
        assert "FAILED at test_regular_recruit_upkeep" in log
        retest = (root / "recheck-ON.log").read_text(encoding="utf-8-sig")
        (title, elapsed), = re.findall(template, retest)
        assert title == "dynamic-ai-tactics"
        checks.append(dict(mode=mode, test=title, result="pass_after_mode_check", seconds=elapsed))
assert len(checks) == 66
write("checks", checks)
