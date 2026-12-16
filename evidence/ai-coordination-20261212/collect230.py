"""Read stamped observations, not the game tree. Arguments are previous-run directory,
new experiment directory and a fresh JSON output path. Run without -O."""

import csv
import json
import sys
from collections import defaultdict
from hashlib import sha256
from pathlib import Path


if not __debug__:
    raise RuntimeError("run without -O")
previous, study, out = map(Path, sys.argv[1:])
por = study / "por"
parent = previous / "replay/70"
original = parent / "end.ew4save"


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def rows(f):
    return list(csv.DictReader(f.read_text("utf8").splitlines(), delimiter="\t"))


def values(r, fields):
    return [int(r[k]) for k in fields.split()]


def batch(prefix, exe, ext="ok"):
    table = prefix.with_suffix(".tsv")
    log = prefix.with_suffix(".log")
    stamp = prefix.with_suffix("." + ext).read_text().split()
    assert stamp[1:] == [digest(p) for p in (exe, table, log)]
    return table, log


def cases():
    prior = rows(parent / "actual.tsv")
    assert prior[:6] == rows(por / "original.tsv")
    old, _ = batch(por / "options", por / "fixed/review.exe", "sha")
    table, log = batch(por / "answers", por / "reply/reply.exe", "sha")
    assert old.read_bytes() == table.read_bytes()
    assert (por / "answers.sha").read_text().split()[0] == (por / "options.sha").read_text().split()[0]
    result = {}
    for line in table.read_text().splitlines():
        tag, *v = line.split("\t")
        if tag == "CASE":
            tick = int(v[0])
            record = result[tick] = {"origin": list(map(int, v[1:])), "moves": [], "options": []}
            before = prior[tick - 1]
            assert before["via"] == "joint_tree" and before["oep"] == "oep_explicit_wait"
            assert record["origin"][:5] == values(before, "round seat src unit target")
            record["order"] = values(
                before, "sector mission before after assigned reserve guard legal closer same_rng"
            )
            record["snapshot"] = digest(por / f"cut-{tick}.ew4save")
        elif tag == "LIVE":
            record["moves"].append(list(map(int, v)))
        elif tag == "W":
            record["winner"] = list(map(int, v))
        elif tag == "R":
            slot, *a = map(int, v)
            assert slot == len(record["options"])
            record["options"].append({"candidate": a, "responses": []})
        elif tag == "END":
            record["status"] = v
        else:
            raise ValueError(tag)
    lines = log.read_text().splitlines()
    ticks = iter(result)
    prev = None
    assert len(lines) % 2 == 0
    for a, b in zip(lines[::2], lines[1::2]):
        tag, *u = a.split("\t")
        fin, *v = b.split("\t")
        r = list(map(int, u))
        j = list(map(int, v))
        assert tag == "TRY" and fin == "END" and r[:2] == j[:2]
        if r[0] == 0 and prev != 0:
            tick = next(ticks)
        prev = r[0]
        op = result[tick]["options"][r[0]]
        op["queries"] = op.get("queries", 0) + 1
        if r[10]:
            op["responses"].append(r[1:] + j[2:])
    return result


def index(rows, name):
    result = defaultdict(list)
    for r in rows:
        result[r[name]].append(r)
    return result


def movement(rows, seat):
    orders = []
    for r in rows:
        if int(r["seat"]) != seat or r["accepted"] == "1":
            continue
        if r["unit"] == "0":
            continue
        orders.append(values(r, "unit src dst target card command before after"))
    return orders


def collect():
    experiments = cases()
    phase = por / "phase.exe"
    src = index(rows(batch(study / "cases/direct", study / "cases/direct.exe")[0]), "key")
    actual = index(rows(batch(por / "formal", phase)[0]) + rows(batch(por / "formal-rest", phase)[0]), "key")
    following = index(rows(batch(por / "sequel", phase)[0]), "key")
    for tick, rec in experiments.items():
        rnd, seat, start, uid, goal = rec["origin"][:5]
        for slot, item in enumerate(rec["options"]):
            key = f"{tick}_{slot}"
            (one,) = src.pop(key)
            assert values(one, "uid from") == [uid, start]
            item["direct"] = values(
                one,
                "cost0 age0 base frozen place distance before landed owner transport cost age reset hp goal other0 other1",
            )
            group = actual.pop(key)
            summary = "uid site cost age hp round"
            f = values(group[0], summary)
            assert all(values(r, summary) == f for r in group)
            assert (f[0], f[5]) == (uid, rnd + 1)
            item["handover"] = f[1:-1]
            item["probes"] = [
                values(r, "side index actor start land goal status before remaining actor0 actor1 movement")
                for r in group
                if r["status"] != "-1"
            ]
            if not slot:
                assert not item["probes"] and len(group) == 1
                continue
            base = study / "results" / f"option-{tick}-{slot}"
            output, tsv, log, seal = [base.with_suffix("." + ext) for ext in ("ew4save", "tsv", "log", "ok")]
            args = [slot, start, *item["candidate"][1:3], seat, goal]
            hashes = [
                digest(p)
                for p in (por / f"cut-{tick}.ew4save", por / "branch/branch.exe", original, output, tsv, log)
            ]
            assert json.loads(seal.read_bytes()) == [tick, uid, list(map(str, args)), *hashes]
            events = rows(tsv)
            assert all(x["accepted"] != "0" for x in events)
            assert values(events[1], "unit src dst accepted") == [uid, start, args[2], 1]
            if args[3] >= 0:
                assert values(events[3], "unit src dst accepted") == [uid, args[2], args[3], 1]
            reports = [
                list(map(int, x.split("\t")[1:]))
                for x in log.read_text().splitlines()
                if x.startswith("CLOSE\t")
            ]
            assert [r[:4] for r in reports] == [[4, rnd + 1, 0, 1], [3, rnd + 1, 0, 1]]
            end = reports[-1]
            assert end[4:7] == [uid, f[1], f[4]]
            item["trace"] = [
                len(events),
                sum(x["accepted"] == "1" for x in events),
                sum(int(x["reviews"]) for x in events),
                sum(int(x["nodes"]) for x in events),
                max(int(x["nodes"]) for x in events),
            ]
            item["signatures"] = hashes[3:5]
            item["orders"] = movement(events, seat)
            item["tail"] = end[7:]
            if tick == 5:
                (other,) = following.pop(str(slot))
                item["following"] = values(other, "uid site cost age hp")
    assert not actual and not following and not src
    return {"base": digest(original), "cases": experiments}


with out.open("x", encoding="utf8", newline="\n") as fp:
    json.dump(collect(), fp, separators=(",", ":"))
    fp.write("\n")
