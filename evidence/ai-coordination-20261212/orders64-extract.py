"""Extract original 1805 directives and queued attack links from release63's raw traces."""
import csv
import hashlib
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Use Python without -O")
ref, raw, out = map(Path, sys.argv[1:])


def table(p):
    with p.open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def write(name, columns, values):
    with (out / f"orders64-{name}.tsv").open("x", encoding="utf8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(columns.split())
        for v in values:
            assert len(v) == len(columns.split())
            w.writerow(v)


reviews, orders, linked, waits = [], [], [], []
wait_columns = "tick seat delegated unit src dst via planner anchor target sector mission before after assigned reserve guard legal closer oep attackable src_hp".split()
for i, run in enumerate(table(ref / "release63-runs.tsv"), 1):
    stems = [raw / f"actual-{i}.{ext}" for ext in ("tsv", "log")]
    for src, key in zip(stems, ("raw_steps_sha", "raw_log_sha")):
        assert hashlib.sha256(src.read_bytes()).hexdigest() == run[key]
    steps = table(stems[0])
    assert all(int(x["tick"]) == n for n, x in enumerate(steps, 1))
    day = i
    review = {}
    for line in stems[1].read_text(encoding="utf8").splitlines():
        tag, *values = line.split("\t")
        if tag == "REVIEW":
            day = int(values[0])
            seat = values[1]
            assert seat not in review
            tick, = [s for s in steps if s["seat"] == seat and s["reviews"] == "1"]
            assert int(tick["nodes"]) == int(values[3])
            review[seat] = (tick["tick"], day)
            reviews.append((i, tick["tick"], *values))
        elif tag == "DIRECTIVE":
            assert values[:2] == [str(day), seat]
            values[-1] = values[-1].rstrip(",") or "-"
            orders.append((i, *values))
    assert len(review) == 32
    assert len(steps) == int(run["steps"]) and {s["mode"] for s in steps} == {"3", "5", "6", "7"}
    for n, pending in enumerate(steps):
        mode = int(pending["mode"])
        if mode == 6:
            assert pending["command"] == "0" and pending["unit"] != "0" and pending["accepted"] == "-1"
            waits.append((i, *(pending[k] for k in wait_columns)))
        elif mode == 3:
            result = steps[n+1]
            assert result["mode"] == "5" and result["accepted"] == "1"
            for k in "seat unit src dst command card".split():
                assert pending[k] == result[k]
        elif mode == 5:
            assert n > 0 and steps[n-1]["mode"] == "3"
        elif mode == 7:
            assert pending["command"] == "0" and pending["unit"] == "0"
            assert pending["seat"] in review
            review[pending["seat"]] += (pending["tick"],)
    for index, part in enumerate(reviews):
        if part[0] == i:
            at, r, end = review[part[3]]
            assert at == part[1] and int(part[2]) == r and int(at) <= int(end)
            reviews[index] = (*part, end)
    for n, pending in enumerate(steps):
        if pending["accepted"] != "-1" or pending["command"] != "3" or pending["prior_followup"] != "3":
            continue
        assert n >= 2 and n + 1 < len(steps)
        issue, move, attack = steps[n-2], steps[n-1], steps[n+1]
        assert issue["command"] == move["command"] == "1" and attack["command"] == "3"
        assert (issue["accepted"], move["accepted"], attack["accepted"]) == ("-1", "1", "1")
        assert all(x["unit"] == move["unit"] and x["seat"] == move["seat"] for x in (issue, pending, attack))
        assert move["dst"] == pending["src"] == attack["src"]
        assert issue["next_followup"] == move["next_followup"] == "3"
        assert pending["next_followup"] == attack["prior_followup"] == "-1"
        assert pending["dst"] == attack["dst"]
        linked.append((i, move["seat"], move["unit"], issue["tick"], move["tick"], pending["tick"],
                       attack["tick"], move["src"], move["dst"], attack["dst"], attack["opp_id"]))

write("reviews", "cycle tick battle_round seat info nodes candidates surge winner label score draws advance", reviews)
write("directives", "cycle battle_round seat sector mission target priority floor_money floor_industry committed reviewed reserves", orders)
write("followups", "cycle seat unit issued moved follow attacked start arrive hit opponent", linked)
write("waits", "cycle " + " ".join(wait_columns), waits)
print(len(reviews), len(orders), len(linked), len(waits))
