"""Join the original (pre-243) forecast subset to actual 242 turn receipts."""
from collections import Counter
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("Checks required")
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from parse242 import read

src, runs = map(Path, sys.argv[1:])
sys.argv = ["audit244.py", str(src), "initial", "prices"]
d = runpy.run_path(str(here/"audit244.py"))
jobs = json.loads((runs/"jobs.json").read_text(encoding="utf8"))
records = {}
for k, v in jobs.items():
    if k.endswith("-observer"):
        records[v[0]] = read(runs/"opening", k) | read(runs/"neutral", k)
counts = Counter()
events = []
for key, root, rows, _ in d["enriched"]():
    r = d["record"][key]
    if root != r["choice"]:
        continue
    counts["roots"] += 1
    history = records[key.rsplit("_", 1)[0]]
    turn, owner = int(r["round"]), int(r["seat"])
    active = history[turn,owner]
    ev = d["after"][key]
    assert active.review[3:6] == [ev["T"][0][0], root, r["nodes"]]
    assert active.review[7] == ev["R"][int(root)][13]
    assert active.bits == 3 and active.budget <= 96
    selected = {}
    for i, own, mission, target, start, check, *units in ev["D"]:
        if i == root:
            selected[int(own)] = (int(mission),int(target),int(start),int(check),tuple(map(int,units)))
    bound = {k:(v.mission,v.target,v.started,v.checked,tuple(u for u,_ in v.assigned))
             for k,v in active.decision.orders.items()}
    assert selected == bound
    actors = Counter()
    for draw, _, menu, *_ in rows:
        counts["draws"] += 1
        if len(menu) != 1:
            payer, = [t[2] for t in d["e"][key]["B"] if t[:2] == ["4",root] and t[3] == str(draw)]
            idx, = [int(t[2]) for t in d["ex"][key]["X"] if t[:2]==[payer,str(draw)] and t[3]=="0"]
        else:
            idx = 0
        act = tuple(menu)[idx]
        if act[0] != "hold":
            counts["nonidle draws"] += 1
            actors[act] += 1
    if actors:
        counts["with response"] += 1
    for (kind, who, start, dest), multiplicity in actors.items():
        u, pos, target = map(int, (who,start,dest))
        assert active.decision.units[u].tile == pos
        planned = active.decision.jobs.get(u)
        actual = [r for r in active.commands if r[4] == u]
        series = []
        reached = matched = attacked = False
        for j in range(4):
            if (turn+j,owner) not in history:
                break
            duty = history[turn+j,owner]
            presence = duty.decision.units.get(u)
            order = duty.decision.jobs.get(u)
            visits = [q for q in duty.commands if q[4] == u]
            end = duty.end.units.get(u)
            if presence:
                reached |= presence.tile == target
            reached |= any(q[1]=="move" and q[3]==target for q in visits)
            attacked |= any(q[1]=="attack" and q[3]==target for q in visits)
            matched |= order is not None and order.target == target
            series.append((presence.tile if presence else -1, order.target if order else -1,
                           end.tile if end else -1, len(visits)))
        counts["requests"] += 1
        counts["acted"] += bool(actual)
        counts["moved"] += any(r[1]=="move" for r in actual)
        counts["named"] += planned is not None
        counts["named target"] += planned is not None and planned.target == target
        counts["reached"] += reached
        counts["attacked target"] += attacked
        counts["assigned later or now"] += matched
        counts["four reviews"] += len(series) == 4
        counts["available afterwards"] += u in active.end.units
        events.append([owner,turn,kind,u,target,multiplicity,series])
assert counts["roots"] == 66
print(json.dumps(dict(stats=counts, episodes=events)))
