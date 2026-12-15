"""Check the frozen width probe, or rebuild its table from the observer's output.

Only legal roots from one position are regrouped. Numbers in the table refer
to their IDs in that position's full pool. A 12-bit mask skips ID 8 (U).
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import itertools
from collections import Counter
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
SOURCES = HERE / "portfolio84-inputs.tsv"
U = 8
FULL = (1 << 12) - 1
TABLE = "budget125.tsv"
DIGEST = "4c1c6da776ca3d0e9e306f00347dbca42ca074bac1b12cdbd8c9e5890129da4b"


def check(test, why):
    if not test:
        raise ValueError(why)


def bitset(ids):
    return sum(1 << i for i in set(ids))


def pools():
    for start in range(12):
        bits = 127 << start
        yield (bits & FULL) | (bits >> 12)
    for group in itertools.combinations(range(12), 8):
        yield bitset(group)


class Arm(NamedTuple):
    paid: int
    contenders: int
    later: int
    stage2_ids: int
    stage3_ids: int
    final_size: int
    completed4: int
    discarded: int
    winner: int


def groups(files):
    for path in files:
        with path.open(encoding="ascii", newline="") as stream:
            block = []
            for row in csv.reader(stream, delimiter="\t"):
                if row[0] == "T" and block:
                    yield block
                    block = []
                block.append(row)
            if block:
                yield block


def measure(block):
    t, *lines = block
    tag, name, info, seat, mask, arm, method = t[:7]
    mask, arm = int(mask), int(arm)
    paid, early, mid, later, draws, finals = map(int, t[7:13])
    check(tag == "T" and arm in (10, 11), "invalid group")
    active = mask or FULL
    ids = [i + (i >= U) for i in range(12) if active >> i & 1]
    if arm == 11:
        ids = sorted(ids + [U])
    check(early == len(ids) == len(t[13:]), "screen count")
    trees = active.bit_count() == 7
    cap = 96 if trees else 96 - (13 - early)
    winner, two, three, charges = [], [], [], {}
    for i, raw in zip(ids, t[13:], strict=True):
        identity, kind, cost, visits, stage, depth, score, chosen = raw.split(",")
        check(i == int(identity) and kind == ("U" if i == U else "W" if i > U else "P"), "root identity")
        charges[i] = int(cost)
        if int(stage) >= 2:
            two.append(i)
        if int(stage) >= 3:
            three.append(i)
        if int(chosen):
            winner.append(i)
    check(len(winner) == 1 and sum(charges.values()) == early + mid + later == paid <= cap, "node ledger")
    cursor, depth_cost = 0, Counter()
    per_root, events, panels, contenders = Counter(), {}, {}, []
    for letter, *cells in lines:
        if letter == "P":
            phase, draw, size, ok = map(int, cells)
            check((phase, draw) not in panels and phase in (3, 4) and ok in (0, 1), "panel identity")
            panels[phase, draw] = size, ok
            continue
        check(letter == "E", "unknown record")
        phase, slot, draw, start, end, limit, reused, score, ok = map(int, cells)
        check(0 <= slot < len(ids) and cursor == start <= end <= limit <= cap and ok in (0, 1), "cursor")
        identity = ids[slot]
        if phase == 0:
            check(end == start + 1 and ok, "screen fee")
        if phase == 3 and identity != U:
            contenders.append((identity, draw, end - start, reused, score, ok))
        events.setdefault((phase, draw), []).append((identity, end - start, ok))
        per_root[identity] += end - start
        depth_cost[phase] += end - start
        cursor = end
    check(charges == per_root and cursor == paid, "root sum")
    check(depth_cost[0] == early and depth_cost[3] == mid and depth_cost[2] + depth_cost[4] == later,
          "stage sums")
    check(sorted(i for i, _, _ in events[0, 0]) == ids, "screen portfolio")
    complete, rejected, planned = 0, 0, 0
    if trees:
        check(not panels and not draws and not mid and method == "ismcts_ucb", "tree path")
    else:
        check(set(panels) == {p for p in events if p[0] in (3, 4)}, "missing panel")
        check(panels[3, 0] == (len(two), 1), "first common trial")
        check(sorted(i for i, _, _ in events[3, 0]) == two, "contender group")
        planned = panels[4, 0][0]
        for key, (size, ok) in panels.items():
            trial = events[key]
            check(0 < len(trial) <= size and bool(ok) == (len(trial) == size and all(e[2] for e in trial)),
                  "trial completion")
            check(len({i for i, _, _ in trial}) == len(trial), "participant repeated")
            if not ok:
                rejected += sum(c for _, c, _ in trial)
            if key[0] == 4 and ok:
                complete += 1
                check(size == planned and sorted(i for i, _, _ in trial) == three, "finalist group")
        check(method == "staged_shared_panel_" + ("ply4" if complete else "ply3_fallback"), "depth")
        check(draws == (complete or 1) and finals == (planned if complete else len(two)), "reported draws")
        check(winner[0] in (three if complete else two), "not adjudicated")
    return ((name, mask, arm), (info, seat), contenders,
            Arm(paid, mid, later, bitset(two), bitset(three), planned, complete, rejected, winner[0]))


def convert(files, manifest):
    measured, prefix, sight = {}, {}, {}
    for block in groups(files):
        key, identity, stage, arm = measure(block)
        name, mask, side = key
        check(name in manifest and key not in measured, "duplicate or unknown input")
        check(sight.setdefault(name, identity) == identity, "view changed")
        check(prefix.setdefault((name, mask), stage) == stage, "ordinary deep trial changed")
        measured[key] = arm
    return measured


def render(records, manifest):
    masks = sorted(pools())
    check(len(set(masks)) == 507 and len(manifest) == 11, "sample population")
    rows = ["case\tmask\tarm\t" + "\t".join(Arm._fields)]
    count = 0
    for name in manifest:
        for mask in [0] + masks:
            for side in ([11] if not mask else [10, 11]):
                key = name, mask, side
                rows.append("\t".join(map(str, (*key, *records[key]))))
                count += 1
    check(count == len(records), "unexpected groups")
    return ("\n".join(rows) + "\n").encode("ascii")


def describe(records):
    for n in (7, 8):
        pairs = [(records[name, mask, 10], b) for (name, mask, side), b in records.items()
                 if mask.bit_count() == n and side == 11]
        print("width", n, "pairs", len(pairs),
              "deep losses", sum(bool(a.stage2_ids & ~b.stage2_ids) for a, b in pairs),
              "later losses", sum(bool(a.stage3_ids & ~b.stage3_ids) for a, b in pairs),
              "U wins", sum(b.winner == U for _, b in pairs),
              "other switches", sum(b.winner != U and a.winner != b.winner for a, b in pairs))
        if n == 8:
            print("planned widths", sorted(Counter((a.final_size, b.final_size) for a, b in pairs).items()))
            print("fell back", sum(not b.completed4 for a, b in pairs),
                  "both fell back", sum(not a.completed4 and not b.completed4 for a, b in pairs),
                  "fewer full final draws", sum(a.completed4 > b.completed4 for a, b in pairs),
                  "U also lost", sum(a.completed4 > b.completed4 and b.winner != U for a, b in pairs))
            for arm, side in zip((10, 11), zip(*pairs), strict=True):
                print("arm", arm, "paid", sum(x.paid for x in side),
                      "complete final draws", sum(x.completed4 for x in side),
                      "spent on rejected draws", sum(x.discarded for x in side))


def load_table(path):
    result = {}
    with path.open(encoding="ascii") as stream:
        for row in list(csv.reader(stream, delimiter="\t"))[1:]:
            name, mask, side, *cells = row
            key = name, int(mask), int(side)
            check(key not in result, "duplicate budget record")
            result[key] = Arm(*map(int, cells))
    return result


def check_witness(records):
    example = HERE / "budget125-1935.tsv"
    check(hashlib.sha256(example.read_text(encoding="ascii").encode("ascii")).hexdigest() ==
          "db1a3b45fac2d94eddbbc4fb0d2e6728b86490fd844ab8b81ffee834753b9a2b", "witness identity")
    sides = set()
    for block in groups([example]):
        key, _, _, arm = measure([r for r in block if r[0] != "N"])
        check(records[key] == arm and key[1] == 1935, "witness accounting")
        sides.add(key[2])
        charges = {int(r[1]): r for r in block if r[0] == "N"}
        check(len(charges) == arm.paid - sum(int(r[7]) == 0 for r in block if r[0] == "E"), "unit fees")
        if key[2] == 11:
            for old, new in [(52, 53), (54, 55), (58, 59)]:
                a, b = charges[old], charges[new]
                check(a[-1] == b[-1] and b[4] == "0" and b[-1].split(",")[3] == "0", "missing witness")
    check(sides == {10, 11}, "missing comparison")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--events", type=Path, nargs="+", help="one or more disjoint observer files")
    ap.add_argument("--export", type=Path, help="create a separate table from new events, no baseline check")
    args = ap.parse_args()
    if args.export and not args.events:
        ap.error("--export needs --events")
    check(hashlib.sha256(SOURCES.read_text(encoding="ascii").encode("ascii")).hexdigest() ==
          "7f2f44d9b654b05a8a9f2a5d71df5811fe3aa4059b7437c664ca484a3fb8f003", "source index")
    with SOURCES.open(encoding="ascii") as f:
        manifest = {r["case"]: r["sha256"] for r in csv.DictReader(f, delimiter="\t")}
    table = HERE / TABLE
    records = convert(args.events, manifest) if args.events else load_table(table)
    raw = render(records, manifest)
    if args.export:
        with args.export.open("xb") as f:
            f.write(raw)
    else:
        check_witness(records)
        check(raw == table.read_text(encoding="ascii").encode("ascii"), "observations differ from table")
        check(hashlib.sha256(raw).hexdigest() == DIGEST, "frozen table identity")
    describe(records)
    print("verified", len(records), hashlib.sha256(raw).hexdigest())


if __name__ == "__main__":
    main()
