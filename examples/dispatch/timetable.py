"""Reconcile recorded deliveries with compiled schedules, without running a match."""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from panel_audit import match_paths, read_match  # noqa: E402
from transit import N, NETWORKS, RECEIPTS, fields, maps, require, shortest  # noqa: E402
from strategy_lab import artifacts, replay  # noqa: E402


def deadlines(exe, networks, layouts):
    """Enumerate all affordable (station, minute) pairs, without a shortest-path routine."""
    lines, expected = [], []
    for name, (_, geo) in layouts.items():
        for i in range(N):
            ready = [i % 5, (i + 3) % 7]
            close = [((j + i) * 7) % 19 for j in range(N)]
            live = {(v, t) for v, t in zip(geo["depots"], ready) if t <= close[v]}
            for t in range(max(close)):
                for a, b, ab, ba in geo["links"]:
                    for u, v, dt in [(a, b, ab), (b, a, ba)]:
                        if (u, t) in live and t + dt <= close[v]:
                            live.add((v, t + dt))
            for to in range(N):
                lines.append(" ".join(map(str, [name, to, *ready, *close])))
                expected.append(f"{name}\t{to}\t{int(any(s == to for s, _ in live))}")
    args = [exe.resolve(), networks, "--deadlines"]
    actual = subprocess.run(args, text=True, capture_output=True, input="\n".join(lines) + "\n",
                            check=True, timeout=30).stdout.splitlines()
    require(expected == actual, "missed a deadline or accepted an impossible delivery")
    for bad in [lines[0].split()[0], lines[0].rsplit(" ", 1)[0] + " -1", lines[0].rsplit(" ", 1)[0] + " 46"]:
        result = subprocess.run(args, text=True, capture_output=True, input=bad, timeout=5)
        require(result.returncode == 1 and not result.stdout, "invalid deadline accepted")


def timetable(exe, networks):
    lines = subprocess.run([exe.resolve(), networks], text=True, capture_output=True,
                           timeout=30, check=True).stdout.splitlines()
    columns = "network map_key from to minutes shifts stations_only bill1 bill2 bill3".split()
    require(lines and lines[0].split("\t") == columns, "unexpected timetable")
    table = {}
    for line in lines[1:]:
        name, *values = line.split("\t")
        key, u, v, minutes, shifts, limited, *prices = map(int, values)
        require((name, key, u, v) not in table and len(prices) == 3, "duplicate or incomplete quote")
        table[name, key, u, v] = minutes, shifts, limited, prices
    layouts = maps(networks)
    deadlines(exe, networks, layouts)
    require(len(table) == N*N*len(layouts), "wrong timetable size")
    for name, (key, geo) in layouts.items():
        minutes = shortest(geo)
        # One edge per feasible work period. No mid-road overnight stop.
        periods = [[int(u != v) if d <= 4 else math.inf for v, d in enumerate(row)]
                   for u, row in enumerate(minutes)]
        for k in range(N):
            for u in range(N):
                for v in range(N):
                    periods[u][v] = min(periods[u][v], periods[u][k] + periods[k][v])
        for u in range(N):
            for v in range(N):
                d = minutes[u][v]
                expected = (d, max(1, math.ceil(d / 4)),
                            max(1, periods[u][v]) if math.isfinite(periods[u][v]) else -1,
                            [3 + d, 4 + d, 5 + d])
                require(table.get((name, key, u, v)) == expected, "rule or schedule mismatch")
    return table


def report(folders, exe, networks):
    table = timetable(exe, networks)
    total, by_side, seen = Counter(), [Counter(), Counter()], set()
    for folder in folders:
        row, _ = read_match(folder, networks)
        identity = tuple(row[k] for k in ("source", "model", "map_key", "seed", "first", "left", "right"))
        require(identity not in seen, "duplicate archive")
        seen.add(identity)
        sizes = {int(r["id"]): int(r["load"]) for r in replay.read_tsv(folder / "jobs.tsv")}
        races = defaultdict(list)
        for r in replay.read_tsv(folder / "receipts.tsv", schema=RECEIPTS, allow_empty=True):
            side, origin, to, job, day, start, due, cost, outcome = fields(
                r, "side from to job day start due cost outcome")
            minutes, shifts, restricted, bills = table[row["network"], row["map_key"], origin, to]
            require(cost == bills[sizes[job] - 1] and start + shifts <= due, "inconsistent booking")
            delay = day - start - shifts
            require(0 <= delay <= 3, "delay outside support")
            x = Counter(orders=1, billed=cost, zero_distance=int(minutes == 0), multi_day=int(shifts > 1),
                        delayed=int(delay > 0), would_add_time=int(restricted > shifts),
                        would_miss=int(restricted >= 0 and start + restricted > due),
                        would_lose_route=int(restricted < 0))
            x[("served", "late", "beaten")[outcome]] += 1
            total.update(x)
            by_side[side].update(x)
            races[job].append((day, outcome))
        for items in races.values():
            if len(items) == 2:
                (a, left), (b, right) = items
                total.update(contested=1, same_day=int(a == b), both_late=int(left == right == 1),
                             tie_decided=int(a == b and {left, right} == {0, 2}))
    return dict(program=artifacts.file_sha256(exe), networks=artifacts.file_sha256(networks),
                station_pairs=len(table), matches=len(seen), totals=total, by_side=by_side)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", nargs="*", type=Path)
    parser.add_argument("--networks", type=Path, default=NETWORKS)
    parser.add_argument("--exe", type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(report(match_paths(args.folders), args.exe, args.networks), allow_nan=False, indent=2))


if __name__ == "__main__":
    main()
