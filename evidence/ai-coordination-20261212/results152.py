"""Check paired follow-ups without advancing the owner's human seat."""
from pathlib import Path
import sys
from collections import defaultdict, namedtuple
from state147 import sha, table
import json
import pairs152
import respond152

same = "equal same_orders same_front same_tiles rng"
layout = {
    "I": same, "E": same, "M": "turn seat prompt",
    "B": "turn seat tile host owner delegated name",
    "N": "turn seat front mission target assigned task goal nodes",
    "P": "turn seat sector task target plan command outcome",
    "A": "turn seat command src dst card uid opponent other owner newuid newother newowner own_loss other_loss side area gold ind food same",
    "F": "why turn seat episodes count reviews paid where host owner gold ind food digest",
}
packet = {tag: namedtuple(tag, "tick " + keys) for tag, keys in layout.items()}
keep = set("name why digest rng outcome".split())


def responses(root, i, rows):
    dest = root / ("respond-" + str(i))
    events = dest / "events.tsv"
    assert (dest / "verified").read_text().split() == [
        sha(events), sha(root / "window.exe"), *(x[6] for x in rows)]
    groups = {}
    for t, key, slot, tick, *values in table(events):
        assert key == rows[0][0]
        if t == "I":
            assert int(slot) not in groups
            current = int(slot)
            group = groups[current] = defaultdict(list)
        assert int(slot) == current
        group[t].append(packet[t](int(tick), *(
            val if k in keep else int(val) for k, val in zip(layout[t].split(), values, strict=True))))
    assert list(groups) == [x[1] for x in rows]
    for j, group in enumerate(groups.values()):
        (start,), (end,), (stop,) = (group[k] for k in "IEF")
        assert stop.count == len(group["A"]) and stop.episodes == len(group["B"])
        assert stop.reviews == len(group["N"]) and stop.paid == sum(n.nodes for n in group["N"])
        assert all(0 <= n.nodes <= 96 for n in group["N"])
        assert start.tick == 0 and end.tick == stop.tick
        for t in [start, end]:
            assert t.equal <= t.same_orders <= t.same_front <= t.same_tiles
            if not j:
                assert t.equal == 1
    return list(groups.values())


def parse(root, earlier, control, scorefile, roots):
    args = root, earlier, control, scorefile, roots
    changes, get = pairs152.main(*args)
    cases = []
    for i, rows in enumerate(respond152.schedule(*args)):
        groups = responses(root, i, rows)
        anchors = [get(r[0], r[1]) for r in rows]
        cases.append((rows, anchors, groups))
    return changes, cases


def command(t):
    return (t.command, t.src, t.dst, t.card, t.uid)


def affected(b, c, tag, key):
    def group(rows):
        result = defaultdict(list)
        for t in rows[tag]:
            result[t.seat].append(key(t))
        return result
    m, n = group(b), group(c)
    return sorted(i for i in m.keys() | n.keys() if m[i] != n[i])


def reply(owner, t):
    return [list(t[1:14]), t.own_loss, t.other_loss, t.side] if (
        t.command in (3,10) and (t.seat == owner or t.other == owner)) else None


def reduce(rows, anchors, post):
    _, base, owner, turn, actor, goal, *_ = rows[0]
    branches = []
    for row, a, p in zip(rows, anchors, post, strict=True):
        (s,), (e,), (f,) = (p[tag] for tag in "IEF")
        assert a["F"][0].rng == s.rng
        assert a["F"][0].rejected == 0 and all(t.ok for t in a["A"])
        assert a["I"][0].seat == owner
        assert f.why == "player" and all(t.seat != owner for t in p["B"])
        seats = {(b.turn, b.seat) for b in p["B"]}
        assert all((t.turn, t.seat) in seats for t in p["A"])
        after = [r for t in p["A"] if (r := reply(owner, t))]
        branches.append(dict(
            slot=row[1], orders=[command(t)[:4] for t in a["A"] if t.uid == actor],
            assigned=[(t.sector, t.mission, t.target, t.eta) for t in a["R"] if t.uid == actor],
            plan=[(t.osector,t.otarget,t.outcome,t.alternatives) for t in a["P"] if t.uid == actor],
            first=[len(a["A"])] + [sum(getattr(t,x) for t in a["A"])
                                     for x in "own_loss other_loss side area gold ind food".split()],
            stop=list(f[1:-1]), duels=after,
            state=[list(v[1:5])+[int(v.rng == post[0][z][0].rng)] for v,z in [(s,"I"),(e,"E")]],
            changed_orders=affected(post[0], p, "A", lambda t: (t.turn,command(t))),
            changed_results=affected(post[0], p, "A", lambda t: t[1:]),
            changed_leads=affected(post[0], p, "N", lambda t: t[1:6]),
            changed_counts=affected(post[0], p, "N", lambda t: (t.turn,t.nodes))))
    # Keep the other targets of the same units as the recorded direct replies.
    actors = {(t.turn, t.seat,t.uid) for p in post for t in p["A"] if reply(owner, t)}
    for p, branch in zip(post, branches, strict=True):
        branch["same_attackers"] = [t[1:17] for t in p["A"] if t.command in (3,10)
                                    and (t.turn, t.seat, t.uid) in actors]
    return dict(nation=anchors[0]["I"][0].nation, owner=owner, turn=turn, goal=goal, branches=branches)


def report(changes, cases):
    assert len(changes) == 29 and len(cases) == len(changes) + 1
    strict = []
    for item, (rows,a,p) in zip(changes,cases[:-1],strict=True):
        key = item["key"]
        assert [r[:2] for r in rows] == [(key,item[k]) for k in ("assigned","other")]
        detail = reduce(rows,a,p)
        x, y = detail["branches"]
        assert item["actor_commands"] == [x["orders"], y["orders"]]
        strict.append({**{k:v for k,v in item.items() if k not in ("actor_commands","receipts")}, **detail})
    sax = reduce(*cases[-1])
    assert cases[-1][0][0][0] == "cycle2step405"
    assert [a["slot"] for a in sax["branches"]] == [5,1,4,7]
    all_groups = [y for _,_,p in cases for y in p]
    def count(test):
        return sum(bool(test(c,*c["branches"])) for c in strict)
    summary = dict(
        windows=len(all_groups), initial=sum(len(z["A"]) for _,a,_ in cases for z in a),
        control=sum(z["selected"] in (z["assigned"],z["other"]) for z in strict),
        order=count(lambda c,x,y: c["order_changes"]),
        actor=count(lambda c,x,y: x["orders"] != y["orders"]),
        only_directives=count(lambda c,x,y: all(v==[0,1,1,1,1] for v in y["state"])),
        initial_rng=count(lambda c,x,y: c["rng_changes"]),
        end_rng=count(lambda c,x,y: not y["state"][1][4]),
        end_tiles=count(lambda c,x,y: not y["state"][1][3]),
        lead=count(lambda c,x,y: y["changed_leads"]),
        actions=count(lambda c,x,y: y["changed_orders"]),
        results=count(lambda c,x,y: y["changed_results"]),
        direct=count(lambda c,x,y: x["duels"]!=y["duels"]),
        site=count(lambda c,x,y: x["stop"][8:10]!=y["stop"][8:10]),
        money=count(lambda c,x,y: x["stop"][10:13]!=y["stop"][10:13]),
        **{k:sum(getattr(g["F"][0],k) for g in all_groups)
           for k in ("count","reviews","paid","episodes")})
    return dict(summary=summary, strict=strict, sax=sax)


if __name__ == "__main__":
    data = report(*parse(*map(Path,sys.argv[1:-1])))
    with Path(sys.argv[-1]).open("x", encoding="utf8",newline="\n") as f:
        json.dump(data,f,ensure_ascii=True,sort_keys=True,separators=(",",":"))
        f.write("\n")
    print(data["summary"])
