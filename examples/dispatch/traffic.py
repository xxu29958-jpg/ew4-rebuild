"""Check the two-time smoothing output using integer weights and public trip records."""
from collections import Counter, defaultdict
from itertools import product
from math import isfinite, lcm

from adapter import geography, require
from strategy_lab import replay
from transit import RECEIPTS

STOPS = 10


def permille(numerators, denominator):
    # The forward filter works in double precision. Exactly halfway cases
    # can land on either side in log space. Only admit the adjacent integers,
    # with the entire residue assigned to the first rounded mode.
    options = []
    for n in numerators:
        q, r = divmod(1000 * n, denominator)
        options.append((q, q + 1) if 2 * r == denominator else (q + int(2 * r > denominator),))
    for raw in product(*options):
        values = list(raw)
        values[raw.index(max(raw))] += 1000 - sum(raw)
        yield values


def check_traffic(roads, previous, mask, found, bulletin, recovered, stored, today, yesterday):
    require(0 <= mask < (1 << STOPS) and (found == -1 or 0 <= found < STOPS and mask & (1 << found)),
            "inconsistent survey")
    require(bulletin in (0, 1) and recovered in (0, 1), "unknown bulletin or reset")
    require(len(stored) == len(today) == len(yesterday) == STOPS and sum(stored) == 1000, "belief shape")
    require(all(0 <= x <= 1000 for x in stored), "invalid recorded mass")
    signal = [0] * STOPS
    for j in range(STOPS):
        if found >= 0:
            signal[j] = int(j == found)
        elif not mask & (1 << j):
            signal[j] = 4 if (j < STOPS // 2) == bool(bulletin) else 1
    # Multiply the entire joint law by 2 * lcm(all out-degrees).
    past = [0] * STOPS
    current = [0] * STOPS
    if previous is not None:
        scale = lcm(*(len(r) for r in roads))
        for i, outbound in enumerate(roads):
            for j in [i, *outbound]:
                v = previous[i] * signal[j] * (scale if j == i else scale // len(outbound))
                past[i] += v
                current[j] += v
    require(bool(recovered) == (previous is not None and not sum(current)), "wrong traffic recovery")
    if not sum(current):
        current = signal
    total = sum(current)
    require(total > 0, "no consistent location")
    for exact, actual in ((current, today), (past, yesterday)):
        for n, x in zip(exact, actual, strict=True):
            require(isfinite(x) and 0 <= x <= 1. + 1e-12 and abs(n / total - x) < 1e-12 and
                    bool(n) == bool(x), "wrong support or posterior")
    require(stored in permille(current, total), "wrong rounded traffic belief")
    return Counter(observations=1, traffic_seen=int(found >= 0), traffic_unseen=int(found < 0),
                   traffic_recovered=recovered, origin_inferred=int(bool(sum(past))),
                   multiple_origins=int(sum(bool(n) for n in past) > 1),
                   traffic_ties=int(any((n * 1000 % total) * 2 == total for n in current)))


def traffic_totals(section, actions, folder, networks, network):
    geo = geography(network, networks)
    roads = [[] for _ in range(STOPS)]
    for i, j, _, _ in geo["links"]:
        require(0 <= i < STOPS and 0 <= j < STOPS and i != j and j not in roads[i], "invalid road")
        roads[i].append(j)
        roads[j].append(i)
    require(all(roads), "isolated stop")
    rows = section.decode("ascii").splitlines()
    require(len(rows) == len(actions), "missing traffic records")
    previous = [None, None]
    vans = [[i] * 3 for i in geo["depots"]]
    pickups = {}
    arrivals = defaultdict(list)
    for record in replay.read_tsv(folder / "receipts.tsv", schema=RECEIPTS, allow_empty=True):
        arrivals[int(record["turn"])].append(record)
    jobs = defaultdict(list)
    for job in replay.read_tsv(folder / "jobs.tsv"):
        jobs[int(job["turn"])].append(job)
    require(set(jobs) == set(range(len(actions))), "missing daily orders")
    totals = Counter()
    for turn, (text, action) in enumerate(zip(rows, actions, strict=True)):
        tick, who, key, inspected, seen, news, reset, weights, after, before = text.split("\t")
        require((tick, who, key) == (action["turn"], action["side"], action["view"]) and int(tick) == turn,
                "unmatched traffic record")
        side = int(who)
        require(side in (0, 1), "unknown company")
        mask = 0
        for pos in [geo["depots"][side], *vans[side]]:
            if pos is not None:
                for j in [pos, *roads[pos]]:
                    mask |= 1 << j
        require(int(inspected) == mask, "unavailable sensor")
        stored = list(map(int, weights.split(",")))
        totals.update(check_traffic(roads, previous[side], mask, int(seen), int(news), int(reset),
                                    stored, list(map(float, after.split(","))), list(map(float, before.split(",")))))
        previous[side] = stored
        destinations = {int(r["id"]): int(r["destination"]) for r in jobs[turn]}
        require(len(jobs[turn]) == len(destinations) == 5, "order count")
        for job in jobs[turn]:
            dest = int(job["destination"])
            require(0 <= dest < STOPS and stored[dest] == int(job["local_jam_permille"]), "changed job observation")
            totals["job_observations"] += 1
        for van, job in enumerate(map(int, action["loads"].split(","))):
            if job < 0:
                continue
            require(job in destinations and van < 3 and vans[side][van] is not None, "duplicate dispatch")
            pickups[side, van] = (job, vans[side][van], destinations[job])
            vans[side][van] = None
        for r in arrivals.pop(turn, []):
            s, v = int(r["side"]), int(r["van"])
            dest = int(r["to"])
            require(pickups.pop((s, v), None) == (int(r["job"]), int(r["from"]), dest), "unmatched arrival")
            vans[s][v] = dest
    require(not pickups and not arrivals, "unfinished traffic trace")
    return totals
