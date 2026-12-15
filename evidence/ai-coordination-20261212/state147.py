"""Bind the private first-turn records to the exact decisions and commands they report."""
from pathlib import Path
from collections import Counter, defaultdict, namedtuple
import csv
import json
import hashlib

if not __debug__:
    raise RuntimeError("keep assertions enabled")
orders = "sector mission target committed reviewed priority gold ind food leader count owner allied site seen holder uid hp danger enter local commandable"
reserves = "sector uid tile home movement morale behavior isolated category hp authority eligible guard eta distance departure progress received mission target"
layout = {
    "I": "version seat round delegated player rng source nation",
    "N": "seat round info nodes choice label front mission target reserve city",
    "S": "sector player mission target power units threat urgency supply defense risk attack isolated link interrupted shortage nearby allied goal task value corps origin behavior morale strength",
    "O": "sector mission target committed reviewed gold ind count",
    "D": orders, "Z": orders, "R": reserves, "Y": reserves,
    "L": "sector gold ind", "B": "gold ind food claimed production sector grant grantind",
    "H": "rng digest", "J": "rng digest",
    "P": "status via planner anchor sector mission target uid home role guard oanchor osector otarget outcome alternatives kind src dst command card sourceuid sourceowner follow scheduled same calls",
    "A": "command src dst card ok uid opponent other owner newuid newother newowner own_loss other_loss side area cities gold ind food same",
    "F": "why next round terminal applied rejected rng digest first",
    "M": "prompt"
}
text = set("via planner outcome label progress rng source digest first nation why".split())
types = {k: namedtuple("Line" + k, "key tick " + v) for k,v in layout.items()}


def table(f):
    with f.open(encoding="utf-8") as stream:
        yield from csv.reader(stream, delimiter="\t")


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def read(root, control):
    decisions = {k: r for k, *r in table(control / "96/trace.tsv") if k != "key" and int(r[13])}
    gates = {r[1]: tuple(map(int, r[15:])) for r in table(control / "96/detail.tsv")
             if r[0] == "I" and r[1] in decisions}
    assert decisions.keys() == gates.keys()
    data = {}
    for p in sorted(root.glob("turns-*/identity.json"), key=lambda x: int(x.parent.name.split("-")[1])):
        identity = json.loads(p.read_text())
        f = p.parent / "countries.tsv"
        assert identity["start"] == len(data) and identity["sha256"] == sha(f)
        assert identity["baseline"] == sha(control / "96/trace.tsv")
        for k, name, tick, *values in table(f):
            if k == "I":
                assert name in decisions and name not in data
                group = data[name] = defaultdict(list)
            assert name == group["I"][0].key if k != "I" else not group[k]
            row = types[k](name, int(tick),
                           *(v if field in text else int(v) for field,v in zip(layout[k].split(),values,strict=True)))
            group[k].append(row)
        assert len(data) == identity["start"] + identity["count"]
    assert list(data) == list(decisions)
    for k, g in data.items():
        brief = [k, *decisions[k]]
        (start,), (plan,), (planned,), (settled,), (end,) = (g[x] for x in ("I","N","H","J","F"))
        assert (start.seat, start.round) == (plan.seat, plan.round) == (int(brief[6]), int(brief[5]))
        assert (start.source, plan.nodes, plan.choice) == (brief[1], int(brief[14]), int(brief[19]))
        assert [start.rng, planned.rng, settled.rng, planned.digest, settled.digest] == brief[23:28]
        assert end.first == settled.digest and end.applied + end.rejected == len(g["A"])
        sent = [p for p in g["P"] if p.command >= 0]
        assert len(sent) == len(g["A"])
        assert (brief[21] == "-") == (g["P"][0].command == -1)
        for p,a in zip(sent, g["A"]):
            assert (p.command, p.src, p.dst, p.card) == (a.command, a.src, a.dst, a.card)
            assert p.tick < a.tick and p.sourceuid == a.uid
            assert not (a.command == 1 and a.ok) or a.uid == a.newuid
        assert len({r.uid for r in g["R"]}) == len(g["R"])
        assert sum(d.count for d in g["D"]) == len(g["R"])
        assert len({d.sector for d in g["D"]}) == len(g["D"])
        assert (plan.front, plan.mission, plan.target) in {(d.sector,d.mission,d.target) for d in g["D"]}
    return data,gates
