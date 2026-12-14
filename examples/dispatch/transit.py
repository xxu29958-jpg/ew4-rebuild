"""Cross-check public commitments and receipts. No commands or simulation."""
from collections import Counter, defaultdict
import math
from pathlib import Path

from ledger import fields, require

NETWORKS = Path(__file__).resolve().with_name("networks.txt")
RECEIPTS = tuple("turn side van day from to job start due fare cost outcome revenue".split())
ROUTES = tuple("turn side van job index x y".split())
N = 10


def maps(networks):
    words = iter(networks.read_text(encoding="utf8").split())
    result = {}
    try:
        for symbol in words:
            name = next(words)
            require(symbol == "network" and name not in result and 0 < len(name) < 32 and
                    set(name) <= set("abcdefghijklmnopqrstuvwxyz_"), "invalid network")
            a, b, count = [int(next(words)) for _ in range(3)]
            require(0 <= a < N and 0 <= b < N and a != b and 9 <= count <= 45, "invalid depots or links")
            xy = [int(next(words)) for _ in range(2 * N)]
            require(all(0 <= x < 1000 for x in xy), "invalid station")
            links = [[int(next(words)) for _ in range(4)] for _ in range(count)]
            seen = set()
            for i, j, x, y in links:
                require(0 <= i < N and 0 <= j < N and i != j and 1 <= x <= 5 and 1 <= y <= 5
                        and (min(i, j), max(i, j)) not in seen, "invalid link")
                seen.add((min(i, j), max(i, j)))
            # Match the public layout key from the native network reader.
            data = ["roads.v1", name, a, b, *xy, *(v for edge in links for v in edge)]
            key = 14695981039346656037
            for byte in " ".join(map(str, data)).encode("ascii"):
                key = ((key ^ byte) * 1099511628211) % 2**64
            result[name] = key, dict(points=list(zip(xy[::2], xy[1::2])), links=links, depots=[a, b])
    except StopIteration as exc:
        raise ValueError("incomplete network") from exc
    require(result, "no networks")
    return result


def geography(network, networks=NETWORKS):
    layouts = maps(networks)
    require(network in layouts, "unknown network")
    return layouts[network][1]


def shortest(geo):
    # Independent all-pairs distances for offline reconciliation.
    d = [[0 if u == v else math.inf for v in range(N)] for u in range(N)]
    for i, j, x, y in geo["links"]:
        d[i][j], d[j][i] = x, y
    for k in range(N):
        for u in range(N):
            for v in range(N):
                d[u][v] = min(d[u][v], d[u][k] + d[k][v])
    require(all(math.isfinite(x) for row in d for x in row), "disconnected network")
    return d


def reconcile(logs, summary, networks):
    """Check each company, booking, occupied vehicle, race, payment and route endpoint."""
    layouts = maps(networks)
    name = summary["network"]
    require(name in layouts and layouts[name][0] == summary["map_key"], "wrong network")
    geo = layouts[name][1]
    distance = shortest(geo)
    terms, journeys, races, shapes = {}, {}, defaultdict(list), defaultdict(list)
    for item in logs["jobs"]:
        turn, job, to, load, due, fare = fields(item, "turn id destination load due fare")
        require(job // 5 == turn // 2 and 0 <= to < N and 1 <= load <= 3 and
                turn // 2 < due <= turn // 2 + 4 and fare > 0 and (turn, job) not in terms, "bad offer")
        terms[turn, job] = to, load, due, fare
    for turn in range(0, 16, 2):
        for job in range(5 * (turn // 2), 5 * (turn // 2 + 1)):
            require((turn, job) in terms and terms[turn, job] == terms.get((turn + 1, job)), "changed public job")
    for r in logs["routes"]:
        key = fields(r, "turn side van job")
        xy = float(r["x"]), float(r["y"])
        require(int(r["index"]) == len(shapes[key]) and all(map(math.isfinite, xy)), "route samples")
        shapes[key].append(xy)
    previous = None
    for event in logs["receipts"]:
        turn, side, van, day, job = fields(event, "turn side van day job")
        order = (day, side, van)
        key = (side, van, job)
        require(1 <= day <= summary["day"] and turn == min(15, 2 * day - 1) and
                (previous is None or previous < order) and key not in journeys, "settlement order")
        previous = order
        journeys[key] = event
        races[job].append((day, side != summary["first"], side))
    require(max(8, previous[0] if previous else 0) == summary["day"], "wrong last day")

    accounts = [Counter(), Counter()]
    vans = [[(depot, 0)] * 3 for depot in geo["depots"]]
    for a in logs["actions"]:
        turn, start, side = fields(a, "turn day side")
        picked = list(map(int, a["loads"].split(",")))
        active = [x for x in picked if x >= 0]
        require(len(picked) == 3 and min(picked) >= -1 and len(set(active)) == len(active), "invalid van assignment")
        bill = weight = 0
        for van, job in enumerate(picked):
            if job == -1:
                continue
            key = side, van, job
            require(key in journeys and (turn, job) in terms, "unmatched commitment")
            event = journeys.pop(key)
            to, load, due, fare = terms[turn, job]
            origin, ready = vans[side][van]
            require(ready <= start and load <= van + 1, "occupied or overloaded van")
            require((origin, to, start, due, fare) == fields(event, "from to start due fare"), "wrong departure")
            path = shapes.pop((turn, *key), None)
            require(path and path[0] == geo["points"][origin] and path[-1] == geo["points"][to], "wrong route")
            day, cost, outcome, income = fields(event, "day cost outcome revenue")
            minutes = distance[origin][to]
            earliest = start + max(1, (minutes + 3) // 4)
            require(earliest <= day <= earliest + 3 and earliest <= due, "impossible arrival")
            require(cost == 2 + load + minutes, "wrong item charge")
            winner = min(races[job])[2]
            expected = 1 if day > due else 0 if winner == side else 2
            require(outcome == expected and income == (fare if expected == 0 else 0), "settlement or tie mismatch")
            weight += load
            bill += cost
            vans[side][van] = (to, day)
            account = accounts[side]
            account[("served", "late", "beaten")[outcome]] += 1
            account.update(sent=1, cost=cost, revenue=income)
        require(weight <= 5 and bill == int(a["bill"]), "loading limit or invoice mismatch")
    require(not journeys and not shapes, "unmatched delivery")
    for side, prefix in enumerate(("left_", "right_")):
        for field in ("sent", "served", "late", "beaten", "cost", "revenue"):
            require(accounts[side][field] == summary[prefix + field], "inconsistent company totals")
