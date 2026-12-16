"""Offline reconciliation. Reads sibling paid evidence only. Does not start the engine."""
from pathlib import Path
from hashlib import sha256
from collections import Counter
import csv
import json
import sys


def read(path, title=False):
    with path.open(encoding="utf8") as f:
        return list((csv.DictReader if title else csv.reader)(f, delimiter="\t"))


def bill(path):
    r = json.loads(Path(str(path)+".bill").read_text())
    assert not r["code"] and r["sha"] == sha256(path.read_bytes()).hexdigest()
    assert Path(str(path)+".stderr").stat().st_size == r["stderr"] and min(r["peak"], r["ns"]) > 0
    return r


def roots(base, interim, final):
    def parse(source):
        raw = [r for p in source for r in read(p)]
        i = {t[1]: t for t in raw if t[0] == "I"}
        h = {t[1]: t for t in raw if t[0] == "H" and t[2] == "0"}
        assert len(i) == sum(t[0] == "I" for t in raw) == len(h) and i.keys() == h.keys()
        return i, h

    initial, orig = parse(base)
    assert len(initial) == 148
    stats = []
    for group in (base, [interim], [final]):
        data, post = parse(group)
        assert all(r == initial[k] for k, r in data.items())
        assert all(k in data or t[6] == "0" for k, t in initial.items())
        s = Counter()
        for k, after in post.items():
            before = orig[k]
            assert after[:8] == before[:8] and after[14:] == before[14:]
            assert after[14:17] == ["1"]*3 and after[18] == after[19] and 0 <= int(after[3]) <= 96
            s.update(roots=1, memory=int(data[k][6] != "0"), paid=int(after[3]), sectors=int(after[7]),
                     drift=int(after[8]), moved=int(int(after[8]) > 0), mode=int(after[9]), strength=int(after[10]),
                     uncertainty=int(after[11]), actual=int(after[19]), entropy=int(after[13]))
        stats.append(s)
    return stats


def audit(path, metered):
    result = path.parent/(path.name+".stdout")
    experiment, = read(path/"experiment.tsv", True)
    assert experiment["player_policy"] == experiment["enemy_policy"] == "enhanced"
    game = json.loads(result.read_text())
    assert game["player_won"] is None
    rows = read(Path(str(result)+".stderr"))
    nodes = [int(a[4]) for a in rows if a[0] == "N" and a[3] == "meter_nodes"]
    assert [int(a[4]) for a in rows if a[0] == "N" and a[3] == "meter_bits"] == [3]*len(nodes)
    assert min(nodes) >= 0 and max(nodes) <= 96
    markets = read(path/"rounds.tsv", True)
    assert {a["focal_seat"] for a in markets} == {experiment["seat"]}
    assert int(markets[-1]["round"]) == game["round"]
    commands = read(path/"commands.tsv", True)
    fights = read(path/"exchanges.tsv", True)
    assert all(e["applied"] == "1" for e in fights)
    out = dict(seat=int(experiment["seat"]), first=int(markets[0]["round"]), last=game["round"],
               steps=game["steps"], commands=len(commands), exchanges=len(fights),
               reviews=len(nodes), paid=sum(nodes), peak=max(nodes), meter=bill(result))
    if metered:
        b = [list(map(int, a[1:])) for a in rows if a[0] == "B"]
        c = [list(map(int, a[1:])) for a in rows if a[0] == "C"]
        assert len(c) == len(b) == len(nodes) and [r[:2] for r in b] == [r[:2] for r in c]
        first = set()
        for q in b:
            assert q[2] == int(q[1] in first)
            first.add(q[1])
        assert all(all(v >= u for u, v in zip(i[8:], j[8:])) for i, j in zip(c, c[1:]))
        out.update(close=len(c), reentered=sum(i[2] for i in b),
                   delegated=sum(i[2] for i in c), sectors=sum(i[3] for i in c),
                   added=sum(i[4] for i in c), refreshed=sum(i[5] for i in c), removed=sum(i[6] for i in c),
                   closure_ns=sum(i[7] for i in c), maximum_ns=max(i[7] for i in c))
        out.update(zip(("belief", "maps", "places", "reused", "refit", "deepest"), c[-1][8:], strict=True))
    return out, commands, markets, fights


def pair(folder, key):
    earlier = (folder.parent/"opponent238/episodes"/(key+"-kept") if "-" not in key
               else folder.parent/"liquid236/lives"/(key+"-base"))
    later = folder/"episodes"/key
    assert (earlier/"experiment.tsv").read_bytes() == (later/"experiment.tsv").read_bytes()
    same = [n for n in ("commands", "exchanges", "cities", "unit-lineage", "rounds")
            if (earlier/(n+".tsv")).read_bytes() == (later/(n+".tsv")).read_bytes()]
    runs = [audit(earlier, False), audit(later, True)]
    def command(t):
        return [t[n] if n == "kind" else int(t[n])
                for n in ("round", "seat", "kind", "source", "target", "card", "offer", "delegated")]
    labels = [[command(t) for t in q[1]] for q in runs]
    idx = next((i for i, (a, b) in enumerate(zip(*labels)) if a != b), min(map(len, labels)))
    fork = [q[idx] if idx < len(q) else None for q in labels]
    side = str(fork[0][1]) if fork[0] else None
    for out, _, board, events in runs:
        if side is None:
            continue
        relevant = [i for i in events if side in (i["seat"], i["defender"])]
        end = next(p for p in reversed(board) if p["seat"] == side)
        out["focal_actor"] = dict(country=end["country"], involved=len(relevant),
            loss=sum(int(i["actor_loss" if side == i["seat"] else "victim_loss"]) for i in relevant),
            peer_loss=sum(int(i["victim_loss" if side == i["seat"] else "actor_loss"]) for i in relevant),
            **{k: int(end[k]) for k in ("cities", "units", "strength", "gold", "food")})
    return dict(same=same, common=idx, fork=fork, arms=[q[0] for q in runs])


def main(x):
    prev = x.parent/"opponent238"
    stages = roots([prev/"start.tsv", prev/"changes.tsv"], x/"early.tsv", x/"current.tsv")
    visits = [list(map(int, row[1:])) for row in read(x/"cold.tsv")]
    assert all(q[0] == q[1] and q[2] == q[3] == q[4]-1 == q[5]-1 and
               q[6:14] == [1]*8 and q[-1] == 1 for q in visits)
    data = dict(stages=stages, bills={n: bill(x/(n+".tsv")) for n in ("early", "current", "cold")},
                cold=dict(roots=len(visits), ticks=sum(q[0] for q in visits), pending=sum(q[2] for q in visits),
                          reads=sum(q[4]+q[5] for q in visits), faces=sum(q[15] for q in visits),
                          complete=sum(q[16] for q in visits), identical_except_flag=sum(q[14] for q in visits)),
                samples=[pair(x, k) for k in ("190", "305", "0-5", "0-11", "0-14", "0-6", "0-15")])
    return data


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    print(json.dumps(main(Path(sys.argv[1])), sort_keys=True, indent=2))
