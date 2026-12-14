"""Export the two private client handovers. Does not advance or change any state.
Inputs are the public evidence directory, the previous and current observer folders,
the current Android and state-check folders, the local delivery folder and a fresh output.
"""
from pathlib import Path
import csv
import hashlib
import json
import re
import shutil
import sys
import xml.etree.ElementTree as ET

if not __debug__:
    raise RuntimeError("Use Python without -O")
ref, old, current, arm, checks, delivery, out = map(Path, sys.argv[1:])


def sha(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def text(p):
    return p.read_text(encoding="utf-8-sig")


def read(p):
    return list(csv.DictReader(text(p).splitlines(), delimiter="\t"))


def write(name, rows):
    with (out / ("release120-" + name + ".tsv")).open("x", encoding="utf8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]), delimiter="\t", lineterminator="\n")
        w.writeheader()
        w.writerows(rows)


def digest(row):
    return hashlib.sha256(",".join(row[k] for k in ("battle", "strategy", "platform")).encode()).hexdigest()


runs, steps, orders, reviews, tiles, cut = [], [], [], [], [], []
for name in ("checks.tsv", "saves.tsv", "events.tsv", "build.json"):
    p = out / ("release120-" + name)
    assert not p.exists()
    shutil.copyfile(delivery / name, p)

for i, previous in enumerate(read(ref / "release101-runs.tsv"), 1):
    input_path = arm / ("r1relocated.ew4save" if i == 1 else "r2attack.ew4save")
    output_path = current / f"actual-{i}.ew4save"
    tsv = current / f"actual-{i}.tsv"
    log = current / f"actual-{i}.log"
    assert (previous["input_sha"] == sha(input_path)) == (i == 1)
    assert (previous["output_sha"] == sha(output_path)) == (i == 1)
    assert sha(old / tsv.name) == previous["raw_steps_sha"]
    assert sha(old / log.name) == previous["raw_log_sha"]
    compared = text(checks / log.name).splitlines()
    assert len(compared) == 3 and all(
        f"R={i+1}\tseat=2\tall=1\tpos=1\tturn=1\tbattle=1\tplatform=1\tstrategy=1" in x for x in compared)
    raw = read(tsv)
    baseline = read(old / tsv.name)
    if i == 1:
        assert raw == baseline and sha(output_path) == previous["output_sha"]
        assert previous["raw_steps_sha"] == sha(tsv) and previous["raw_log_sha"] == sha(log)
    else:
        assert raw[:10] == baseline[:10] and raw[10] != baseline[10]
        assert all(digest(x) == digest(y) for x, y in zip(raw[:13], baseline[:13]))
        assert digest(raw[13]) != digest(baseline[13])
        for label, root in (("old", old), ("now", current)):
            for ext in ("tsv", "log"):
                data = (current / f"{label}.{ext}").read_bytes()
                assert data and (root / f"actual-2.{ext}").read_bytes().startswith(data)
    runs.append(dict(cycle=i, input_sha=sha(input_path), output_sha=sha(output_path),
                     raw_steps_sha=sha(tsv), raw_log_sha=sha(log), steps=len(raw),
                     reviews=sum(int(x["reviews"]) for x in raw), nodes=sum(int(x["nodes"]) for x in raw),
                     peak=max(int(x["nodes"]) for x in raw), settled=sum(x["accepted"] == "1" for x in raw),
                     rejected=sum(x["accepted"] == "0" for x in raw), endpoint_checks=len(compared)))
    for row in raw:
        steps.append(dict(cycle=i, **{k: v for k, v in row.items() if k not in ("platform", "strategy", "battle")},
                          rng=digest(row)))
    for line in text(log).splitlines():
        event, *fields = line.split("\t")
        if event == "REVIEW":
            r = dict(zip("battle_round seat info nodes candidates surge winner label score draws".split(),
                         fields, strict=True))
            first, = [x for x in raw if x["seat"] == r["seat"] and x["reviews"] == "1"]
            end, = [x for x in raw if x["seat"] == r["seat"] and x["mode"] == "7"]
            reviews.append(dict(cycle=i, tick=first["tick"], **r, advance=end["tick"]))
        elif event == "DIRECTIVE":
            fields[-1] = fields[-1].rstrip(",") or "-"
            names = "battle_round seat sector mission target priority floor_money floor_industry committed reviewed reserves"
            orders.append(dict(cycle=i, **dict(zip(names.split(), fields, strict=True))))
        elif event == "END":
            assert fields[:7] == ["round_boundary", str(len(raw)), str(runs[-1]["settled"]),
                                   str(runs[-1]["settled"]), "0", "0", "32"]

for phase, file in (("before", "advance-0.xml"), ("after", "ready3-0.xml")):
    xml = arm / file
    for n in ET.parse(xml).iter("node"):
        value = n.get("content-desc", "")
        match = re.fullmatch(r"地块 (6797|6798|7013|7015|7017|7230|7448) .*? 国家 (\d+).*", value)
        if match:
            tiles.append(dict(phase=phase, tile=match[1], owner=match[2], text=value, xml_sha=sha(xml)))

views = []
for cycle, run in enumerate(runs, 1):
    view, = read(current / f"view-{cycle}.tsv")
    views.append(dict(cycle=cycle, **view))
identity = sha(current / "old-11.ew4save")
assert identity == sha(current / "now-11.ew4save")
base = current / "cuts"
for mask in range(8):
    row, = read(base / f"m{mask}.tsv")
    lines = [s.split("\t") for s in text(base / f"m{mask}.log").splitlines()]
    op = [s[2] for s in lines if s[0] == "OP"]
    decision, = (s[1:] for s in lines if s[0] == "DECISION")
    old_plan, = (s[1:] for s in lines if s[0] == "PRIOR")
    final, = (s[1:] for s in lines if s[0] == "FINAL")
    assert row["ok"] == "1" and row["outcome"] == "oep_accepted"
    assert all(s[1] == row["seat"] and s[3] == "1" for s in lines if s[0] == "OP")
    facts = {"input": identity, "mask": mask, **row, "events": ",".join(op) or "-"}
    facts.update(zip("seed actors population generations saved_first saved_deep".split(), decision, strict=True))
    for name, plan in (("prior", old_plan), ("final", final)):
        names = "first response third total potential rank ply2 ply3".split()
        facts.update(zip((name+"_"+k for k in names), plan[:8], strict=True))
        facts[name+"_actions"] = "|".join(plan[8:])
    cut.append(facts)

assert (base / "cert.tsv").read_bytes() == (base / "m7.tsv").read_bytes()
counts = []
for line in text(base / "cert.log").splitlines():
    key, *parts = line.split("\t")
    if key in ("LEGAL", "CLEAR", "MENU", "EXPECT", "CENSUS"):
        counts.append(dict(kind=key, values=",".join(parts)))
for name, records in (("runs", runs), ("tiles", tiles), ("cut", cut), ("viewport", views), ("counts", counts)):
    write(name, records)
    print(name, len(records))

# Identical first handover. Read the earlier archived data once at verification.
for name, records in (("steps", steps), ("directives", orders), ("reviews", reviews)):
    def first(rows):
        return [{k: str(v) for k, v in r.items()} for r in rows if str(r["cycle"]) == "1"]
    assert first(records) == first(read(ref / f"release101-{name}.tsv"))
    write(name, [x for x in records if int(x["cycle"]) == 2])
    print(name, len(records), "total")
