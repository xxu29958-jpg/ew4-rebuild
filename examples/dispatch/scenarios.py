"""Audit archived departures with numbered scenarios. No solver, refit or new matches."""
import argparse
from bisect import bisect_right
from collections import Counter
import csv
from dataclasses import dataclass
import io
from itertools import accumulate
import json
import math
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from fit import SCHEMA, TASK  # noqa: E402
import priority as archive  # noqa: E402
from priority import require  # noqa: E402
from transit import RECEIPTS, maps, shortest  # noqa: E402
from strategy_lab.deployment import read_predictor  # noqa: E402

COUNT = 96
MASK = 2**64 - 1
STRIDE = 0x9e3779b97f4a7c15


def combine(h, word):
    return h ^ ((word + STRIDE + (h << 6) + (h >> 2)) & MASK)


def panel(seed, weights):
    """Direct indexing, independent of stream advance and C++ categorical."""
    require(len(weights) == 10 and min(weights) >= 0 and sum(weights) == 1000, "traffic posterior")
    cdf = list(accumulate(weights))
    digest, draws = 0, []
    for i in range(COUNT):
        words = []
        for offset in range(13):
            x = (seed + STRIDE * (2 + i * 0x9e3779b97f4b + offset)) & MASK
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9 & MASK
            x = (x ^ (x >> 27)) * 0x94d049bb133111eb & MASK
            word = x ^ (x >> 31)
            digest = combine(digest, word)
            words.append(word)
        site = bisect_right(cdf, words[0] % 1000)
        draws.append((site, [x % 100 for x in words[1:]]))
    return digest, draws


@dataclass(frozen=True)
class Trip:
    van: int
    job: int
    origin: int
    target: int
    load: int
    due: int
    fare: int
    minutes: int
    trace: int

    @property
    def earliest(self):
        return self.job // 5 + max(1, (self.minutes + 3) // 4)

    def check(self, turn, distances, costs):
        require(self.job // 5 == turn // 2 and 0 <= self.origin < 10 and 0 <= self.target < 10
                and 1 <= self.load <= self.van + 1 and self.earliest <= self.due <= turn // 2 + 4
                and self.fare > 0 and self.minutes == distances[self.origin][self.target], "route terms")
        nodes = [i for i in range(10) if self.trace & (1 << i)]
        route = sorted(nodes, key=distances[self.origin].__getitem__)
        require(0 < self.trace < 1024 and route[0] == self.origin and route[-1] == self.target
                and sum(costs.get((x, y), math.inf) for x, y in zip(route, route[1:])) == self.minutes, "route stops")

    def thresholds(self, site):
        jam = (self.trace >> site) & 1
        return self.earliest + jam, min(80, 6 * (self.minutes + self.load)), 9 * (self.load + jam)

    def arrival(self, draw, second):
        site, rolls = draw
        base, a, b = self.thresholds(site)
        index = 2 * (3 * second + self.van)
        return base + (rolls[index] < a) + (rolls[index + 1] < b)

    def law(self, site):
        # Integer masses on 100 x 100 equally likely tickets, given one jam site.
        base, a, b = self.thresholds(site)
        return {base: (100-a)*(100-b), base+1: (100-a)*b + a*(100-b), base+2: a*b}


def exact(trip, weights, other):
    punctual = delay = revenue = 0
    level = Counter()
    peer = Counter()
    for site, mass in enumerate(weights):
        if not mass:
            continue
        # Same latent site for both, independent service tickets conditional on it.
        rival = other.law(site) if other else {}
        for day, n in rival.items():
            peer[day] += mass * n
        for day, n in trip.law(site).items():
            delay += mass * n * (day - trip.earliest)
            if day <= trip.due:
                level[day] += mass * n
                punctual += mass * n
                if other:
                    revenue += mass * n * sum(k for t, k in rival.items() if t > day)
    total = 1000 * 10000
    if not other:
        return punctual / total, delay / total, punctual / total, None
    # Diagnostic only. What would change if the two routes saw independent jams?
    independent = sum(n*k for day, n in level.items() for t, k in peer.items() if t > day)
    return punctual / total, delay / total, revenue / (total * 10000), independent / total**2


def forecast(trip, rival, second, draws, weights, entropy, model, reported):
    n = served = delay = 0
    for draw in draws:
        day = trip.arrival(draw, second)
        delay += day - trip.earliest
        if day <= trip.due:
            n += 1
            served += rival is None or day < rival.arrival(draw, 0)
    require((rival.van if rival else -1, n, served if second else -1, delay) == tuple(map(int, reported[:4])),
            "sampled times, competition or slot")
    slack = trip.due - trip.earliest
    if model is not None:
        risk = sum(w for i, w in enumerate(weights) if trip.trace & (1 << i))
        pred = model.predict([slack, trip.minutes, trip.load, risk, trip.trace.bit_count(), entropy])
        p, y = pred["deadline"].mean, pred["delay"].mean
    else:
        p, y = (.35, .7, .9, 1.)[slack], 1/3
    require(len(reported) == 6 and abs(float(reported[4]) - p) < 2e-6
            and abs(float(reported[5]) - y) < 2e-6, "predictor or units")
    on_time, time, paid, independent = exact(trip, weights, rival)
    return dict(trained=int(model is not None), second=second, contest=int(rival is not None),
                model_p=p, model_days=3*y, panel_p=n/COUNT, panel_days=delay/COUNT, exact_p=on_time,
                exact_days=time, panel_paid=served/COUNT if second else "-", exact_paid=paid if second else "-",
                separate_sites=independent if rival else "-")


def scores(observations):
    size = len(observations)
    if not size:
        return dict(n=0)

    def mse(key, label):
        return sum((r[key] - r[label])**2 for r in observations) / size

    out = dict(n=size, on_time=sum(r["punctual"] for r in observations),
               paid=sum(r["paid"] for r in observations), tied=sum(r["tied"] for r in observations))
    for source in ("model", "panel", "exact"):
        out[source + "_brier"] = round(mse(source + "_p", "punctual"), 8)
        out[source + "_rmse_days"] = round(math.sqrt(mse(source + "_days", "delay")), 8)
    if all(r["second"] for r in observations):
        for source in ("panel_paid", "exact_paid"):
            out[source + "_brier"] = round(mse(source, "paid"), 8)
    if all(r["contest"] for r in observations):
        out["separate_sites_brier"] = round(mse("separate_sites", "paid"), 8)
        out["sensitive"] = sum(abs(r["exact_paid"] - r["separate_sites"]) > 1e-12 for r in observations)
    return out


def settle(name, orders, forecasts, trips, receipts, current, history, expected, previous):
    """Reconcile only after all predictions are sealed. Never use a later choice as an input."""
    observed, seen = {}, []
    for line in receipts:
        kind, *fields = line.split("\t")
        require(kind == "R" and len(fields) == 11, "receipt")
        side, van, day, origin, target, job, start, due, fare, bill, result = map(int, fields)
        key = side, van, job
        require(key in trips and key not in observed, "unknown or repeated receipt")
        t = trips[key]
        require((origin, target, start, due, fare, bill) ==
                (t.origin, t.target, t.job // 5, t.due, t.fare, 2+t.load+t.minutes)
                and t.earliest <= day <= t.earliest + 3, "wrong terms or charge")
        require(not seen or seen[-1] < (day, side, van), "receipt order")
        seen.append((day, side, van))
        observed[key] = day, bill, result
    require(trips.keys() == observed.keys(), "missing receipt")
    ledger, hashes, totals = [], [0]*16, [Counter(), Counter()]
    dates = {(job, side): v[0] for (side, _, job), v in observed.items()}
    require(len(dates) == len(observed), "duplicate booking")
    check = []
    for key, (day, bill, result) in observed.items():
        side, van, job = key
        t = trips[key]
        rival = dates.get((job, 1-side))
        tied = day == rival
        first = rival is None or day < rival or (tied and side == int(current["first"]))
        require(result == (1 if day > t.due else 0 if first else 2), "settlement order")
        credit = t.fare if result == 0 else 0
        when = min(15, 2*day-1)
        row = (when, side, van, day, t.origin, t.target, job, job//5, t.due, t.fare, bill, result, credit)
        check.append(dict(zip(RECEIPTS, map(str, row), strict=True)))
        for x in (side, van, day, result, t.origin, job//5, bill, day, job, t.target, t.load, t.fare, t.due, first):
            hashes[when] = combine(hashes[when], x)
        totals[side].update(sent=1, cost=bill, revenue=credit, served=int(result == 0),
                            late=int(result == 1), beaten=int(result == 2))
    require(hashes == [int(order[-1]) for order in orders], "receipt fingerprint")
    if previous is not None:
        require(previous == check, "archived receipts")
    if expected:
        require(len(check) == int(expected["receipts"]), "trip count")
        for side, prefix in enumerate(("left_", "right_")):
            require(all(int(expected[prefix + k]) == v for k, v in totals[side].items()), "accounts")
    vans = [[(origin, 0)] * 3 for origin in current["depots"]]
    for turn, order in enumerate(orders):
        total = load = 0
        side = int(order[1])
        for van, job in enumerate(map(int, order[3:6])):
            if job == -1:
                continue
            key = side, van, job
            t = trips[key]
            day, bill, result = observed[key]
            position, ready = vans[side][van]
            require(position == t.origin and ready <= turn // 2, "vehicle at departure")
            vans[side][van] = t.target, day
            load += t.load
            total += bill
            ledger.append(dict(archive=name, network=current["network"], model=current["model"], turn=turn, side=side,
                               view=order[2], van=van, job=job, **forecasts[key], punctual=int(result != 1),
                               delay=day-t.earliest, paid=int(result == 0), tied=int(day == dates.get((job, 1-side)))))
        require(load <= 5 and (not history or total == int(history[turn]["bill"])), "loading limit or bill")
    return ledger


def audit(name, request, table, networks, header, expected=None, history=None, previous=None):
    signature, *lines = table.decode("ascii").splitlines()
    ctx, orders = archive.recorded(request, signature, expected, history)
    identity, geo = maps(networks)[ctx["network"]]
    require(identity == int(ctx["map_key"]), "map")
    distance = shortest(geo)
    costs = {(u, v): t for i, j, a, b in geo["links"] for u, v, t in ((i, j, a), (j, i, b))}
    _, fitted = read_predictor(TASK, header, sha256=ctx["model"], schema=SCHEMA, namespace="relay_fit")
    _, _, *profiles = request.decode("ascii").splitlines()[0].split()
    forecasts, trips = {}, {}
    records = iter(lines)
    for turn, order in enumerate(orders):
        line = next(records, "").split("\t")
        require(len(line) == 17 and line[:4] == ["V", *order[:3]], "missing or stale departure")
        actor = int(order[1])
        trained, entropy, digest, *weights = map(int, line[4:])
        require(trained in (0, 1) and trained == int(profiles[actor].split(",")[4]) and
                0 <= entropy <= 3322, "policy or entropy")
        h, draws = panel(int(order[2]), weights)
        require(h == digest, "scenario tape")
        for van, job in enumerate(map(int, order[3:6])):
            if job == -1:
                continue
            trip = next(records, "").split("\t")
            require(len(trip) == 16 and trip[0] == "T", "missing forecast")
            t = Trip(*map(int, trip[1:10]))
            t.check(turn, distance, costs)
            key = actor, van, job
            require((t.van, t.job) == (van, job) and key not in trips, "order mismatch")
            rival = None
            if turn % 2:
                for k in range(3):
                    other = trips.get((1-actor, k, job))
                    if other is not None:
                        require(rival is None and (other.target, other.due, other.load, other.fare) ==
                                (t.target, t.due, t.load, t.fare), "competing terms")
                        rival = other
            trips[key] = t
            forecasts[key] = forecast(t, rival, turn % 2, draws, weights, entropy, fitted if trained else None, trip[10:])
    return settle(name, orders, forecasts, trips, records, dict(ctx, depots=geo["depots"]), history, expected, previous)


def negatives(exe, networks, request, data, header):
    def reject(case, model=header):
        try:
            audit("demo", request, case, networks, model)
        except ValueError:
            return
        raise ValueError("invalid forecast accepted")

    lines = data.splitlines()
    for kind, col in (("V", 3), ("V", 4), ("V", 6), ("V", 7), ("T", 1), ("T", 3), ("T", 7), ("T", 8),
                      ("T", 9), ("T", 10), ("T", 11), ("T", 12), ("T", 13), ("T", 14), ("T", 15),
                      ("R", 3), ("R", 8), ("R", 10), ("R", 11)):
        amended = lines.copy()
        pos = next(i for i, line in enumerate(lines) if line.startswith((kind + "\t").encode()))
        fields = amended[pos].split(b"\t")
        fields[col] = b"0" if fields[col] != b"0" else b"1"
        amended[pos] = b"\t".join(fields)
        reject(b"\n".join(amended))
    reject(data, header + b" ")
    reject(b"\n".join(lines[:-1]))
    reject(data + lines[-1] + b"\n")
    for wrong in (request[:-2], request + b"x", request.replace(b"canal ", b"ridge ", 1)):
        archive.run(exe, networks, wrong, negative=True, scenarios=True)


def trace(args, name, exe, networks, request):
    if args.inspect:
        return archive.normalized(args.inspect / (name + ".tsv"))
    data = archive.run(exe, networks, request, scenarios=True)
    if args.output:
        (args.output / (name + ".tsv")).write_bytes(data)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, nargs="?")
    parser.add_argument("--kit", type=Path, help="saved demo and 18 model pairs")
    parser.add_argument("--refit", type=Path, help="binary with the replacement predictor")
    parser.add_argument("--output", type=Path, help="new directory for tables")
    parser.add_argument("--inspect", type=Path, help="audit existing tables only")
    args = parser.parse_args()
    if args.inspect:
        require(not (args.output or args.exe or args.refit), "inspection is read-only")
    else:
        require(args.exe and bool(args.kit) == bool(args.refit), "expected program, optionally --kit and --refit")
    if args.output:
        args.output.mkdir(parents=True, exist_ok=False)
    records = []
    if args.kit:
        for directory, meta, history, request, alt, networks in archive.paired_archives(args.kit):
            path = args.kit / ("refit/new.hpp" if alt else "examples/dispatch/dispatch_model.hpp")
            name = directory.name
            data = trace(args, name, args.refit if alt else args.exe, networks, request)
            past = archive.normalized(directory / "receipts.tsv").decode("ascii").splitlines()
            records.extend(audit(name, request, data, networks, path.read_bytes(), meta, history,
                                 list(archive.rows(past, list(RECEIPTS)))))
    else:
        networks = HERE / "networks.txt"
        request = archive.normalized(HERE / "priority.relay")
        require(archive.sha(request) == archive.FIXTURE, "fixture changed")
        header = (HERE / "dispatch_model.hpp").read_bytes()
        data = trace(args, "demo", args.exe, networks, request)
        records = audit("demo", request, data, networks, header)
        if not args.inspect:
            negatives(args.exe, networks, request, data, header)
    require(records, "empty ledger")
    ledger = io.StringIO()
    out = csv.DictWriter(ledger, fieldnames=list(records[0]), delimiter="\t", lineterminator="\n")
    out.writeheader()
    out.writerows(records)
    body = ledger.getvalue().encode("ascii")
    if args.output:
        (args.output / "ledger.tsv").write_bytes(body)
    if args.inspect:
        require(archive.normalized(args.inspect / "ledger.tsv") == body, "ledger changed")
    report = {"all": scores(records), "ledger": archive.sha(body)}
    for k in ("trained", "second", "contest"):
        report[k] = scores([r for r in records if r[k]])
    for model in sorted({r["model"] for r in records}):
        report[model] = scores([r for r in records if r["model"] == model])
    print(json.dumps(report, sort_keys=True))


if __name__ == "__main__":
    main()
