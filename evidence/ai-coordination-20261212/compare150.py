"""Root-score projections on archived 96-node common panels. Never runs the solver."""
from collections import Counter, defaultdict
from fractions import Fraction as Q
import hashlib
import json
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
repo = Path(sys.argv[1]) if __name__ == "__main__" else here.parents[1]
sys.path[:0] = [str(here), str(repo / "tools"), str(repo / "examples/dispatch")]
from strategy_lab.continuation import Objective, WorldSet, Estimate, compare, conditional_values
from strategy_lab.commitments import Posting, reconcile
from run145 import load, table, check_control
from audit145 import check_arm
from state147 import read

if not __debug__:
    raise RuntimeError("enable assertions")


def decode(raw):
    fields = iter(tuple(int(x) for x in s.split(",")[:-1]) for s in raw.split("|")[:-1])
    lead, count, special = next(fields)
    orders = []
    for _ in range(count):
        *row, na, nd = next(fields)
        assert len(row) == 10
        actors = tuple(next(fields)[0] for _ in range(na))
        departures = tuple(next(fields) for _ in range(nd))
        orders.append((tuple(row), actors, departures))
    surge = next(fields) if special else ()
    assert not list(fields)
    return lead, tuple(orders), surge


def layers(plan):
    lead, orders, surge = plan
    return (lead, tuple(row[:2] for row, _, _ in orders),
            tuple(row[2] for row, _, _ in orders),
            tuple(assigned for _, assigned, _ in orders), plan)


def without(plan, uid):
    lead, orders, surge = plan
    return lead, tuple((row, tuple(i for i in actors if i != uid),
                        tuple(item for item in departures if item[0] != uid))
                       for row, actors, departures in orders), surge


def roles(plan):
    return {uid: (row[0], row[1], row[2]) for row, actors, _ in plan[1] for uid in actors}


def read_roots(active, src):
    roots = defaultdict(dict)
    current = None
    for t, k, *a in table(src):
        x = active[k]
        if t == "T":
            assert current is None and k not in roots
            assert a == [x.brief[6], x.brief[5], x.summary[1], x.brief[13], str(x.prefix)]
            current = k
        elif t == "F":
            assert current == k and a == ["1"]
            current = None
        else:
            assert t == "C" and current == k
            i, risk, info, contract = a
            i = int(i)
            c = x.candidates[i]
            assert i not in roots[k] and c[3] == "1"
            assert hashlib.sha256(contract.encode()).hexdigest() == c[18]
            adj = Objective(Q(risk), int(info) - int(c[13]))
            roots[k][i] = (adj, decode(contract))
    assert current is None and active.keys() == roots.keys()
    assert all(set(roots[k]) == {int(c[1]) for c in x.candidates if c[3] == "1"} for k, x in active.items())
    return roots


def compare_pool(values, paths, winner, counts):
    scores = conditional_values((key, paths[key], v) for key, v in values.items())
    assert winner in scores[()].witnesses
    counts["common_panels"] += 1
    counts["shared_best"] += len(scores[()].witnesses) > 1
    for key, estimate in values.items():
        if key == winner:
            continue
        path = paths[key]
        assert key in scores[path].witnesses and len(scores[path].witnesses) == 1
        diff = compare(estimate, values[winner])
        counts["vs_winner"] += 1
        counts["ties"] += diff.total == 0
        counts["reweighted_tail"] += diff.tail_change < 0
        counts["frozen_wrong_sign"] += diff.fixed_mass * (values[winner].raw - estimate.raw) < 0
        counts["adjusted_reversal"] += (values[winner].raw - estimate.raw) * diff.total < 0
        counts["plan_charge"] += diff.adjustment != 0
        counts["different_weight"] += diff.preference != 0
        changes = []
        for i in range(len(path)):
            gap = scores[path[:i]].score - scores[path[:i+1]].score
            assert gap >= 0
            changes.append(gap)
            counts["gap_" + str(i)] += gap > 0
        assert sum(changes) == diff.total
        counts["several_levels"] += sum(bool(d) for d in changes) > 1


def ew4(b, q, src):
    _, ref = check_control(b)
    active = {k: x for k, x in load(b, "96", list(ref), ref, 96, 0).items() if x.candidates}
    check_arm(active)
    roots = read_roots(active, src)
    handoffs, gates = read(q, b)
    counts, examples, bylevel = Counter(), [], Counter()
    records = {}
    for k, x in active.items():
        group = handoffs[k]
        winner = int(x.summary[6])
        assert group["N"][0].choice == winner
        setup = roots[k]
        counts["legal"] += len(setup)
        counts["within_pool_weight_changes"] += len({o.weight for o, _ in setup.values()}) > 1
        staged = x.summary[3] == "staged_shared_panel_ply4"
        counts["tree"] += not staged
        values, paths = {}, {}
        for i, (obj, plan) in setup.items():
            c = x.candidates[i]
            n = int(c[21])
            if not n:
                counts["no_support"] += 1
                assert c[18] not in x.eligible
                continue
            phase = {"3": 4, "2": 3, "1": 0}[c[8]] if staged else 2
            values_i = [(int(t[3]), int(t[8])) for t in x.events
                        if t[0] == "E" and int(t[1]) == phase and int(t[2]) == i and int(t[9])][:n]
            assert len(values_i) == n
            if staged and phase:
                valid = {int(g[2]) for g in x.events if g[0] == "P" and int(g[1]) == phase and g[4] == "1"}
                assert valid == {u for u, _ in values_i} == set(range(n))
            scope = WorldSet((k, x.brief[1]), (x.summary[1], x.brief[6]),
                             (phase, x.summary[3], x.brief[4]), tuple(u for u, _ in values_i))
            est = Estimate.evaluate(scope, obj, values_i, recorded=int(c[14]))
            assert (int(est.mean), int(est.tail)) == tuple(map(int, c[11:13]))
            counts["scores"] += 1
            if c[18] not in x.eligible or not staged:
                continue
            assert phase == 4
            values[i] = est
            paths[i] = layers(plan)
        if not staged:
            continue
        assert len(values) == len(x.eligible)
        compare_pool(values, paths, winner, counts)
        variable = set()
        for i in values:
            for j in values:
                if j <= i:
                    continue
                a, bplan = setup[i][1], setup[j][1]
                delta = compare(values[i], values[j])
                counts["pairs"] += 1
                aa, bb = roles(a), roles(bplan)
                diff = [u for u in set(aa) | set(bb) if aa.get(u) != bb.get(u)]
                counts["redistribution"] += bool(diff)
                counts["one_changed_role"] += len(diff) == 1
                if len(diff) == 1 and without(a, diff[0]) == without(bplan, diff[0]):
                    counts["only_one_assignment"] += 1
                    bylevel["exact_tie"] += delta.total == 0
                    bylevel["changed_score"] += delta.total != 0
                    if len(examples) < 8:
                        examples.append([k, i, j, diff[0], delta.total, winner])
                variable.update(diff)
        counts["redistribution_cases"] += bool(variable)
        counts["variable_actors"] += len(variable)
        # Fixing one assignment lets every other unspecified choice change.
        for uid in variable:
            conditioned = conditional_values((i, (roles(setup[i][1]).get(uid),), est)
                                             for i, est in values.items())
            for h, ev in conditioned.items():
                if h and h[0] != roles(setup[winner][1]).get(uid):
                    counts["alternate_roles"] += 1
                    counts["alternate_tied"] += ev.score == conditioned[()].score
        if k == "cycle2step405":
            records[k] = {str(i): [list(v.values), v.score, roles(setup[i][1]).get(191)]
                          for i, v in values.items()}
            for i in (1, 4, 5):
                series = [int(t[8]) for t in x.events if t[0] == "E" and t[1] == "3" and int(t[2]) == i]
                assert len(series) == 1
                records["stage3_" + str(i)] = [series, Estimate.evaluate(
                    WorldSet(k, x.summary[1], 3, (0,)), setup[i][0], [(0, series[0])]).score]
    return dict(counts=counts, assignments=bylevel, examples=examples, case=records, money=accounts(handoffs))


def relay(folder):
    import csv
    import adapter
    (raw,) = csv.DictReader((folder / "results.tsv").read_text().splitlines(), delimiter="\t")
    summary = {k: v if k in ("source", "model", "rules", "network", "left", "right") else int(v)
               for k, v in raw.items()}
    logs, ledger = adapter.inspect(folder, summary)
    counts = Counter()
    accounts = [[], []]
    loads = Counter()
    trips = defaultdict(list)
    for idx, (a, d) in enumerate(zip(logs["actions"], ledger, strict=True)):
        side = int(a["side"])
        def group(key):
            return [r for r in logs[key] if int(r["turn"]) == idx]
        roots = group("roots")
        weight = Q(int(summary[("left", "right")[side]].split(",")[0]), 100)
        if a["mode"] == "staged_shared_panel_ply4":
            values, paths = {}, {}
            n = int(a["draws"])
            panel = WorldSet(d.case, (side, a["view"]), (a["mode"], weight), tuple(range(n)))
            for r in roots:
                if r["stage"] != "3":
                    continue
                slot = r["offer"]
                orders = tuple(map(int, r["loads"].split(",")))
                rows = [(int(z["draw"]), int(z["value"])) for z in group("charges")
                        if z["phase"] == "4" and z["offer"] == slot and int(z["draw"]) < n]
                values[slot] = Estimate.evaluate(panel, Objective(weight), rows, recorded=int(r["total"]))
                paths[slot] = (sum(i != -1 for i in orders), tuple(sorted(orders)), orders)
            assert len(values) == d.finalists
            compare_pool(values, paths, a["winner"], counts)
        else:
            counts["unpaired"] += 1
        for van, job in enumerate(map(int, a["loads"].split(","))):
            if job < 0:
                continue
            account = (side, van)
            # The pickup decision and departure belong to this turn. The
            # capacity is occupied until the authority records completion.
            for kind in ("hold", "depart"):
                trips[account].append(Posting(idx, (kind, idx), account, kind, 1, job))
        cost = int(a["bill"])
        if cost:
            accounts[side].append(Posting(idx, ("bill", idx), side, "pay", cost))
        for j, receipt in enumerate(group("receipts")):
            amount, actor = int(receipt["revenue"]), int(receipt["side"])
            account = (actor, int(receipt["van"]))
            job = int(receipt["job"])
            trips[account].append(Posting(idx, ("returned", idx, j), account, "return", 1, job))
            loads["returns"] += 1
            if amount:
                accounts[actor].append(Posting(idx, ("receipt", idx, j), actor, "credit", amount))
        if idx % 2 and idx < 15:
            for who in range(2):
                accounts[who].append(Posting(idx, ("cash", idx), who, "credit", 6))
        for who in range(2):
            balance = reconcile(who, 43, accounts[who])
            assert balance.free == int(a[f"cash{who}_after"])
            loads["reconciliations"] += 1
            if idx == 15:
                loads[f"side{who}"] = balance.free
        occupied = sum(reconcile(key, 1, trail).in_transit for key, trail in trips.items())
        loads["max_in_transit"] = max(loads["max_in_transit"], occupied)
        counts["decisions"] += 1
        counts["nodes"] += sum(d.spent)
    assert occupied == 0 and all(reconcile(k, 1, v).free == 1 for k, v in trips.items())
    return dict(counts=counts, accounts=loads)


def accounts(groups):
    c = Counter()
    for k, g in groups.items():
        a, b = g["B"]
        rest = {}
        for name in ("gold", "ind"):
            account = (k, g["N"][0].seat, name)
            # These are opening and closing snapshots, not debit events.
            for record in (a, b):
                holds = [Posting(record.tick, ("hold", x.sector), account, "hold", getattr(x, name), x.sector)
                         for x in g["L"] if x.tick == record.tick and getattr(x, name)]
                requests = [Posting(record.tick, ("request", d.sector), account, "request", getattr(d, name))
                            for d in g["D"] if getattr(d, name)] if record == a else []
                bill = reconcile(account, getattr(record, name), requests + holds)
                assert bill.held == (record.claimed if name == "gold" else record.production)
                c["balance_checks"] += 1
            # National cost. Sector postings are not additional national expenditure.
            posted = [Posting(x.tick, x.tick, account, "pay", getattr(x, name))
                      for x in g["A"] if getattr(x, name)]
            bill = reconcile(account, getattr(a, name), posted)
            c[name + "_charged"] += bill.spent
            rest[name] = bill.stock - getattr(b, name)
        c["unassigned_changes"] += any(rest.values())
        c["noncommand_gold"] += rest["gold"]
        c["noncommand_industry"] += rest["ind"]
        c["actions"] += len(g["A"])
        c["credits_or_costs"] += sum(bool(r.gold or r.ind) for r in g["A"])
    return c


if __name__ == "__main__":
    base, turns, snapshot, dispatch, dest = map(Path, sys.argv[2:])
    info = dict(orders=ew4(base, turns, snapshot / "roots.tsv"), relay=relay(dispatch))
    with dest.open("x", encoding="utf-8", newline="\n") as f:
        json.dump(info, f, indent=2, sort_keys=True)
        f.write("\n")
