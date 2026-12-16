"""Audit a private first-tick study. Run with the root directory (including cuts) and a checkout."""
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
from math import isqrt
import csv
import json
import sys

if not __debug__:
    raise RuntimeError("assertions are required")

root, repo = map(Path, sys.argv[1:3])
sys.path.insert(0, str(repo / "tools"))
from strategy_lab.competition import Decision, Entry
from strategy_lab.batches import Batch, Charge, ledger, integer_risk
from strategy_lab.visits import Visit, ledger as visit_ledger


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def rows(name):
    with (root / name).open(encoding="utf8") as f:
        yield from csv.reader(f, delimiter="\t")


def load(tag):
    name = tag + ".tsv"
    bill = json.loads((root / (name + ".bill")).read_text())
    assert bill["code"] == 0 and bill["sha"] == digest(root / name)
    data = {}
    stream = rows(name)
    head = next(stream)
    for v in rows(tag + ".events"):
        op = v[0]
        if op == "I":
            line = next(stream)
            k = v[1]
            assert line[0] == k and k not in data and len(line) == len(head)
            c = data[k] = dict(zip(head, line))
            c.update(meta=v, events=[], proposals=[], orders=[], graph=[])
        elif op == "T":
            assert "trace" not in c
            c["trace"] = v
        elif op in ("P", "V", "E"):
            c["events"].append(v)
        elif op == "R":
            c["proposals"].append(v)
        elif op == "D":
            c["orders"].append(v)
        elif op == "G":
            assert not c["graph"] and len(v) == 9
            c["graph"] = list(map(int, v[1:]))
        else:
            raise AssertionError(op)
    assert next(stream, None) is None
    return data


def witness(tag, table, repaired):
    result = {}
    for prefix in ("proof", "leaves", "checked"):
        label = prefix + "-" + tag
        if not (root / (label + ".tsv")).exists():
            continue
        alt = load(label)
        observed = Counter()
        orders = {}
        for v in rows(label + ".tsv.stderr"):
            if v[0] == "BEGIN":
                key = v[1]
                assert key in alt and key not in orders
                orders[key] = defaultdict(list)
            elif v[0] == "AUDIT":
                observed[key] += 1
            elif v[0] == "ORDER":
                split = v.index("-")
                i, *fields = map(int, v[1:split])
                sector, mission, target, priority, money, industry, _, _, _, _, protected, gold, parts, leader, merit, *units = fields
                order = (fields, v[split+1:])
                if not protected:
                    points = min(28, max(0, min(gold, money)) // 6 + max(0, min(parts, industry)) // 2)
                    div = 2 if priority >= 60 or units else 4
                    bonus = (abs(merit) // div) * (1 if merit >= 0 else -1) if leader >= 0 else 0
                    order = (sector, mission, target, units, points, bonus)
                orders[key][i].append(order)
            else:
                assert v[0] == "peak"
        assert set(orders) == set(alt)
        for k, rec in alt.items():
            old = table[k]
            for field in old:
                if field not in ("graph", "events", "ns", "export_ns"):
                    assert old[field] == rec[field], (k, field, label)
            assert len(old["events"]) == len(rec["events"])
            delta = 0
            for a, b in zip(old["events"], rec["events"]):
                if a == b:
                    continue
                assert prefix == "checked" and a[:2] == ["E", "4"] and a[:-1] == b[:-1] and a[-1] == "0"
                assert int(b[-1]) > 0
                delta += int(b[-1])
            if prefix == "checked":
                assert delta == repaired[k]
                old["events"] = rec["events"]
            w = result.setdefault(k, {})
            if "basis" in w:
                assert w["basis"] == orders[k]
            w["basis"] = orders[k]
            w[prefix] = observed[k]
    assert {k: repaired[k] for k, v in result.items() if "checked" in v} == repaired
    return result


def validate(k, c, proof, public):
    t, i, pool = c["trace"], c["meta"], c["proposals"]
    cost = int(c["nodes"])
    assert int(t[2]) == cost == sum(int(r[5]) for r in pool) == sum(map(int, t[9:12]))
    assert c["input"] == cases[k]["digest"] and c["choice"] == t[6]
    assert len(pool) == int(c["candidates"]) and len(c["graph"]) == 8
    assert c["applied"] == ("-1" if c["command"] == "-" else "1")
    if not cost:
        assert k == "0-6_0" and t[-1] == "no_active_ai_theater"
        return
    budget, variant, calls, runs, prefix, panel, screen, probe = map(int, i[2:10])
    assert calls == runs == 1
    route = 96 if variant >= 2 else budget
    width = 96 if variant == 3 else budget
    legal = {int(r[1]): r for r in pool if r[3] == "1"}
    assert len(legal) == len({r[18] for r in legal.values()})
    assert all(r[20] and r[5] == "0" for r in pool if r[3] == "0")
    bonus = [j for j in legal if legal[j][4] == "1"]
    assert bonus == ([] if probe < 0 else [probe])
    assert panel == screen == (len(legal) - len(bonus) > route // 13)
    d = Decision(c["input"], budget, tuple(map(int, t[9:12])), int(t[5]), int(t[4]), tuple(
        Entry(j, int(r[8]), int(r[6]), int(r[5]), j == int(t[6]), j == probe) for j, r in legal.items()))
    bills, groups, visits = [], [], []
    for v in c["events"]:
        if v[0] == "P":
            groups.append(Batch(*map(int, v[1:4]), bool(int(v[4]))))
        elif v[0] == "E":
            step = Charge(*map(int, v[1:9]), bool(int(v[9])), None if v[10] == "-1" else int(v[10]), *map(int, v[11:]))
            bills.append(step)
        else:
            j, draw, depth, cut, *other = map(int, v[1:])
            assert (step.root, step.draw) == (j, draw) and step.stage == 2 and len(other) == 11
            visits.append(Visit(j, draw, step.before, step.limit, step.after, step.value, step.complete,
                                depth, bool(cut), tuple(other[:3]), tuple(other[3:6]), tuple(other[6:9]),
                                step.composed_leaves, bool(other[-2]), other[-1], step.reused_steps))
    assert sum(v.composed_leaves for v in bills) == proof.get("leaves", 0)
    assert sum(v.reused_steps for v in bills) == proof.get("proof", 0) == proof.get("checked", proof.get("proof", 0))
    n = len(legal)
    seen = {q.root for q in bills[n:]}
    assert {v.root for v in bills[:n]} == set(legal)
    assert all(v.stage == 0 and v.before == j and v.after == j+1 and v.complete for j,v in enumerate(bills[:n]))
    if panel:
        assert not visits
        leaf = {(v.root, v.draw): v.composed_leaves for v in bills if v.composed_leaves}
        steps = {(v.stage, v.root, v.draw): v.reused_steps for v in bills if v.reused_steps}
        result = ledger(d, bills, groups, projections=proof.get("basis"), finish_started=True, terminal_counts=leaf,
                        response_counts=steps, extend_final_draws=True, resolves_at_limit=True)
        assert result.limit == width - (max(n, 9 + isqrt(width)//2) - n)
        values, eligible = result.values, result.eligible
        incomplete = result.incomplete_cost + result.unused_upgrade_cost
        draws = result.draws
    else:
        assert not groups and len(visits) == len(bills) - n
        visit_ledger(d, visits)
        values = defaultdict(list)
        for visit in visits:
            if visit.accepted:
                values[visit.root].append(visit.value)
        eligible = list(values)
        incomplete = sum(v.after-v.before for v in visits if not v.accepted)
        draws = (0, 0)
    assert d.winner.key in eligible and d.finalists == len(eligible)
    for j, rec in legal.items():
        sample = values.get(j, ())
        assert len(sample) == int(rec[21]), (k, j, rec[21], len(sample))
        if sample:
            assert integer_risk(sample) == tuple(map(int, rec[11:13]))
    rank = lambda j: (int(legal[j][14]), int(legal[j][10]))
    assert rank(d.winner.key) == max(map(rank, eligible))
    stats = Counter(n=1, charged=cost, stage1=d.spent[0], stage2=d.spent[1], stage3=d.spent[2],
                    tree=1-panel, panels=panel, common=draws[1], early=draws[0], incomplete=incomplete,
                    refusals=len(pool)-n, optional=len(bonus), won=int(d.winner.optional),
                    shared=sum(v.shared_from is not None for v in bills), terminals=proof.get("leaves", 0),
                    responses=proof.get("proof", 0), partial=sum(not v.complete for v in bills),
                    turns=int(c["applied"] == "1"), ns=int(c["ns"]))
    status = {}
    for e in d.entries:
        if e.optional:
            stats["extra"] += e.cost
            continue
        v = legal[e.key]
        live = e.stage >= 2
        advanced = e.key in eligible
        stats.update(ordinary=1, wide=int(e.key >= prefix), deep=int(live), final=int(advanced),
                     fourth=int(int(v[7]) >= 4), valid=int(v[21]) if live else 0,
                     untouched=int(e.key not in seen), first_only=int(not live))
        status[v[18]] = (int(e.key in seen), int(live), int(advanced), int(int(v[7]) >= 4),
                         int(v[21]) if live else 0)
    stats.update({"graph" + str(j): x for j, x in enumerate(c["graph"])})
    c.update(status=status, stats=stats, winner=legal[d.winner.key][18], route=(panel, screen, probe),
             pool=(prefix, [(r[1:5], r[18:21]) for r in pool], c["orders"]))
    if variant == 0 and budget == 96 and public:
        assert (int(t[6]), cost) == (cases[k]["chosen"], cases[k]["cost"])


cases = json.loads((root / "decisions.json").read_text())
omissions = json.loads((root / "omitted.json").read_text())
raw = {}
for tag in ("base", "x", "f", "g", "n", "minus", "zero"):
    subset = raw[tag] = load(tag)
    receipts = witness(tag, subset, omissions.get(tag, {}))
    for key, row in subset.items():
        validate(key, row, receipts.get(key, {}), tag == "base")

base = {k: v for k, v in raw["base"].items() if int(v["nodes"])}
assert len(cases) == len(raw["base"]) == 219 and len(base) == 218
stage = {k for k,c in base.items() if c["stats"]["panels"]}
expanded = {k for k,c in base.items() if len(c["proposals"]) - c["pool"][0] >= 4}
extras = {k for k,c in base.items() if c["stats"]["optional"]}
assert set(raw["x"]) == set(raw["g"]) == stage
assert set(raw["n"]) == expanded and set(raw["minus"]) == extras
assert set(raw["zero"]) == set(raw["f"]) == set(base)
arms = {"base": base}
for tag, parent in zip(("x","f","g","n","minus","zero"), ("base","base","f","g","base","base")):
    branch = arms[tag] = arms[parent] | raw[tag]
    for k,c in branch.items():
        b = base[k]
        fields = ("input", "ready", "round", "seat", "belief", "worlds", "rng0", "rng1", "rng2")
        assert all(b[name] == c[name] for name in fields)
        if tag in ("x", "f", "g"):
            assert b["pool"] == c["pool"]
        if tag in ("x", "f"):
            assert b["route"] == c["route"]
        if tag in ("minus","zero","n"):
            assert b["status"].keys() <= c["status"].keys()
        if tag in ("minus","zero"):
            assert b["status"].keys() == c["status"].keys() and not c["stats"]["optional"]
        if tag == "x" and k in stage:
            assert b["trace"][9:11] == c["trace"][9:11]
            for p,q in zip(b["events"],c["events"],strict=False):
                if p[0] == "E" and p[1] == "4":
                    break
                assert p == q
            old = [v for v in b["events"] if v[0] == "P" and v[1] == "4" and v[4] == "1"]
            fresh = [v for v in c["events"] if v[0] == "P" and v[1] == "4" and v[4] == "1"]
            assert old == fresh[:len(old)]
            def used(z):
                return [v[:6]+v[7:] for v in z["events"] if v[0] == "E" and v[1] == "4" and int(v[3]) < len(old)]
            assert used(c) == used(b)


def totals(cases):
    out = Counter()
    for row in cases:
        out.update(row["stats"])
    return dict(out)


def cross(left, right):
    out = Counter()
    for k,a in arms[left].items():
        b = arms[right][k]
        if a["winner"] != b["winner"]:
            out.update(changed=1, new_winner=int(b["winner"] not in a["status"] and b["winner"] in b["status"]))
        if a["command"] != b["command"]:
            out["first"] += 1
        out.update(settled=int(a["settled"] != b["settled"]), route=int(a["route"][:2] != b["route"][:2]),
                   paid_more=int(a["stats"]["charged"] < b["stats"]["charged"]),
                   changed_pool=int(a["pool"] != b["pool"]))
        roots, others = a["status"], b["status"]
        out.update(shared=len(roots.keys() & others.keys()), removed=len(roots.keys()-others.keys()),
                   added=len(others.keys()-roots.keys()))
        for j in roots.keys() & others.keys():
            for label, v, w in zip(("tried","deeper","eligible","fourth","sample"),roots[j],others[j]):
                out[label+"_lost"] += max(0, v-w)
                out[label+"_gain"] += max(0, w-v)
        out["fewer"] += a["stats"]["common"] > b["stats"]["common"]
    return dict(out)


pairs = (("base","x"), ("base","f"), ("x","f"), ("f","g"), ("g","n"), ("base","n"),
         ("minus","base"), ("zero","minus"))
summary = dict(cases=len(cases), inactive=len(cases)-len(base),
               variants={k:totals(s.values()) for k,s in arms.items()},
               actual={k:totals(row for row in s.values() if int(row["nodes"])) for k,s in raw.items()},
               deltas={a+"-"+b:cross(a,b) for a,b in pairs},
               omitted={k: [len(v),sum(v.values())] for k,v in omissions.items()},
               peak={k:json.loads((root/(k+".tsv.bill")).read_text())["peak"] for k in raw})
if __name__ == "__main__":
    print(json.dumps(summary,indent=2,sort_keys=True))
