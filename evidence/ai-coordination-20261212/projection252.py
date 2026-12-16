"""Recombine the 244 archives. No decisions, new root or transition calls."""
from collections import Counter, defaultdict
from dataclasses import replace
from fractions import Fraction as Q
from itertools import product
import json
from pathlib import Path
import runpy
import sys

if not __debug__:
    raise RuntimeError("Checks required")
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.contingent import Choice, Column, Problem, Preference, Trace
from strategy_lab.channels import Demand, Delivery, audit, common_optimum, minimum_signals
from strategy_lab.continuation import Objective, WorldSet

archive, ownership = map(Path, sys.argv[1:3])
sectors, positions = {}, {}
for line in ownership.read_text(encoding="utf8").splitlines():
    k, unit, seat, tile, sector, authorized, revision = line.split()
    assert authorized == "1" and int(tile) >= 0 and (k, unit) not in sectors
    sectors[k, unit] = sector
    positions[k, unit] = tile
rules = ("pre", "named", "order", "local", "shared")
tally = Counter()
root_runs = []
overall = []


def own_delta(msg, zone):
    return tuple(s for s in msg.split(";") if s and s.split(",")[0] == zone)


def local_message(directives, key, actor, msg, rule):
    sector = sectors[key, actor]
    if rule == "pre":
        return ()
    named = tuple((s, typ, dest, issue, review, ids.index(actor))
                  for s, typ, dest, issue, review, *ids in directives if actor in ids)
    if rule == "named":
        return named
    scoped = tuple(d for d in directives if d[0] == sector)
    report = (msg if rule == "shared" else own_delta(msg, sector) if rule == "local" else ())
    return named, scoped, report


def identify(key, root, rows, full, d):
    # Keep nominal post-reaction alternatives only. Withdrawal requires
    # a different timing experiment. Preserve coverage failures explicitly.
    paid = []
    for draw, signal, menu, value, *_ in rows:
        ptr, = [t[2] for t in d["e"][key]["B"] if t[0] == "4" and t[1] == root and t[3] == str(draw)]
        j = 0
        if len(menu) != 1:
            j, = [int(t[2]) for t in d["ex"][key]["X"]
                  if t[:2] == [ptr, str(draw)] and t[3] == "0"]
        action = tuple(menu)[j]
        assert full[draw][2][action] == value
        paid.append(action)
        for a in menu:
            if a[0] != "hold":
                assert positions[key, a[1]] == a[2]
    return paid


def bindings(actors, draw, selected):
    # Every output program explicitly says "pass" to all other controlled
    # units, including those with no option in this particular draw.
    return tuple(Choice(actor, draw, selected if selected[0] != "hold" and selected[1] == actor else "pass")
                 for actor in actors)


def reduce_one(key, root, rows, full, actors, d):
    used = identify(key, root, rows, full, d)
    early = sum(a[0] == "depth_fallback" for a in used)
    directives = tuple(tuple(r[1:]) for r in d["after"][key]["D"] if r[0] == root)
    pay = [p[3] for p in rows]
    risk = rows[0][4]
    score = d["objective"](pay, risk)
    assert tuple(int(d["after"][key]["R"][int(root)][j]) for j in (10, 11, 13)) == score
    w = Q(risk[0]).limit_denominator(10000)
    assert abs(float(w)-risk[0]) < 1e-12
    preference = Preference(w, Q(1, 4), Objective(w, min(risk[2], risk[3])-risk[1]))
    scope = WorldSet(key, "same-turn", "244", tuple(range(len(rows))))
    x, y = [], []
    demands = []
    individual = []
    signatures = defaultdict(list)
    for draw, signal, menu, value, *_ in rows:
        action = used[draw]
        choices, seen, unknown = [], [], []
        for a in menu:
            if a[0] == "depth_fallback":
                continue
            commands = bindings(actors, draw, a)
            acquired = a == action
            choices.append(Trace(commands, full[draw][2][a]))
            if acquired:
                seen.append(Trace(commands, value))
                if actors:
                    for c in commands:
                        demands.append(Demand(("known", signal), c.actor, "before", c.action))
            else:
                unknown.append(menu[a])
                assert menu[a] >= full[draw][2][a]
        for actor in actors:
            for rule in rules:
                signatures[rule].append(Delivery(actor, draw, local_message(directives, key, actor, signal, rule)))
        assert choices
        x.append(Column(draw, 1, tuple(seen), not unknown, max(unknown, default=None)))
        y.append(Column(draw, 1, tuple(choices), True))
        individual.append(max(c.total for c in choices))
    # Verify integer rounding against the original floating point expression
    # on every payoff combination, including held-out alternative responses.
    touched = set()
    for values in product(*(set(t.total for t in c.traces) for c in y)):
        m, t, actual = d["objective"](values, risk)
        if (m,t) not in touched:
            touched.add((m,t))
            assert actual == preference.score(values, [1]*len(values))
            tally["rounding checks"] += 1
    assert score[2] == preference.score(pay, [1]*len(rows))
    null = d["objective"]([out[2][("hold",)] for out in full], risk)[2]
    sizes, stats = {}, {}
    for support, cols in (("paid", x), ("priced", y)):
        p = Problem(scope, root, tuple(cols), (), preference)
        cache = {}
        for rule in rules:
            channel = tuple(signatures[rule])
            # Reuse equal observation partitions within one root. Restore
            # their distinct message labels for cross-root compatibility.
            names = {}
            eq = tuple(names.setdefault((z.actor, z.received), len(names)) for z in channel)
            if eq not in cache:
                item = audit(p, channel, max_joins=250000)
                cache[eq] = item
                tally["joins"] += item.comparison.joins
                tally["arithmetic"] += item.comparison.evaluations
                tally["solutions"] += 1
            out = replace(cache[eq], channel=channel)
            v = out.comparison.restricted
            if support == "priced":
                assert v.complete and v.lower >= null
            other = sizes.get(("paid", rule))
            if other and support == "priced":
                lo, hi = other
                assert (lo is None or lo <= v.lower) and (hi is None or hi >= v.lower)
            sizes[support, rule] = v.lower, v.upper
            stats[support, rule] = out
    oracle = d["objective"](individual, risk)[2]
    exact = [sizes["priced",k][0] for k in rules]
    assert null <= exact[0] == exact[1] == exact[2] <= exact[3] <= exact[4] <= oracle
    assert exact[0] == d["price"](full, d["modes"]["blind"])[0]
    assert exact[-1] == d["price"](full, d["modes"]["delta"])[0]
    if early:
        alphabet = "precondition"
    elif demands:
        output = minimum_signals(tuple(demands), max_trials=10000)
        alphabet = str(output.lower) if output.status=="optimal" else output.status
        tally["symbol arithmetic"] += output.comparisons + output.trials
        # An addressable single signal suffices exactly when joint orders
        # coincide on every draw. Never count the sampled world as a message.
        assert (alphabet == "1") == (sizes["paid","pre"][0] is not None)
        assert (alphabet != "impossible") == (sizes["paid","shared"][0] is not None)
    else:
        alphabet = "1"
    now = [stats["paid", rule].comparison.restricted for rule in ("pre","local","shared")]
    result = dict(official=score[2], winner=d["record"][key]["choice"] == root,
                  rows=len(rows), early=early, null=null, pre=exact[0], local=exact[3], shared=exact[4],
                  oracle=oracle, alphabet=alphabet,
                  receipt=[[v.lower,v.upper,v.status] for v in now])
    return result, stats


for tag, more in (("initial", "prices"), ("next", "next")):
    sys.argv = ["audit244.py", str(archive), tag, more]
    raw = runpy.run_path(str(here/"audit244.py"))
    group = defaultdict(list)
    for key, root, rows, all_prices in raw["enriched"]():
        group[key].append((root, rows, all_prices))
    for key, pool in group.items():
        t = raw["record"][key]
        assert int(t["nodes"]) <= 96 and t["prompts"] == "-"
        actors = sorted({a[1] for _, rows, _ in pool for p in rows for a in p[2]
                         if a[0] not in ("hold", "depth_fallback")})
        items, tables = [], []
        for root, rows, full in pool:
            item, table = reduce_one(key, root, rows, full, actors, raw)
            items.append(item)
            tables.append(table)
        assert sum(u["winner"] for u in items) == 1
        assert max(u["official"] for u in items) == next(u["official"] for u in items if u["winner"])
        report = {}
        for rule in rules:
            result = common_optimum(tuple(t["priced",rule] for t in tables), max_attempts=250000)
            report[rule] = result.status
            tally["common attempts"] += result.attempts
        # Value preservation is weaker than exact imitation. A different
        # optimal decoder can reproduce the value without the selected action.
        assert [rule for rule in rules if report[rule]=="unknown"] == []
        for a, b in zip(rules, rules[1:4]):
            if a not in ("pre","named"):
                continue
            if report[a] == "witness":
                assert report[b] == "witness"
        overall.append(dict(tag=tag, roots=items, actors=len(actors), programs=report, nodes=int(t["nodes"])))
print(json.dumps(dict(counters=tally, groups=overall), separators=(",",":")))
