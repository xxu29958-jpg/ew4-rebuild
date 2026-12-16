"""Audit transactions, first differing commands and service from existing resume-world logs."""
import csv
import hashlib
import json
from collections import Counter, defaultdict
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("assertions required")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def table(folder, key):
    with (folder/(key+".tsv")).open(encoding="utf8") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def run(folder):
    s = folder.with_suffix(".stdout")
    costs = json.loads(folder.with_suffix(".stdout.bill").read_text())
    changes = json.loads(folder.with_suffix(".done").read_text())
    assert costs["code"] == 0 and costs["sha"] == sha(s)
    assert all(sha(folder/name) == value for name, value in changes.items())
    work = Counter(steps=json.loads(s.read_text())["steps"], peak=costs["peak"])
    actions = table(folder, "commands")
    exchange = table(folder, "exchanges")
    work.update(commands=len(actions), exchanges=len(exchange))
    lineage = {int(l["unit_identity"]): l for l in table(folder, "unit-lineage")}
    metrics = table(folder, "theater-metrics")
    rounds = table(folder, "rounds")
    first, last = int(rounds[0]["round"]), int(rounds[-1]["round"])
    info, = table(folder, "experiment")
    assert int(info["seat"]) == int(rounds[0]["focal_seat"])
    assert info["player_policy"] == info["enemy_policy"] == "enhanced"
    work.update(elapsed=sum(int(t["elapsed_ms"]) for t in table(folder, "timing")))
    members = defaultdict(Counter)
    opening, closing = {}, {}
    for t in rounds:
        seat = int(t["seat"])
        if int(t["round"]) == first:
            opening[seat] = t
        if int(t["round"]) == last:
            closing[seat] = t
    assert opening.keys() == closing.keys() and last > first
    for t in metrics:
        members[int(t["seat"])]["isolation"] += int(t["isolated_units"])
    for seat in opening:
        for k in ("gold", "industry", "food", "strength", "units", "kills", "cities", "tiles"):
            members[seat][k] = int(closing[seat][k])-int(opening[seat][k])
    by_step = {int(t["step"]): t for t in actions}
    assert len(by_step) == len(actions)
    for t in actions:
        s_ = members[int(t["seat"])]
        s_["repairs"] += t["kind"] in ("repair","17")
        s_["reforms"] += t["kind"] in ("reform","15")
    received = defaultdict(list)
    pairs = Counter()
    for t in exchange:
        i, j = int(t["seat"]), int(t["defender"])
        for name, seat, amount in (("actor", i, "actor_loss"), ("victim", j, "victim_loss")):
            members[seat]["hp_lost"] += int(t[amount])
            received[int(t[name])].append((int(t["step"]), int(t["round"]), seat, name, int(t[amount])))
            if {i, j} == {0, 1}:
                pairs[opening[seat]["country"]] += int(t[amount])
        pairs["exchanges"] += {i, j} == {0, 1}
    debits = {}
    cohorts = defaultdict(list)
    meters = {}
    log = folder.with_suffix(".stdout.stderr")
    assert log.stat().st_size == costs["stderr"]
    attempts, purchases = {}, {}
    with log.open(encoding="utf8") as f:
        for row in csv.reader(f, delimiter="\t"):
            if row[0] == "O":
                _, at, country, name, number = row
                target = attempts if name == "replacement_attempt" else purchases
                assert name in ("replacement_attempt","replacement_pass") and int(at) not in target
                target[int(at)] = int(country), int(number)
                continue
            if row[0] == "W":
                work[row[2]] += int(row[4])
                continue
            if row[0] == "N":
                _, at, actor, kind, val = row
                if kind == "meter_bits":
                    assert int(val) == 3 and (at, actor) not in meters
                    meters[at, actor] = None
                else:
                    assert kind == "meter_nodes" and meters[at, actor] is None and 0 <= int(val) <= 96
                    meters[at, actor] = int(val)
                continue
            assert row[0] == "D"
            (at, date, actor, advisor, delegated, trade, hire, tile, card, sector, cash, left,
             material, end, stock, food, domestic, use, new, forecast, uid, pressure) = map(int, row[1:])
            assert at in by_step and at not in debits and int(by_step[at]["seat"]) == actor
            assert int(by_step[at]["round"]) == date
            debits[at] = row
            current = members[actor]
            if trade:
                current.update(trades=1, paid=cash-left, grain=food-stock)
                continue
            if not hire:
                current["other"] += 1
                continue
            assert uid and uid in lineage
            entry = lineage[uid]
            if int(entry["army_type"]) >= 18:
                current["fort"] += 1
                continue
            assert int(entry["country"]) == actor
            served = bool(int(entry["battles_fought"]) or int(entry["cities_captured"]))
            extra = new-domestic > forecast
            history = received[uid]
            assert all(x[0] > at for x in history)
            cohorts[date, actor].append((at, tile, sector, uid, extra, served))
            current.update(hires=1, served=int(served), expense=cash-left, factory=material-end, upkeep=new-use,
                           above=int(extra), above_served=int(extra and served),
                           stock_closed=int(stock+domestic<new), active=int(any(x[3]=="actor" for x in history)),
                           engaged=int(bool(history)), capture=int(entry["cities_captured"])>0,
                           on_defense=int(any(x[3]=="victim" for x in history)), advised=advisor, delegated=delegated)
    entries = []
    for t, (country, destination) in purchases.items():
        assert attempts[t][0] == country
        got = [at for at in (t, t+1) if at in debits and int(debits[at][3]) == country and
               int(debits[at][8]) == destination and int(debits[at][7])]
        if not got:
            entries.append(["proposal", t, country, destination])
            continue
        at, = got
        data = list(map(int, debits[at][1:]))
        assert data[21] == 0 and data[16] < data[17] and data[5] == 0
        assert data[18] <= min(data[14] + data[16], 9999)
        uid = data[20]
        assert (int(lineage[uid]["army_type"]) >= 14) == bool(attempts[t][1])
        games = received[uid]
        paid = data[10] - data[11]
        entries.append([at, data[1], country, destination, data[8], data[9], uid, paid,
                        data[18]-data[17], data[18]-data[16]-data[19], data[3], data[4],
                        int(lineage[uid]["battles_fought"]), int(lineage[uid]["cities_captured"]),
                        games[0][1]-data[1] if games else None,
                        sum(h[3]=="actor" for h in games),sum(h[3]=="victim" for h in games),
                        sum(h[4] for h in games),data[10],data[11],data[14]])
    assert all(v is not None for v in meters.values())
    work.update(reviews=len(meters), nodes=sum(meters.values()))
    total = Counter()
    for v in members.values():
        total.update(v)
    repeats = Counter()
    for (date, actor), events in cohorts.items():
        beyond = [e for e in events if e[4]]
        d = len(beyond)
        if d:
            repeats.update(turns=1, repeated=d>1, subsequent=d-1, served=sum(e[5] for e in beyond[1:]))
            repeats["maximum"] = max(repeats["maximum"], d)
    return dict(summary=dict(first=first, last=last, seat=int(info["seat"]), total=total, work=work, attempts=len(attempts), new=entries,
                             repeated=repeats, direct=pairs, great=[members[k] for k in [0,1,2]],
                             initial=changes.get("initial.ew4save"), final=changes["final.ew4save"],
                             commands=changes["commands.tsv"], log=sha(log)),
                debits=debits, actions=actions, cohorts=cohorts, info=info)


def difference(before, after):
    def action(row):
        return [int(row["step"]), int(row["round"]), int(row["seat"]), row["kind"],
                *[int(row[i]) for i in ["source","target","card","offer","delegated"]]]
    assert before["info"] == after["info"]
    for i, (l, r) in enumerate(zip(before["actions"], after["actions"])):
        if action(l)[1:] != action(r)[1:]:
            return [i, action(l), action(r), after["debits"].get(int(r["step"]), [])]
    return [min(len(before["actions"]),len(after["actions"]))]

def collect(pairs):
    report = []
    for folders in pairs:
        arms = {kind:run(folder) for kind,folder in folders.items()}
        base = arms["base"]
        assert len({(q["summary"]["seat"], q["summary"]["first"]) for q in arms.values()}) == 1
        case = {}
        for name, variant in arms.items():
            out = variant["summary"]
            if name != "base":
                out["first_change"] = difference(base,variant)
            case[name] = out
        report.append(case)
    return report


def previous(here):
    old = here.parent/"liquid236"
    spec = json.loads((here/"world.json").read_text())
    assert len(spec["inputs"]) == 11
    items=[]
    for c in spec["inputs"]:
        case = {arm:old/"lives"/(c["k"]+"-"+arm) for arm in ("base","admit")}
        case["regular"] = here/"lives"/(c["k"]+"-regular")
        items.append(case)
    return collect(items)

def current(here,subset=None):
    spec=json.loads((here/"world.json").read_text())
    pairs=[]
    for case in spec["inputs"]:
        label=case["k"]
        if subset is not None and label not in subset:continue
        pairs.append({t:here/"lives"/(label+"-"+t) for t in ("original","pass")})
    for p in pairs:p["base"]=p.pop("original")
    return collect(pairs)

def opening(folder, day):
    board = {}
    for t in table(folder, "rounds"):
        if int(t["round"]) == day:
            board.setdefault(int(t["seat"]), t)
    assert len(board) == 32
    return board


def common(folder, day):
    info, = table(folder, "experiment")
    board = opening(folder, day)
    seats = [Counter() for _ in board]
    for actor, t in board.items():
        for k in ("gold", "food", "strength", "units", "kills", "cities", "tiles"):
            seats[actor][k] = int(t[k])
    direct = Counter()
    for t in table(folder, "exchanges"):
        if int(t["round"]) >= day:
            continue
        i, j = int(t["seat"]), int(t["defender"])
        for seat, a in ((i,"actor_loss"),(j,"victim_loss")):
            seats[seat]["lost"] += int(t[a])
            if {i,j} == {0,1}:
                direct[board[seat]["country"]] += int(t[a])
        direct["exchanges"] += {i,j} == {0,1}
    return dict(great=seats[:3], player=seats[int(info["seat"])], direct=direct)


def first(here, label, report):
    folder = here/"lives"/(label+"-original")
    n, left, right, debit = report["pass"]["first_change"]
    new = report["pass"]["new"][0]
    assert new[:4] == right[:3]+[right[4]] and int(debit[7]) == 1
    turns = table(folder, "country-turns")
    step, = [int(t["next_step"]) for t in turns if int(t["round"]) == new[1] and int(t["country"]) == new[2]]
    assert step+1 == new[0] < left[0] and left[2] != new[2]


def follow(folder, purchases, until):
    lineage = {int(t["unit_identity"]): t for t in table(folder, "unit-lineage")}
    events = defaultdict(list)
    for t in table(folder, "exchanges"):
        for k in ("actor","victim"):
            events[int(t[k])].append((int(t["round"]), k))
    total = Counter()
    for e in purchases:
        uid, country = e[6], e[2]
        before = bool(e[12] or e[13])
        total.update(bought=1, paid=e[7], before=before)
        total["british"] += country == 1
        if uid not in lineage:
            assert not events[uid]
            total.update(missing=1, served=before, fought=bool(e[12]), captured=bool(e[13]))
            continue
        row = lineage[uid]
        assert int(row["country"]) == country
        count, cities = int(row["battles_fought"]), int(row["cities_captured"])
        assert count >= e[12] and cities >= e[13]
        heard = [k for d,k in events[uid] if d < until]
        total.update(served=bool(count or cities), fought=bool(count), captured=bool(cities),
                     late_hits=len(heard), late_units=bool(heard), late_new=not before and bool(heard),
                     late_actor="actor" in heard, late_victim="victim" in heard,
                     late_british=bool(heard) and country == 1)
    return total


def later(here, initial):
    spec = json.loads((here/"world.json").read_text())["inputs"]
    previous_cases = {c["k"]:pair for c,pair in zip(spec,initial,strict=True)}
    for c in spec:
        pair = previous_cases[c["k"]]
        assert pair["base"]["initial"] == pair["pass"]["initial"] == c["digest"]
        first(here,c["k"],pair)
    root = here/"further"
    records = json.loads((root/"spec.json").read_text())["records"]
    out = []
    for i in range(0,len(records),2):
        (c,one), (d,two) = records[i:i+2]
        label = c["k"]
        assert one == "original" and two == "pass" and d["k"] == label
        former = previous_cases.get(label)
        paths = {"base":root/(label+"-original"), "pass":root/(label+"-pass")}
        runs = {k:run(p) for k,p in paths.items()}
        arms = {k:v["summary"] for k,v in runs.items()}
        assert c["digest"] == arms["base"]["initial"] and d["digest"] == arms["pass"]["initial"]
        assert runs["base"]["info"] == runs["pass"]["info"]
        day = min(q["last"] for q in arms.values())
        for kind,p in paths.items():
            status = json.loads(p.with_suffix(".stdout").read_text())
            q = arms[kind]
            q["common"] = common(p,day)
            q["outcome"] = status["player_won"]
            assert q["last"] == status["round"] and q["seat"] == c["seat"]
            if former:
                assert q["initial"] == former[kind]["final"]
                assert q["first"] == former[kind]["last"]
        if former:
            trace = follow(paths["pass"], former["pass"]["new"], day)
        else:
            assert c["digest"] == d["digest"]
            arms["pass"]["first_change"] = difference(runs["base"],runs["pass"])
            trace = None
        out.append(dict(**arms, until=day, follow=trace))
    return out

def aggregate(cases, kind):
    arms = [p[kind] for p in cases]
    orders = [e for q in arms for e in q["new"]]
    assert all(e[0] != "proposal" for e in orders)
    def tot(tag, actor=None):
        acc = Counter()
        for q in arms:
            acc.update(q[tag] if actor is None else q[tag][actor])
        return acc
    work = tot("work")
    for key in ("replacement_pass","replacement_attempt"):
        work.pop(key,None)
    work["peak"] = max(q["work"]["peak"] for q in arms)
    repeats = tot("repeated")
    repeats["maximum"] = max(q["repeated"].get("maximum",0) for q in arms)
    note = dict(attempts=sum(q["attempts"] for q in arms), placed=len(orders),
                count=sum(bool(e[12] or e[13]) for e in orders), above=sum(e[9]>0 for e in orders),
                excess=sum(e[9]>12 for e in orders), max_same=max((max(Counter((e[1],e[2]) for e in q["new"]).values(),default=0) for q in arms),default=0))
    for name, i in zip(("paid","extra","advised","delegated","battles","captures","actor","victim","lost"),
                       (7,8,10,11,12,13,15,16,17),strict=True):
        note[name] = sum(e[i] for e in orders)
    return dict(logs=len(arms),work=work,repeats=repeats,total=tot("total"),
                france=tot("great",0),britain=tot("great",1),direct=tot("direct"),added=note)


def matched(group):
    result = {}
    for kind in ("base","pass"):
        totals = {"player":Counter(),"direct":Counter()}
        for case in group:
            for k in totals:
                totals[k].update(case[kind]["common"][k])
        totals["early_loss"] = sum(t[kind]["outcome"] is False for t in group)
        result[kind] = totals
    result["full_rounds"] = sum(o["until"]-o["base"]["first"] for o in group)
    return result


def publish(older, near, future):
    assert len(near) == len(future) == len(older) == 11
    chains = [c for c in future if c["follow"] is not None]
    separate = [c for c in future if c["follow"] is None]
    trace = Counter()
    for c in chains:
        trace.update(c["follow"])
    assert all(len({arm["initial"] for arm in pair.values()}) == 1 for pair in older+near)
    return dict(older={k:aggregate(older,k) for k in ("base","admit","regular")},
                near={k:aggregate(near,k) for k in ("base","pass")},
                future={k:aggregate(future,k) for k in ("base","pass")},
                linked=matched(chains), fresh=matched(separate), followed=trace)


if __name__ == "__main__":
    path = Path(sys.argv[1])
    initial = current(path)
    public = publish(previous(path),initial,later(path,initial))
    assert public == json.loads(Path(__file__).with_name("ordinary245.json").read_text("utf8"))
    print("245 receipts agree")
