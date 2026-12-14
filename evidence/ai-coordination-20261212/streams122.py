"""Recount the published streams122 observations without game assets or private seeds."""
import csv
import itertools
from collections import defaultdict
from fractions import Fraction
from pathlib import Path


def check(ok, context):
    if not ok:
        raise ValueError(context)


def rows(name):
    with Path(__file__).with_name(f"streams122-{name}.tsv").open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def total(records, field):
    return sum(int(r[field]) for r in records)


def joint_words():
    # Exact small fair-bit model. This says nothing about independence of a generator.
    for step in (1, 2):
        for n in (2, 4):
            ix = step - 1
            sums, gaps, lower, miss = [], [], [], []
            for bits in itertools.product((0, 1), repeat=step * (n - 1) + 2):
                pairs = [bits[i:i + 2] for i in range(0, step * n, step)]
                a = [-x * y for x, y in pairs]
                b = [-x * (1 - y) for x, y in pairs]
                sums.append(min(x + y for x, y in pairs))
                gaps.append(min(a) - min(b))
                lower.append(Fraction(sum(sorted(a)[:n // 2]), n // 2))
                miss.append(not min(a))
            def mean(values):
                return Fraction(sum(values), len(values))
            if n == 2:
                check(mean(sums) == (Fraction(3, 4), Fraction(5, 8))[ix], "minimum")
                check(mean(gaps) == (Fraction(1, 8), 0)[ix], "gap")
            else:
                check(mean(lower) == (Fraction(-7, 16), Fraction(-121, 256))[ix], "tail")
                check(mean(miss) == (Fraction(13, 32), Fraction(81, 256))[ix], "miss")


def addresses():
    costs = defaultdict(dict)
    distance = {"0": 1, "A": 1 << 32, "B": 0x9e3779b97f4b}
    for row in rows("costs"):
        case, arm = row["case"], row["arm"]
        check(arm not in costs[case] and arm in distance, case)
        costs[case][arm] = row
        nodes = int(row["nodes"])
        check(0 <= int(row["incomplete"]) <= nodes <= 96, case)
        check(sum(int(row[s]) for s in ("screen", "deepen", "final")) == nodes, case)
        lengths = row["lengths"]
        lengths = [] if lengths == "-" else list(map(int, lengths.split(",")))
        check(len(lengths) <= 65535 and all(0 <= x <= 1 << 32 for x in lengths), case)
        # Merge ordered half-open intervals, counting each reused position after its first use.
        end = reused = 0
        for i, length in enumerate(lengths):
            begin = 2 + i * distance[arm]
            reused += max(0, min(end - begin, length))
            end = max(end, begin + length)
        check(end <= 1 << 64 and int(row["words"]) == sum(lengths), case)
        check(reused == int(row["reused"]) and (arm == "0" or not reused), case)
        if row["group"] == "current":
            check(row["accepted"] == ("-1" if row["issued"] == "-" else "1"), case)
        else:
            check(row["issued"] == row["accepted"] == "na", case)
    check(len(costs) == 390, "inputs")
    for case, group in costs.items():
        head = group["0"]
        if len(group) == 1:
            check(head["group"] == "current" and not any(map(int, head["lengths"].split(",")[1:])), case)
            continue
        check(set(group) == set(distance), case)
        for r in group.values():
            check(all(r[k] == head[k] for k in ("version", "round", "seat", "mode", "candidates", "u_in")), case)
            check(r["lengths"].split(",")[0] == head["lengths"].split(",")[0], case)
    for arm, expected in zip(distance, [(32469, 115212, 93772), (32474, 113668, 0), (32459, 111596, 0)]):
        group = [r.get(arm, r["0"]) for r in costs.values()]
        v29 = [r for r in group if r["version"] == "29"]
        v28 = [r for r in group if r["version"] == "28"]
        check(len(v29) == 382 and len(v28) == 8, arm)
        check(tuple(total(v29, k) for k in ("nodes", "words", "reused")) == expected, arm)
        check(total(v28, "reused") == (978 if arm == "0" else 0), arm)
        check(total(v29, "u_in") == 3 and not total(v29, "u_won"), arm)
        print(arm, "V29 nodes, words, reused", *expected)
    return costs


def windows(costs):
    changed = {k for k, g in costs.items() if len({r["chosen"] for r in g.values()}) > 1}
    check(len(changed) == 17, "choice union")
    raw = defaultdict(list)
    for ev in rows("moves"):
        raw[ev["source"]].append(ev)
    winners = defaultdict(list)
    for rec in rows("choices"):
        if rec["chosen"] == "1":
            winners[rec["case"], rec["arm"]].append(rec["id"])
    grouped = {}
    distinct = {}
    for w in rows("windows"):
        k, a = key = w["case"], w["arm"]
        check(k in changed and key not in grouped and w["stop"] == "round_boundary" and w["rejected"] == "0", k)
        grouped[key] = w
        signature = {x: y for x, y in w.items() if x != "arm"}
        check(distinct.setdefault(w["source"], signature) == signature, key)
        c = costs[k][a]
        check(winners[key] == [c["chosen"]], key)
        seat = c["seat"]
        events = raw[w["source"]]
        own = [e for e in events if e["seat"] == seat]
        shots = [e for e in own if e["command"] == "3"]
        got = [e for e in events if e["opp_country"] == seat and e["command"] == "3"]
        both = {e["opp_country"] for e in shots} & {e["seat"] for e in got}
        check(len(own) == int(w["own"]) and len(own) + len(got) == len(events), key)
        check(len(shots) == int(w["attacks"]) and len(got) == int(w["received"]), key)
        check(len(both) == int(w["mutual"]), key)
        check(total(shots, "self_loss") + total(got, "other_loss") == int(w["hp_own"]), key)
        check(total(shots, "other_loss") + total(got, "self_loss") == int(w["hp_other"]), key)
        check(all(total(own, col) == int(w[col]) for col in ("cities", "claims")), key)
        if c["issued"] != "-":
            check(c["issued"].split(",")[:5] == [own[0][f] for f in ("command", "seat", "src", "dst", "card")], key)
    check(len(grouped) == 51 and len(distinct) == 36 and total(distinct.values(), "accepted") == 3874, "windows")
    check(set(raw) == set(distinct), "sources")
    for a, n in (("A", 13), ("B", 12)):
        keys = [k for k in changed if costs[k][a]["chosen"] != costs[k]["0"]["chosen"]]
        check(len(keys) == n and sum(costs[k][a]["issued"] != costs[k]["0"]["issued"] for k in keys) == 6, a)
        for arm in ("0", a):
            subset = [grouped[k, arm] for k in keys]
            print(a, n, "changed,", arm, "attacks received HP own/other claims cities mutual",
                  *(total(subset, col) for col in ("attacks", "received", "hp_own", "hp_other", "claims", "cities", "mutual")))


if __name__ == "__main__":
    joint_words()
    windows(addresses())
