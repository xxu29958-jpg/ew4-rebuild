"""Check the frozen Relay league and reconstruct every issued forecast.

Run --select on development output only, then --held on fresh keys with
its selected opponent IDs. The hard opponents minimize signed margin
against each candidate, retaining both roles within the same starting
cluster. No results feed back into a decision or the deployed weights.
"""
from collections import Counter, defaultdict
import csv
from hashlib import sha256
from fractions import Fraction as Q
from functools import lru_cache
import json
from pathlib import Path
import sys
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from fit import SCHEMA, TASK, FEATURES, prepare, fingerprint  # noqa: E402
from strategy_lab.deployment import binary32, read_predictor  # noqa: E402
from strategy_lab.monitoring import (  # noqa: E402
    Interval, compare, envelope, fresh, regressions, reliability, share,
)

ANCHORS = range(4)
CHALLENGES = range(4, 12)
ROLES = {0: Q(1, 2), 1: Q(1, 2)}
ALPHA = Q(1, 20)
# Three comparisons against at most eight rivals, with eight criteria,
# eight reliability tables and three sequential diagnostics. Share one
# family across these claims, with half reserved for future fresh rounds.
DELTA = share(ALPHA, 1, 256)
MASK = (0, Q(1, 4), Q(1, 2), Q(3, 4), 1)
# At most 24 deliveries at fare <=37. No borrowing and 43+7*6 cash.
PROFIT = Interval(-85, 888)
MARGIN = Interval(-973, 973)
SCALE = Interval(0, 24)
METRICS = {"margin": MARGIN, "profit": PROFIT, "peer": PROFIT, "paid": Interval(0, 973),
           "served": SCALE, "late": SCALE, "beaten": SCALE, "liquid": Interval(0, 43)}


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def archive():
    path = HERE.parents[1]/"evidence"/"ai-coordination-20261212"/"relay90-selection.json"
    data = path.read_bytes().replace(b"\r\n", b"\n")
    require(sha256(data).hexdigest() == "de5f47817bcfd5dcc84b0acb73f0b4e63c5a977ebbc2a1c0a534872c2f2a0008",
            "selection history")
    obj = json.loads(data)
    require(sha256((HERE/"networks.txt").read_bytes().replace(b"\r\n", b"\n")).hexdigest()
            == obj["plan"]["build"]["network"], "network history")
    result = obj["selection"]
    early = [result["selected"][k] for k in ("fixed", "trained", "archive", "cma")]
    rivals = [r["policy"] for r in result["evaluations"]["archive"][1:9]]
    return obj["plan"]["build"]["model"], early+rivals


class Trip(NamedTuple):
    job: int
    turn: int
    busy: int
    p: float
    fixed: float
    y: int
    result: int


class End(NamedTuple):
    profit: int
    revenue: int
    paid: int
    sent: int
    served: int
    late: int
    beaten: int
    cash: int
    liquid: int
    contested: int
    steps: int
    cost: int
    peak: int
    estimates: int
    quotes: int
    menu: int


class Game(NamedTuple):
    key: int
    network: int
    first: int
    identity: int
    left: int
    right: int
    ends: list
    trips: list
    moves: list


def legal_profiles(rivals):
    return {(i, j) for c in ANCHORS for r in rivals for i, j in ((c, r), (r, c))}


def parse(path, rivals, held):
    model, policies = archive()
    train, exported = read_predictor(TASK, (HERE/"dispatch_model.hpp").read_bytes(),
                                     sha256=model, schema=SCHEMA, namespace="relay_fit")

    parts = prepare((HERE/"events.tsv").read_bytes())
    require(train == fingerprint([SCHEMA, FEATURES, parts["train"], parts["tune"]]), "training identity")

    @lru_cache(maxsize=65536)
    def expected(x):
        r = exported.predict(x)
        a, b = r["deadline"], r["delay"]
        return (a.mean, b.mean, b.total_std, a.epistemic_std,
                binary32((.35, .7, .9, 1.)[x[0]]), binary32(1/3))

    valid = legal_profiles(rivals)
    starts, games, work = {}, {}, Counter()
    diff = 0.
    with path.open(encoding="utf8") as f:
        rows = csv.reader(f, delimiter="\t")
        require(next(rows) == ["H", model, train, "96", "4", "8"], "incompatible predictor")
        for i, v in enumerate(policies):
            require(next(rows) == ["A", str(i), ",".join(map(str, v))], "changed policy")
        episode, complete = 0, True
        for tag, num, *fields in rows:
            num = int(num)
            if tag == "S":
                require(complete and episode+1 == num, "episode order")
                episode, complete = num, False
                key, network, i, j, first, identity = map(int, fields)
                token = key, i, j
                root = network, first, identity
                require(starts.setdefault(key, root) == root and token not in games and
                        (i, j) in valid and first in ROLES and network in range(4), "instance mismatch")
                game = Game(key, network, first, identity, i, j, [], [[], []], [])
                pending, issued, done = {}, set(), set()
                bills = [Counter(), Counter()]
                choices = {}
                continue
            require(not complete and episode == num and (held or tag == "E"), "episode reference")
            if tag == "D":
                t, seat, view, code, cost, count, cash, fee, sent, predictions, builds, reuse = map(int, fields)
                require(t == len(game.moves) and t < 16 and seat == first ^ (t % 2) and
                        1 <= cost <= 96 and 1 <= count <= 9 and 0 <= fee <= cash and
                        0 <= sent <= 3 and min(builds, reuse, predictions) >= 0, "decision")
                game.moves.append((view, code))
                choices[t] = (code, fee, sent)
                bills[seat].update(steps=1, nodes=cost, estimates=predictions, paid=fee, sent=sent, menu=count)
                work.update(preparations=builds, reuses=reuse)
            elif tag == "P":
                seat, t, job, van, busy = map(int, fields[:5])
                x = tuple(map(int, fields[5:11]))
                outputs = tuple(map(float, fields[11:17]))
                fee, fare, due = map(int, fields[17:])
                k = seat, job
                require(t == len(game.moves)-1 and seat == first ^ (t % 2) and job//5 == t//2 and
                        k not in issued and (t, van) not in done and van in range(3) and
                        busy == int((1-seat, job) in issued), "departure")
                require(0 <= x[0] <= 3 and x[0] == due-t//2-max(1, (x[1]+3)//4) and
                        fee == 2+x[2]+x[1] and 1 <= x[2] <= van+1 and 0 < fare <= 37, "features")
                errors = [abs(a-b) for a, b in zip(outputs, expected(x), strict=True)]
                require(all(e < 2e-6 for e in errors), "deployment drift")
                diff = max(diff, max(errors))
                issued.add(k)
                done.add((t, van))
                pending[k] = t, van, busy, due, fare, fee, outputs[0], outputs[4]
                code, paid, count = choices[t]
                choices[t] = (code-(job+1)*41**(2-van), paid-fee, count-1)
                bills[seat]["contested"] += busy
                work["forecasts"] += 1
            elif tag == "R":
                seat, t, job, vehicle, start, day, lead, result, cost, income = map(int, fields)
                u, van, busy, due, fare, fee, p, base = pending.pop((seat, job))
                require(t == len(game.moves)-1 and t % 2 and t >= u and van == vehicle and start == u//2 and
                        day > start and (t == 15 or day == t//2+1) and lead in (0, 1) and fee == cost, "timing")
                y = int(day <= due)
                require(result == (1 if not y else 0 if lead else 2) and income == (0 if result else fare), "credit")
                game.trips[seat].append(Trip(job, u, busy, p, base, y, result))
                bills[seat]["income"] += income
            else:
                seat, *values = map(int, fields)
                e = End(*values)
                require(tag == "E" and seat == len(game.ends) and e.sent == e.served+e.late+e.beaten and
                        e.profit == e.revenue-e.paid == e.cash-85 and e.steps == e.quotes == 8 and
                        0 <= e.liquid <= 43 and 0 < e.peak <= 96 and e.steps <= e.cost <= 8*e.peak and
                        (policies[(i, j)[seat]][4] or e.estimates == 0), "closing")
                if held:
                    b = bills[seat]
                    counts = Counter(z.result for z in game.trips[seat])
                    require(len(game.moves) == 16 and not pending and all(a == (0, 0, 0) for a in choices.values())
                            and [counts[v] for v in range(3)] == [e.served, e.late, e.beaten] and
                            (e.steps, e.cost, e.estimates, e.paid, e.sent, e.menu, e.contested, e.revenue)
                            == tuple(b[u] for u in ("steps", "nodes", "estimates", "paid", "sent", "menu",
                                                    "contested", "income")), "receipt totals")
                game.ends.append(e)
                work.update(commands=e.steps, nodes=e.cost, predictions=e.estimates, quotes=e.quotes,
                            offers=e.menu, sent=e.sent, served=e.served, late=e.late, beaten=e.beaten)
                work["peak"] = max(e.peak, work["peak"])
                if seat == 1:
                    complete = True
                    games[token] = game
    require(complete and starts and set(starts) == set(range(len(starts))) and
            len(games) == len(valid)*len(starts) and len(set(x[2] for x in starts.values())) == len(starts),
            "incomplete or repeated start")
    work.update(groups=len(starts), games=len(games))
    work["max_prediction_error"] = diff if held else None
    work["networks"] = [sum(i[0] == k for i in starts.values()) for k in range(4)]
    return games, work


def at(games, key, role, policy, rival):
    return games[(key, policy, rival) if role == 0 else (key, rival, policy)]


def results(game, role):
    a, b = game.ends[role], game.ends[1-role]
    return dict(margin=a.profit-b.profit, profit=a.profit, peer=b.profit, served=a.served,
                paid=a.paid, beaten=a.beaten, late=a.late, liquid=a.liquid)


def selection(games, n):
    panel = [[sum(results(at(games, key, role, policy, j), role)["margin"]
                  for key in range(n) for role in ROLES) for j in CHALLENGES] for policy in ANCHORS]
    stress = [row.index(min(row))+4 for row in panel]
    best = max((2, 3), key=lambda i: min(panel[i]))
    return dict(totals=panel, stress=stress, challenger=best, preferred=max((1, best), key=lambda i: min(panel[i])))


def interval(x):
    return [float(x.low), float(x.high)]


def comparison(games, n, rivals, policy, anchor):
    groups = tuple(range(n))
    lines, bands = [], []
    signs = Counter()
    for j in rivals:
        values = defaultdict(list)
        end = [Counter(), Counter()]
        common = Counter()
        for key in groups:
            for role in ROLES:
                pair = [at(games, key, role, t, j) for t in (policy, anchor)]
                a, b = [results(q, role) for q in pair]
                for metric in METRICS:
                    values[metric].append((key, role, a[metric], b[metric]))
                for i, side in enumerate(pair):
                    end[i].update(results(side, role))
                signs[key] += (a["margin"] > b["margin"])-(a["margin"] < b["margin"])
                for move, (first, second) in enumerate(zip(pair[0].moves, pair[1].moves, strict=True)):
                    require(first[0] == second[0], "mismatched pre-fork observation")
                    if first[1] == second[1]:
                        continue
                    require(pair[0].first ^ (move % 2) == role, "rival changed before intervention")
                    common.update(forks=1, first_index=move, second_half=int(move >= 8))
                    break
                else:
                    require(pair[0].ends[role].profit == pair[1].ends[role].profit and
                            pair[0].ends[1-role].profit == pair[1].ends[1-role].profit, "identical history")
                common.update(up=int(a["margin"] > b["margin"]), down=int(a["margin"] < b["margin"]),
                              gain=int(a["profit"] > b["profit"]), loss=int(a["profit"] < b["profit"]))
        tests = {m: compare(groups, ROLES, v, METRICS[m], DELTA) for m, v in values.items()}
        require(all(t.paired == 1 and t.change.empirical.low == t.change.empirical.high for t in tests.values()),
                "missing outcomes")
        lines.append(dict(rival=j, changes=common, totals=end,
                          simultaneous={m: interval(x.change.population) for m, x in tests.items()}))
        bands.append(tests["margin"].change)
    support = Interval(-1946, 1946)
    def bound(stats, shift):
        return interval(envelope(stats, [Interval(0, 1)]*len(rivals), [shift]*len(rivals), support).change)
    loss = [(k, Q(-signs[k], 2*len(rivals))) for k in groups]
    drift = regressions(groups, loss, Q(1, 2), DELTA)
    return dict(policy=policy, anchor=anchor, per_rival=lines,
                observed=bound([s.empirical for s in bands], 0),
                fixed=bound([s.population for s in bands], 0),
                unknown=bound([s.population for s in bands], None),
                signed_pairs_alarm=drift.first, alarm_peak=float(drift.peak))


def calibration(games, n, rivals, policy):
    rows = [[], []]
    exposure = Q(1, 2*24*len(rivals))
    for k in range(n):
        for role in ROLES:
            for j in rivals:
                for trip in at(games, k, role, policy, j).trips[role]:
                    for sample, p in zip(rows, (trip.p, trip.fixed)):
                        sample.append((k, (role, j, trip.job), exposure, Q(p), trip.y))
    tables = []
    for data in rows:
        parts = reliability(range(n), data, MASK, DELTA)
        seen = sum(b.exposure for b in parts)
        require(seen > 0 and sum(b.labeled for b in parts) == seen, "missing labels")
        # Display the issued-trip ratio, not the denominator of fixed
        # initial-group comparisons; it changes across deployment arms.
        brier = sum(b.exposure*b.brier.empirical.low for b in parts)/seen
        ece = sum(b.exposure*b.signed_error.empirical.absolute().low for b in parts)/seen
        tables.append(dict(issued=len(data), on_time=sum(row[-1] for row in data),
                           brier=float(brier), ece=float(ece), bins=[
            dict(exposed=q.at_risk, trips=int(q.exposure/exposure),
                 p=None if q.prediction is None else float(q.prediction),
                 observed=interval(q.outcome.empirical), gap=interval(q.signed_error.population),
                 brier=interval(q.brier.population)) for q in parts]))
    return tables


def evaluation(games, n, chosen):
    rivals = sorted(set(ANCHORS) | set(chosen["stress"]))
    comparisons = [comparison(games, n, rivals, i, j) for i, j in ((1, 0), (2, 1), (3, 1))]
    calibrated = [calibration(games, n, rivals, i) for i in ANCHORS]

    # Operational response is a strategy switch selected before evaluation.
    # Each term is played against its own implementation in a fresh copy.
    def margin(i, j):
        return sum(results(at(games, k, role, i, j), role)["margin"] for k in range(n) for role in ROLES)

    changes = []
    for i, j in ((1, 0), (2, 1), (3, 1)):
        ri, rj = chosen["stress"][i], chosen["stress"][j]
        a, b, c = margin(j, rj), margin(i, rj), margin(i, ri)
        changes.append(dict(policy=i, anchor=j, against_old=rj, against_new=ri,
                            static=b-a, response=c-b, net=c-a))
    return dict(rivals=rivals, comparisons=comparisons, response=changes, calibration=calibrated)


def inspect(path, lock=None):
    if lock is None:
        games, work = parse(path, CHALLENGES, False)
        starts = sorted({g.identity for g in games.values()})
        return dict(work=work, selection=selection(games, work["groups"]), starts=starts)
    chosen = lock["selection"]
    rivals = sorted(set(ANCHORS) | set(chosen["stress"]))
    games, work = parse(path, rivals, True)
    fresh(lock["starts"], sorted({game.identity for game in games.values()}))
    return dict(work=work, **evaluation(games, work["groups"], chosen))


if __name__ == "__main__":
    mode, source, *rest = sys.argv[1:]
    if mode == "--check" and not rest:
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as folder:
            p = Path(folder)/"trial.tsv"
            with p.open("xb") as destination:
                subprocess.run([source, HERE/"networks.txt"], check=True, stdout=destination)
            games, w = parse(p, (0, 1, 4), True)
            require(w["groups"] == 3 and w["games"] == 60 and w["forecasts"] == w["sent"], "local league")
            calibration(games, 3, (0, 1, 4), 1)
            comparison(games, 3, (0, 1, 4), 1, 0)
        print("Relay league and accounting checked")
        raise SystemExit(0)
    require((mode == "--select" and not rest) or (mode == "--held" and len(rest) == 1),
            "use --select development.tsv or --held external.tsv lock.json")
    lock = json.loads(Path(rest[0]).read_text(encoding="utf8")) if rest else None
    print(json.dumps(inspect(Path(source), lock), sort_keys=True, indent=2))
