"""Export each real branch and one copy of any identical sequence of later actions."""
import hashlib
import json
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from settle198 import groups, records, refs, differences, dest, keys, confirmed
from follow198 import follow
from orders198 import trees, sequence, report, sectors, offers, relations, sha, current
from home185 import identify
from inputs193 import levels


def stamp(rows):
    return hashlib.sha256(json.dumps(rows, separators=(",", ":")).encode()).hexdigest()


def local(j, i, y):
    a, = y["I"]
    v = trees[j]
    return dict(id=j, slot=i, who=a.nation, seat=a.seat, turn=a.round, source=a.source[:16],
                recorded=i == int(v.brief[19]), identity=v.candidates[i][18], national=y["N"][0][7:13],
                orders=[r[2:13] for r in y["D"]], assigned=[r[2:] for r in y["R"]],
                result=[r[2:] for r in y["Y"]], resources=[r[2:] for r in y["B"]],
                events=[r[2:] for r in y["A"]],
                plan=[[r.sector, r.mission, r.target, r.uid, r.home, r.role, r.planner, r.outcome, r.command,
                       r.src, r.dst, r.card, r.sourceuid] for r in y["P"] if r.command >= 0],
                states=[y[t][0].digest for t in "HJF"], rng=[y[t][0].rng for t in "IHJF"])


def pair(tag, j, i, h):
    a, b = follow[tag]
    assert all(a[t] == b[t] for t in ("B", "M", "N", "P", "A"))
    assert a["F"][0][1:-1] == b["F"][0][1:-1] and a["F"][0].why == "player"
    assert all(a[t][0].rng == b[t][0].rng for t in "IE")
    ends = []
    for slot, y in zip((i, h), (a, b), strict=True):
        ends.append([slot, refs[j, slot][-2], y["F"][0].digest, y["I"][0][1:5], y["E"][0][1:5],
                     stamp([[r[1:] for r in y[t]] for t in "NA"])])
    return dict(id=j, arms=ends, foot=differences[tag], actors=[(r.turn, r.seat, r.name) for r in a["B"]],
                decisions=[r[1:] for r in a["N"]], events=[r[1:] for r in a["A"]],
                end=a["F"][0][1:-1], rng=[a[t][0].rng for t in "IE"])


def baseline():
    k = sequence[388]
    v = current[k]
    y, _ = identify(k, v)
    assert y["N"][0].choice == 5 and y["J"][0].digest == v.brief[27]
    return dict(ready=v.brief[4], source=v.brief[1], view=v.summary[1], cases=v.brief[11:13],
                states=[y[t][0].digest for t in "HJF"], winner=int(v.brief[19]),
                events=stamp([r[2:] for r in y["A"]]), slots=[v.candidates[i][18] for i in (5, 8)])


if __name__ == "__main__":
    contrasts = [pair(tag, *ids) for tag, ids in groups.items()]
    output = dict(paths=sha(report / "paths189.json"),
                  overlaps=[[j, i, h, level] for j, v in trees.items()
                            for i, h, level, _, _ in levels(v, sequence[j])],
                  cases=[[j, sectors[j], sorted(offers[j].items()), sorted(confirmed[j]),
                          trees[j].summary[1], *trees[j].brief[11:13]] for j in keys],
                  local=[local(j, i, y) for (j, i), (y, _) in sorted(records.items())],
                  contrasts=contrasts, british=baseline())
    with (dest / "public/support198.json").open("x", encoding="ascii", newline="\n") as f:
        print(json.dumps(output, separators=(",", ":")), file=f)
    print(len(output["overlaps"]), len(output["local"]), len(contrasts))
    for key in ("actors", "events", "decisions"):
        print(key, sum(len(v[key]) for v in contrasts))
