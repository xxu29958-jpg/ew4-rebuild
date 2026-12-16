"""Independent, read-only joins of 242 traces. Scope is one authorized country turn.
Usage: python -I -B -S audit242.py frontier241 checkout [gaps]
"""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import json
import sys

if not __debug__:
    raise RuntimeError("assertions are required")
dir241, repo = map(Path,sys.argv[1:3])
sys.path[:0] = [str(Path(__file__).resolve().parent), str(repo / "tools")]
from parse242 import read, table
from strategy_lab.timeline import Snapshot, Transfer, Leg, project

trials = dir241 / "trials"
jobs = json.loads((trials / "jobs.json").read_text(encoding="utf8"))
labels = list(jobs)
controls = [k for k in jobs if k.endswith("-observer")]
assert len(jobs) == 42 and len(controls) == 7


def sha(f):
    return sha256(f.read_bytes()).hexdigest()


def receipts(label, d):
    # Recreate the identities that are still under this seat's control.
    # A stale order for a vanished asset is not an opening asset.
    b, n, end = d.start, d.decision, d.end
    units = n.units
    assert n.jobs.keys() <= units.keys()
    changed = Counter(previous_absent=len(b.jobs.keys()-units.keys()),
                      stale=int(bool(b.jobs.keys()-units.keys())), reviews=1,
                      old_front_absent=int(bool(n.reserve and n.reserve not in n.jobs)),
                      assigned=len(n.jobs), units=len(units), directives=len(n.orders),
                      cost=d.budget, surge=int(bool(d.surge)), passages=len(d.commands))
    when = n.turn
    cases = Snapshot((label, when), n.seat, n.step, 0, tuple((u,f.tile) for u,f in units.items()), ())
    calls = []
    owner = {}
    place = {u:f.tile for u,f in units.items()}
    def emit(op,u,t,at=None,leg=None):
        calls.append(Transfer(t, len(calls), n.seat, u, owner[u], op, place=at, leg=leg))
    def assign(u,t,job):
        claim = (u,t,job)
        assert u not in owner
        owner[u] = claim
        emit("assign", u,t,place[u])
    def clear(u,t):
        emit("release", u,t,place[u])
        del owner[u]
    for u,task in b.jobs.items():
        if u in units:
            assign(u,0,task.key)
    retired = set()
    for u in list(owner):
        if u not in n.jobs or b.jobs[u].key != n.jobs[u].key:
            clear(u,1)
            retired.add(u)
    changed["retired"] += len(retired)
    for plan in d.plans:
        if plan[4] != "besieged_relief":
            continue
        step = int(plan[1])
        source, obj = int(plan[11]), int(plan[7])
        cmd = next(a for a in d.commands if a[0] > step)
        assert cmd[1:3] == ("move",source)
        if source == obj:
            changed["exit"] += 1
            fill = [a for a in d.commands if a[0] > cmd[0] and a[1] == "move" and a[3] == obj]
            if fill:
                changed["filled"] += 1
        else:
            assert cmd[3] == obj
            changed["relief_entry"] += 1
    for u,task in n.jobs.items():
        if u in owner:
            assert b.jobs[u].key == task.key and b.origin[u] == n.origin[u]
            changed["retained"] += 1
        else:
            assert n.origin[u] < 0
            assign(u,2,task.key)
            changed["new"] += 1
        if place[u] == task.target:
            changed["on_site"] += 1
        elif n.origin[u] >= 0:
            changed["transit" if n.origin[u] != place[u] else "at_origin"] += 1
        else:
            changed["unstarted"] += 1
    moved, acted = set(), set()
    for step, kind, src, dest, u, other in d.commands:
        assert u in units and place[u] == src
        acted.add(u)
        plan = next(v for v in reversed(d.plans) if int(v[1]) <= step)
        assert src in (int(plan[11]), int(plan[13]))
        if u in n.jobs:
            changed["named_commands"] += 1
            if (int(plan[6]), int(plan[8]), int(plan[7])) != n.jobs[u].key:
                changed["different_order"] += 1
        if kind == "move":
            if u not in owner:
                assign(u,3+step,"other")
            changed["move"] += 1
            if u in n.jobs and u not in moved:
                changed["reserve_moved"] += 1
                if u in end.jobs and n.origin[u] < 0:
                    assert end.origin[u] == src
            moved.add(u)
            emit("depart",u,3+step,leg=Leg(src,dest,3+step))
            emit("arrive",u,3+step,dest)
            place[u] = dest
        else:
            assert kind in ("attack","steady_attack") and other
            changed["attack"] += 1
    assert end.jobs.keys() <= n.jobs.keys()
    for u,task in n.jobs.items():
        if u in end.jobs:
            assert end.jobs[u].key == task.key
        else:
            changed["revoked"] += 1
        if u not in end.units:
            changed["missing_end"] += 1
        elif task.target == place[u] != units[u].tile:
            changed["entered"] += 1
        if u in acted:
            changed["acted"] += 1
        if u in retired:
            changed["changed_task"] += 1
            changed["changed_task_acted"] += u in acted
            if b.jobs[u].sector != task.sector:
                changed["cross"] += 1
                changed["cross_acted"] += u in acted
                changed["cross_moved"] += u in moved
                changed["cross_entered"] += place[u] == task.target != units[u].tile and u in end.units
    last = 4 + end.step
    for u in list(owner):
        if u not in end.units:
            emit("lost",u,last)
        elif u not in end.jobs:
            clear(u,last)
    result = project(cases,cases,tuple(calls))
    for u,state in result.assets.items():
        if u in end.units:
            assert state.place == end.units[u].tile and state.free == (u not in end.jobs)
        elif u in n.jobs:
            assert state.lost
    changed["events"] += len(calls)
    return changed


def signature(folder,table_name):
    fields = ("round","seat","kind","source","target","card","offer")
    if table_name == "exchanges":
        fields = ("round","seat","defender","source","target","actor","victim","actor_loss","victim_loss")
    elif table_name == "cities":
        fields = ("round","tile","previous_seat","new_seat")
    return [tuple(row[f] if f == "kind" else int(row[f]) for f in fields) for row in table(folder,table_name)]


def run(label):
    seed, seat, cap, variant, bits, choice, cost, tags = jobs[label]
    a = trials / "opening" / label
    b = trials / "neutral" / label
    assert sha(a/"final.ew4save") == sha(b/"initial.ew4save")
    baseline = dir241 / "cuts" / seed
    files = ("initial.ew4save","commands.tsv","cities.tsv","exchanges.tsv","rounds.tsv","final.ew4save")
    for f in files:
        if seat == -1 or f == "initial.ew4save":
            assert sha(a/f) == sha(baseline/f)
    data = read(a.parent,label)
    next_data = read(b.parent,label)
    assert not data.keys() & next_data.keys()
    joined = data | next_data
    stats = Counter()
    steps = [int((d/"steps.txt").read_text()) for d in (a,b)]
    stats.update(steps=sum(steps), roots=len(data), followup=len(next_data))
    for (turn,c),d in joined.items():
        stats.update(receipts(label,d))
        if d.review[-1] == "1":
            assert (turn,c) in data and c == int(seat) and d.bits == int(bits)
            assert d.budget == int(cost) <= int(cap) and d.review[4] == str(choice)
            stats["treatment"] += 1
        if (turn+1,c) in joined:
            new = joined[turn+1,c].start
            for u,t in d.decision.jobs.items():
                if u not in d.end.units:
                    continue
                stats["later"] += 1
                if u in new.units:
                    assert new.units[u].tile == d.end.units[u].tile
                    stats["still_owned"] += 1
                if u not in new.jobs:
                    stats["cleared"] += 1
                else:
                    assert t.key == new.jobs[u].key
        if (turn-1,c) in joined:
            old = joined[turn-1,c]
            for uid,f in d.decision.units.items():
                if uid in old.start.units and uid in old.end.units and uid in d.end.units:
                    if old.start.units[uid].tile == d.end.units[uid].tile != old.end.units[uid].tile:
                        stats["back"] += 1
                        if uid in d.decision.jobs or uid in old.decision.jobs:
                            stats["back_named"] += 1
    assert stats["treatment"] == (seat!=-1)
    events = {name: [signature(folder,name) for folder in (a,b)] for name in ("commands","exchanges","cities")}
    for name,seq in events.items():
        stats[name] += sum(map(len,seq))
    states = [{int(q["seat"]): q for q in table(f,"rounds")} for f in (a,b)]
    return stats, events, states, joined
def process():
    values = {}
    for label in labels:
        values[label] = run(label)
    return values


vals = process()


def turns(data):
    stats = Counter()
    followed = []
    for (rn,c),d in data.items():
        b,n = d.start,d.decision
        for u,t in n.jobs.items():
            if u not in b.jobs or b.jobs[u].sector == t.sector:
                continue
            trail = []
            outcome = "censored"
            for later in range(rn,rn+4):
                if (later,c) not in data:
                    break
                nxt = data[later,c]
                if u not in nxt.start.units:
                    outcome = "not_present"
                    break
                if u not in nxt.decision.jobs or nxt.decision.jobs[u].key != t.key:
                    outcome = "released" if u not in nxt.decision.jobs else "new_order"
                    break
                actions = [a for a in nxt.commands if a[4] == u]
                tile = nxt.end.units[u].tile if u in nxt.end.units else None
                trail.append([later,nxt.start.units[u].tile,tile,len(actions),sum(a[1]!="move" for a in actions)])
                if tile is None:
                    outcome = "not_present"
                    break
                if tile == t.target:
                    outcome = "at_target"
                    break
                if u not in nxt.end.jobs:
                    outcome = "released"
                    break
            stats[outcome] += 1
            if outcome == "at_target":
                stats["already"] += trail[0][1] == t.target and len(trail) == 1
                stats["later_target"] += len(trail)>1
            stats["engaged"] += any(x[-1] for x in trail)
            stats["no_command"] += not any(x[-2] for x in trail)
            followed.append((c,u,b.jobs[u].key,t.key,trail,outcome))
    return stats,followed


def diff(player, baseline, change):
    _,a,base,left = baseline
    _,b,alt,right = change
    x = Counter()
    for table_name in ("commands","exchanges","cities"):
        x[table_name] += a[table_name] != b[table_name]
        x["opening_"+table_name] += a[table_name][0] != b[table_name][0]
        if table_name == "commands":
            away = lambda seq: [row for segment in seq for row in segment if row[1] != player]
            x["away"] += away(a[table_name]) != away(b[table_name])
    def take(v):
        vals = []
        for fields in v["exchanges"]:
            for row in fields:
                r,s,t,src,dst,actor,victim,loss,damage = row
                if player == s:
                    vals.append((t,loss,damage))
                elif player == t:
                    vals.append((s,damage,loss))
        return vals
    contests = take(a),take(b)
    others = sorted({r[0] for seq in contests for r in seq})
    def view(table):
        return {k:[int(table[c][k]) for c in [player]+others] for k in ("cities","units","strength","gold","food")}
    before = view(base[-1])
    after = view(alt[-1])
    wagers = []
    for costs in contests:
        wagers.append([len(costs),sum(t[1] for t in costs),sum(t[2] for t in costs)])
    for k in before:
        x[k+"_own"] += after[k][0]-before[k][0]
        x[k+"_up"] += after[k][0] > before[k][0]
        x[k+"_down"] += after[k][0] < before[k][0]
        x[k+"_other"] += sum(after[k][1:])-sum(before[k][1:])
    for j,k in enumerate(("contacts","loss","damage")):
        x[k] += wagers[1][j]-wagers[0][j]
    x["paired"] += 1
    def actor(data):
        return next(t for (rn,cid),t in data.items() if cid==player)
    orig, fresh = actor(left), actor(right)
    assert orig.start == fresh.start
    assert orig.review[3] == fresh.review[3]
    x["same_directives"] += orig.decision.orders == fresh.decision.orders
    key = lambda d:{u:t.key for u,t in d.decision.jobs.items()}
    x["reassigned"] += key(orig) != key(fresh)
    x["allocation"] += orig.decision.jobs != fresh.decision.jobs
    x["first_commands"] += [r[1:] for r in orig.commands] != [r[1:] for r in fresh.commands]
    return dict(x), dict(subject=base[-1][player]["country"],others=[base[-1][u]["country"] for u in others],
                         base=before,branch=after,losses=wagers,round=int(base[-1][player]["round"]))


totals = Counter()
control = Counter()
cohort = Counter()
moves = [Counter(),Counter()]
trails = {}
impact = []
for name,(s,seq,rows_by_seat,data) in vals.items():
    totals.update(s)
    main = name in controls
    counts, path = turns(data)
    trails[name] = path
    assert s["cross"] == len(path)
    moves[0].update(counts)
    if main:
        control.update(s)
        moves[1].update(counts)
        continue
    group, seat, *_, tags = jobs[name]
    value, sides = diff(int(seat),vals[group+"-observer"], vals[name])
    cohort.update(value)
    impact.append(dict(episode=controls.index(group+"-observer"),tags=tags,delta=value,**sides))
summary = dict(total=dict(totals),control=dict(control),pairs=dict(cohort),alternative=impact,
               cross=list(map(dict,moves)))

def measurement(parent,name):
    entry = json.loads((parent/(name+".out.bill")).read_text(encoding="utf8"))
    log = parent/(name+".out.stderr")
    assert entry["code"] == 0 and log.stat().st_size == entry["stderr"]
    assert sha(parent/(name+".out")) == entry["sha"]
    return [entry["ns"], entry["peak"], sha(log)]


def counterexample(directory):
    snapshots = []
    for key,seat,rn,tile in [("305_3-x",19,7,14121),("0-15_9-g",12,132,21319),
                             ("190_2-g",19,8,14985),("305_8-g",26,9,14121)]:
        from parse242 import rows
        record = vals[key][-1][rn,seat]
        first, = [int(v[1]) for v in record.plans if v[4]=="besieged_relief" and int(v[11])==tile]
        chamber = directory/key
        history = trials/"neutral"/key
        assert list(table(chamber,"commands")) == [row for row in table(history,"commands") if int(row["step"])<first+2]
        captures = [sha(chamber/(phase+".ew4save")) for phase in ("before","pending","after","next")]
        sample = [v for v in rows(directory/(key+".out.stderr")) if v[0] in ("H","X","F")]
        assert [v[0] for v in sample] == ["H","X","H","X","F"]
        before, occupied, empty, legal, action = (list(map(int,v[1:])) for v in sample)
        assert before[0:3] == [1,rn,seat] and before[4] == before[7] == tile
        assert empty[0] == 0 and empty[4] == tile and empty[7] == -1
        assert before[9:11] == empty[9:11] and occupied[2:4] == [0,1] and legal[2:4] == [1,1]
        next_two = [v for v in record.commands if v[0]>first][:2]
        assert next_two[0][1:3] == ("move",tile) and list(next_two[1][2:4]) == action
        old, new = next_two[0][4], before[10]
        binding = [record.decision.jobs[u].key if u in record.decision.jobs else None for u in (old,new)]
        fill = [c for c in record.commands if c[1]=="move" and c[0]>first and c[3]==tile]
        snapshots.append(dict(turn=rn,seat=seat,site=tile,area=before[3],job=binding,first=next_two,
                              holder=old,available=new,exposure=[before[12],empty[12]],
                              eligible=[occupied[2],legal[2]],entry=fill,record=captures,
                              meter=measurement(directory,key)))
    return snapshots


meters = [measurement(trials/stage,k) for k in labels for stage in ("opening","neutral")]
summary["host"] = dict(time_ns=sum(z[0] for z in meters),peak=max(z[1] for z in meters),
                       digest=sha256("".join(z[2] for z in meters).encode()).hexdigest(),
                       jobs=sha(trials/"jobs.json"))
summary["controls"] = [dict(index=i,stats=dict(vals[k][0]),switches=trails[k]) for i,k in enumerate(controls)]
if len(sys.argv) == 4:
    summary["relief"] = counterexample(Path(sys.argv[3]))

if __name__=="__main__":
    print(json.dumps(summary,indent=2,sort_keys=True))
