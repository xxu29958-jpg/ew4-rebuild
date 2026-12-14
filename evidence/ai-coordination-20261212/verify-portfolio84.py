"""Rebuild the opportunity ledger from the four versions of narrow82.cpp, or verify the public reduction."""
import argparse
import csv
import hashlib
import io
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = Path.cwd() if (Path.cwd() / "tools/strategy_lab").is_dir() else HERE.parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from strategy_lab.competition import Decision, Entry, compare  # noqa: E402

TAGS = ("81", "82", "83", "84f")
MODES = ("control", "held")
FIELDS = "winner10 winner11 cap10 cap11 attempt visit shallow drop fewer shifted tied fourth".split()


def need(ok, label):
    if not ok:
        raise ValueError(label)


def raw(path):
    rows = {}
    originals = {}
    for line in path.read_text(encoding="utf8").splitlines():
        key, info, seat, mask, arm, mode, cost, *body = line.split("\t")
        mask, arm, cost = int(mask), int(arm), int(cost)
        entries, records = [], {}
        for field in body:
            i, role, bill, count, stage, depth, score, won = field.split(",")
            i = int(i)
            need(role in ("P", "W", "U") and won in ("0", "1") and i not in records, "entry")
            entries.append(Entry(i, int(stage), int(count), int(bill), won == "1", role == "U"))
            records[i] = tuple(map(int, (bill, count, stage, depth, score)))
        # IDs here are rejoined by unique full directives and optional
        # intent in C++, never by the position within a supplied subset.
        d = Decision((key, info, seat, mask), 96, (cost,), 0, 0, tuple(entries))
        if not mask:
            need(key not in originals and arm == 11 and len(records) == 13, "original")
            originals[key] = line
            continue
        need(mask.bit_count() in (6, 7) and arm in (10, 11) and mode == "ismcts_ucb", "pool")
        need(len(entries) == mask.bit_count() + arm - 10, "width")
        need(sum(e.optional for e in entries) == arm - 10, "probe")
        pair = rows.setdefault((key, mask), {})
        need(arm not in pair, "duplicate")
        pair[arm] = (d, records)
    return originals, rows


def summarize(pair):
    (off, a), (on, b) = pair[10], pair[11]
    change = compare(off, on)
    need(not change.removed and not change.added, "ordinary content changed")
    first, second = off.winner.key, on.winner.key
    missed = any(a[i][0] > 1 and b[i][0] == 1 for i in a)
    visit = any(a[i][1] and not b[i][1] for i in a)
    shifted = any(a[i][1] == 1 and a[i][:4] == b[i][:4] and a[i][4] != b[i][4] for i in a)
    equal = second in a and first != second and all(a[i][:4] == b[i][:4] for i in (first, second))
    return [first, -1 if on.winner.optional else second, sum(off.spent), sum(on.spent), int(missed), int(visit),
            int(b[second][3] == 1), int(bool(change.demoted)), int(bool(change.lost_visits)), int(shifted),
            int(equal), sum(rec[3] == 4 for rec in b.values())]


def columns():
    return ["group", "case", "mask"] + [tag + "_" + f for tag in TAGS for f in FIELDS]


def reduce(folder, initial):
    out = io.StringIO()
    w = csv.writer(out, delimiter="\t", lineterminator="\n")
    w.writerow(columns())
    for name in MODES:
        baseline = {}
        cases = {}
        for tag in TAGS:
            path = initial if name == "control" and tag == TAGS[0] else folder / f"{name}{tag}.tsv"
            originals, rows = raw(path)
            if not baseline:
                baseline = originals
            need(originals == baseline, "full pool changed")
            for key, pair in rows.items():
                cases.setdefault(key, []).extend(summarize(pair))
        for (key, mask), values in sorted(cases.items()):
            need(key in baseline and len(values) == len(TAGS) * len(FIELDS), "incomplete")
            w.writerow([name, key, mask, *values])
    return out.getvalue()


def verify(content):
    rows = csv.DictReader(io.StringIO(content), delimiter="\t")
    need(rows.fieldnames == columns(), "header")
    by_group = {k: set() for k in MODES}
    summary = Counter()
    for row in rows:
        need(None not in row and None not in row.values() and row["group"] in MODES, "shape")
        group = row["group"]
        mask = int(row["mask"])
        key = row["case"], mask
        need(0 < mask < 4096 and mask.bit_count() in (6, 7) and key not in by_group[group], "mask")
        by_group[group].add(key)
        shared = all(int(row[f"{tag}_winner11"]) >= 0 for tag in ("81", "84f"))
        for t in TAGS:
            d = {k: int(row[f"{t}_{k}"]) for k in FIELDS}
            need(0 < min(d["cap10"], d["cap11"]) <= max(d["cap10"], d["cap11"]) <= 96, "budget")
            need(0 <= d["winner10"] <= 12 and -1 <= d["winner11"] <= 12, "winner")
            for k in FIELDS[4:-1]:
                need(d[k] in (0, 1), "indicator")
                summary[group, t, k] += d[k]
                if shared:
                    summary[group, t, "common_" + k] += d[k]
            summary[group, t, "won"] += d["winner11"] < 0
            summary[group, t, "fourth"] += d["fourth"]
            summary[group, t, "common"] += shared
            summary[group, t, "common_reverse"] += shared and d["winner10"] != d["winner11"]
    for group, count in zip(MODES, (3, 8)):
        runs = by_group[group]
        counts = Counter(row[0] for row in runs)
        need(len(counts) == count and set(counts.values()) == {1716}, "subset coverage")
        for tag in TAGS:
            names = ("won", "visit", "shallow", "fourth", "common", "common_reverse",
                     "common_drop", "common_fewer", "common_shifted", "common_tied")
            print(group, tag, dict(zip(names, (summary[group, tag, k] for k in names))))
        for k in ("visit", "attempt", "shallow", "common_shifted", "common_tied"):
            need(not summary[group, "84f", k], k)
    print("Normalized ledger sha256", hashlib.sha256(content.encode()).hexdigest())



def archive(ledger):
    expected = {
        "pairs": "f118330f981be48f493faa2ac4ce81db5959fc7ab07f5a462df46484546e7d16",
        "inputs": "7f2f44d9b654b05a8a9f2a5d71df5811fe3aa4059b7437c664ca484a3fb8f003",
        "actions": "3f094380902a47ae8136506c9ee8e93f302c2310a207f7af77664955d3eb96c7",
        "orders": "462e1193ad2a73d32ec9977a307fcf3703d7a3a5b35c3a463603aefca2bbf1b6",
    }
    records = {}
    for name, digest in expected.items():
        data = ledger if name == "pairs" else (HERE / f"portfolio84-{name}.tsv").read_text(encoding="utf8")
        need(hashlib.sha256(data.encode()).hexdigest() == digest, f"{name} hash")
        records[name] = csv.DictReader(io.StringIO(data), delimiter="\t")
    inputs = {(r["group"], r["case"], r["sha256"]) for r in records["inputs"]}
    need(len({x[2] for x in inputs}) == 11, "inputs")
    need({(r["group"], r["case"]) for r in records["pairs"]} == {x[:2] for x in inputs}, "coverage")
    actions, orders = list(records["actions"]), list(records["orders"])
    for version in ("before", "after"):
        end_hash = None
        for phase in ("turn", "handoff"):
            def matches(r):
                return r["phase"] == phase and r["variant"] == version

            a = list(filter(matches, actions))
            o = list(filter(matches, orders))
            [(reason, ticks, queued, settled, rejected, *last)] = [
                r["fields"].split(",") for r in o if r["event"] == "END"]
            [(start, _, _, end)] = [r["fields"].split(",") for r in o if r["event"] == "HASH"]
            need(reason == "round_boundary" and int(ticks) == len(a), "phase length")
            need(all(int(r["tick"]) == i for i, r in enumerate(a, 1)), "steps")
            need(all(r["accepted"] in ("-1", "1") and int(r["nodes"]) <= 96 for r in a), "action")
            need(queued == settled and int(settled) == sum(r["accepted"] == "1" for r in a)
                 and int(rejected) == 0, "pending")
            need(end_hash is None or start == end_hash, "resume")
            end_hash = end
            if phase == "turn":
                need(start == "2d3f9fac9dd5b46abe71289ea3da3a125a84625dd5c7c16cf0c1c87d3f8a4668", "input")
                hits = [r for r in a if r["accepted"] == "1" and r["seat"] == "28" and r["command"] == "3"]
                need(len(hits) == 2 and all(r["opp_id"] == "189" for r in hits), "engagement")
                print(version, "losses", *(sum(int(r[k]) for r in hits) for k in ("self_loss", "other_loss")))
            else:
                need(last[2:5] == ["2", "2", "1"], "handoff")
    print("Matched ledger, distinct inputs, submitted and settled commands, save continuity and player prompt")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--raw", type=Path, help="folder containing full paired outputs")
    p.add_argument("--initial", type=Path, help="optional separate control81.tsv")
    p.add_argument("--export", type=Path, help="write a new reduction, requires --raw")
    args = p.parse_args()
    ledger = HERE / "portfolio84-pairs.tsv"
    if args.raw:
        text = reduce(args.raw, args.initial or args.raw / "control81.tsv")
        verify(text)
        archive(text)
        if args.export:
            with args.export.open("x", encoding="utf8", newline="\n") as f:
                f.write(text)
        else:
            need(text == ledger.read_text(encoding="utf8"), "archived ledger mismatch")
    else:
        need(not (args.export or args.initial), "missing --raw")
        text = ledger.read_text(encoding="utf8")
        verify(text)
        archive(text)
