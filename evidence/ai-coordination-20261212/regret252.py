"""Check the common-program losses by independent policy enumeration."""
from collections import Counter, defaultdict
from itertools import product
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("Checks required")
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.contingent import Choice, Column, Trace
from strategy_lab.joint_regret import minimax_regret

archive, positions, evidence = map(Path, sys.argv[1:])
prior = json.loads(evidence.read_text(encoding="utf8"))["groups"]
sector = {}
for row in positions.read_text().splitlines():
    k, u, _, _, s, auth, _ = row.split()
    assert int(auth)
    sector[k, u] = s
rules = ("pre", "named", "order", "order_all", "local", "local_all", "shared")
counts = Counter()
differences = []


def authorized(key, command, actor, signal, rule):
    if rule == "pre":
        return ()
    z = sector[key, actor]
    addressed = []
    direct = []
    for row in command:
        s, typ, t, start, review, *ids = row
        if actor in ids:
            addressed.append((s, typ, t, start, review, ids.index(actor)))
        if s == z:
            direct.append(row)
    local = tuple(v for v in signal.split(";") if v and v.split(",")[0] == z)
    return (tuple(addressed), () if rule=="named" else tuple(direct),
            tuple(sorted(row[:3] for row in command)) if rule.endswith("_all") else (),
            local if rule.startswith("local") else signal if rule=="shared" else ())


def menu(key, root, actors, raw, paid, rule):
    command = [tuple(v[1:]) for v in raw["after"][key]["D"] if v[0] == root]
    rows = [[a for a in row[2] if a[0] != "depth_fallback"] for row in paid]
    visible = [[(a, authorized(key, command, a, p[1], rule)) for a in actors] for p in paid]
    choices = []
    for selected in product(*rows):
        counts["tested"] += 1
        program = {}
        for order, slots in zip(selected, visible):
            for slot in slots:
                action = order if order[0] != "hold" and order[1] == slot[0] else "pass"
                if program.setdefault(slot, action) != action:
                    break
            else:
                continue
            break
        else:
            v = raw["objective"]([p[2][o] for p, o in zip(paid, selected)], paid[0][4])[2]
            counts["admitted"] += 1
            choices.append(Trace(tuple(Choice(*s, value) for s, value in program.items()), v))
    return Column(root, 1, tuple(choices), True)


for label, more in (("initial","prices"), ("next","next")):
    sys.argv = ["audit244", str(archive), label, more]
    raw = runpy.run_path(str(here/"audit244.py"))
    groups = defaultdict(list)
    for name, idx, _, priced in raw["enriched"]():
        groups[name].append((idx, priced))
    original = [g for g in prior if g["tag"] == label]
    for number, ((key, roots), case) in enumerate(zip(groups.items(), original, strict=True)):
        actors = sorted({a[1] for _, fields in roots for p in fields for a in p[2]
                         if a[0] not in ("hold", "depth_fallback")})
        item, tie = {}, {}
        for rule in rules:
            base = rule.removesuffix("_all")
            # Zero loss is already certified with the coarser decoder, and
            # adding a root-constant message does not change a single-root value.
            if case["programs"][base] == "witness":
                counts["reused zero "+rule] += 1
                continue
            tables = tuple(menu(key, root, actors, raw, priced, rule) for root, priced in roots)
            result = minimax_regret(tables, max_joins=100000)
            reference = base if base in ("local","shared") else "pre"
            assert result.standalone == tuple(r[reference] for r in case["roots"])
            assert result.status=="optimal" and result.lower == result.upper
            assert result.lower.denominator==1
            if rule==base:
                assert result.lower > 0
            counts["joins"] += result.joins
            counts["risk per program"] += result.evaluated
            # Independent merge, no probability across roots.
            losses = []
            for selected in product(*(c.traces for c in tables)):
                counts["tuples"] += 1
                viewed = {}
                if all(viewed.setdefault(c.slot,c.action)==c.action for t in selected for c in t.choices):
                    losses.append(tuple(b-t.total for t,b in zip(selected,result.standalone)))
            assert min(map(max,losses)) == result.lower
            winners = [j for j, r in enumerate(case["roots"]) if r["winner"]]
            chosen, = winners
            item[rule] = int(result.lower)
            tie[rule] = min(v[chosen] for v in losses if max(v)==result.lower)
            counts["positive "+rule] += result.lower > 0
        if item:
            differences.append(dict(cost=item, least_loss_at_original_choice=tie))
print(json.dumps(dict(checks=counts, gaps=differences), separators=(",",":")))
