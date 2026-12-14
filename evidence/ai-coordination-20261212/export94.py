"""Compress only the public, per-draw accounting from the scratch observer."""
from collections import defaultdict
import csv
from hashlib import sha256
from itertools import groupby
from pathlib import Path
import sys

FIELDS = ("case", "gate", "arm", "stream", "limit", "start", "order", "offset", "bills",
          "stop", "failed", "winner", "draws", "nodes", "outcome")


def check(ok, message):
    if not ok:
        raise ValueError(message)


def digest(parts):
    return sha256(repr(tuple(parts)).encode("ascii")).hexdigest()


def rows(path, cases, previous):
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        event, *v = line.split("\t")
        if event == "I":
            key, seat, arm, gate = v
            trials, panels, proposed, at_root = [], [], [], {}
            winner = None
        elif event == "C":
            label, original, role, spent, visits, stage, horizon, score, selected = v
            check(label not in at_root and role in "PUW", "proposal")
            at_root[label] = int(spent)
            proposed.append(",".join(v[1:]))
            if selected == "1":
                check(winner is None, "multiple winners")
                winner = label
        elif event == "T":
            trials.append(tuple(map(int, v)))
        elif event == "P":
            panels.append(tuple(map(int, v)))
        elif event == "S":
            info, seed, mode, nodes, draws, width, cap = v
            check(cap == "96" and mode == "staged_shared_panel_ply4" and winner is not None, "scope")
            if arm == "11" and gate == "9":
                check(previous[key] == [info, seat, mode, nodes, *proposed], "unmatched archive")
            limit = trials[-1][5]
            paid = defaultdict(int)
            cursor = 0
            for phase, i, identity, b, a, ceiling, cached, value, ok, last in trials:
                check(b == cursor and b <= a <= ceiling <= limit, "billing")
                paid[str(identity)] += a - b
                cursor = a
            check(paid == at_root and cursor == int(nodes), "cost mismatch")
            upgrades = sum(ok for phase, i, w, ok in panels if phase == 3)
            final = [(i, w, ok) for phase, i, w, ok in panels if phase == 4]
            check(1 <= upgrades <= len(final) and int(draws) == sum(x[2] for x in final), "coverage")
            by_index = [(i, list(g)) for i, g in groupby((t for t in trials if t[0] == 4), key=lambda t: t[1])]
            order = tuple(row[2] for row in by_index[0][1])
            seen = []
            failed = 0
            stop = "limit" if int(draws) == 64 else "gate"
            adjudicated = []
            for (i, w, ok), (j, group) in zip(final, by_index, strict=True):
                check(i == j and len(order) == w == int(width) and
                      tuple(t[2] for t in group) == order[:len(group)], "order")
                check(all(t[5] == limit for t in group) and all(t[8] for t in group[:-1])
                      and group[-1][8] == ok and (not ok or len(group) == w), "panel completion")
                if i < upgrades:
                    check(ok and i == len(adjudicated) and all(t[6] == 3 for t in group), "upgrades")
                    start = limit - group[-1][4]
                else:
                    check(all(t[6] == 0 for t in group), "not an uncached suffix")
                    check(i == len(adjudicated) and stop != "failed", "skipped draw")
                    price = [t[4]-t[3] for t in group]
                    if ok:
                        check(min(price) > 0 and all(t[3] < t[9] <= t[4] for t in group), "response")
                        seen.append(",".join(map(str, price)))
                    else:
                        failed = sum(price)
                        stop = "failed"
                if ok:
                    adjudicated.append(tuple((t[2], t[4]-t[3], t[6], t[7]) for t in group))
            stream = digest((cases[key], seat, info, seed, upgrades))
            yield (key, gate, arm, stream, limit, start, ",".join(map(str, order)), upgrades,
                   "/".join(seen) or "-", stop, failed, winner, draws, nodes, digest(adjudicated))
        else:
            raise ValueError("unknown event")


def original(paths):
    # Only the eleven old, unmodified portfolios are comparison references.
    selected = {}
    for path in paths:
        with path.open(encoding="utf-8-sig") as stream:
            for line in stream:
                key, info, seat, mask, arm, mode, nodes, *roots = line.strip().split("\t")
                if mask == "0":
                    check(key not in selected and arm == "11", "duplicate original")
                    selected[key] = [info, seat, mode, nodes, *roots]
    return selected


if __name__ == "__main__":
    folder, manifest, *prior = map(Path, sys.argv[1:])
    baseline = original(prior)
    with manifest.open(encoding="utf-8") as f:
        inputs = {r["case"]: r["sha256"] for r in csv.DictReader(f, delimiter="\t")}
    check(len(inputs) == 11 and inputs.keys() == baseline.keys(), "archive")
    table = [r for gate in (9, 1, 13) for r in rows(folder / f"observe-{gate}.tsv", inputs, baseline)]
    check(len(table) == 66, "wrong sample size")
    with (folder / "headroom94.tsv").open("x", encoding="utf-8", newline="") as f:
        writer = csv.writer(f, delimiter="\t", lineterminator="\n")
        writer.writerow(FIELDS)
        writer.writerows(table)
