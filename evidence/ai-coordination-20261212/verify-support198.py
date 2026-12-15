"""Replay the certificates, adaptive histories and distinct handoffs without game files."""
from collections import Counter
from hashlib import sha256
from itertools import combinations
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("enable checks")
here = Path(__file__).resolve().parent
report = Path(sys.argv[1]) if len(sys.argv) > 1 else here
sys.path[:0] = [str(report), str(report.parents[1] / "tools")]
from tails189 import Archive
from strategy_lab.competition import Decision, Entry
from strategy_lab.visits import CommonOpening, Visit, ledger, opening_columns

project = runpy.run_path(str(report / "verify-requests194.py"))["projected"]


def digest(v):
    return sha256(json.dumps(v, separators=(",", ":")).encode()).hexdigest()


def commitment(orders, intent=()):
    # Match dump145.hpp, including every sorted directive and actual leading sector.
    lead = max((a for a, _, _ in orders), key=lambda a: a[3])[0]

    def part(*args):
        return "".join(str(x) + "," for x in args) + "|"

    text = part(lead, len(orders), int(bool(intent)))
    for fields, units, departures in sorted(orders):
        text += part(*fields, len(units), len(departures))
        text += "".join(part(x) for x in units)
        text += "".join(part(*d) for d in departures)
    if intent:
        text += part(*intent)
    return lead, sha256(text.encode()).hexdigest()


def visits(x, context, ids, optional=None):
    entries = tuple(Entry(ids[i], 3 if depth == 4 else (2 if count else 1),
                          count, paid, x.winner == i, i == optional)
                    for i, (paid, count, depth, _) in x.market.items())
    decision = Decision(context, 96, (len(entries), 0, x.paid - len(entries)), len(x.scores), 0, entries)
    rows = tuple(Visit(ids[t[0]], t[1], t[2], t[4], t[3], t[5], bool(t[6]), t[7], bool(t[8]),
                       tuple(t[9:12]), tuple(t[12:15]), tuple(t[15:18])) for t in x.path)
    ledger(decision, rows)
    return decision, rows


def check_action(a, raw, leader, key):
    assert a["identity"] == key and a["national"][1] == leader
    orders = {t[0]: t for t in a["orders"]}
    assert len(orders) == len(a["orders"]) == len(raw)
    assert len(a["assigned"]) == len({r[1] for r in a["assigned"]}) == sum(t[10] for t in orders.values())
    assert a["national"][1:4] == orders[leader][:3]
    for fields, units, _ in raw:
        s = fields[0]
        assert orders[s][:10] == fields[:3] + fields[7:9] + fields[3:7] + [fields[9]]
        assert sorted(units) == sorted(r[1] for r in a["assigned"] if r[0] == s)
    assert all(r[0] == r[17] and r[10] == r[11] == 1 for r in a["assigned"])
    for p, r in zip(a["plan"], a["events"], strict=True):
        assert r[4] == 1 and p[8:] == r[:4] + [r[5]]
    # The first national tick can also advance the seat. Check identical
    # phases across arms. Do not require time to stand still during play.
    assert a["rng"][1] == a["rng"][2]


def check():
    data = json.loads((here / "support198.json").read_bytes())
    assert data["paths"] == sha256((report / "paths189.json").read_bytes()).hexdigest()
    archive = {x.idx[0]: x for x in Archive(report, report).base}
    assert Counter(r[3] for r in data["overlaps"]) == Counter({7: 41, 6: 3, 4: 3, 2: 1})
    suspects = {(j, i, h) for j, i, h, level in data["overlaps"] if level <= 6}
    by_id = {(r["id"], r["slot"]): r for r in data["local"]}
    assert len(by_id) == len(data["local"]) == 14 and sum(r["recorded"] for r in by_id.values()) == 4
    paths = {(v["id"], *(m[0] for m in v["arms"])): v for v in data["contrasts"]}
    assert len(paths) == len(data["contrasts"]) == 7 and paths.keys() == suspects
    results = {}
    count = Counter()
    for j, staff, options, links, info, belief, worlds in data["cases"]:
        x = archive[j]
        original = {i: raw for i, raw in options}
        assert len(options) == len(original) and original.keys() == x.market.keys()
        seen = {int(k): v for k, v in staff.items()}
        projected = {i: [project(d, seen) for d in raw] for i, raw in options}
        assert links == [[i, h] for i, h in combinations(original, 2) if projected[i] == projected[h]]
        ids = {i: commitment(raw)[1] for i, raw in options}
        source = by_id[j, x.winner]
        ctx = (source["source"], info, belief, worlds, source["rng"][0])
        decision, history = visits(x, ctx, ids)
        adjusted = x.scores.copy()
        for i, h in links:
            left, right = by_id[j, i], by_id[j, h]
            for index, r in ((i, left), (h, right)):
                check_action(r, original[index], *commitment(original[index]))
                assert r["recorded"] == (index == x.winner)
                assert (r["source"], r["seat"], r["turn"]) == (source["source"], source["seat"], source["turn"])
            assert all(left[field] == right[field] for field in ("rng", "assigned", "result", "events", "plan"))
            assert left["orders"] != right["orders"] and left["states"][-1] != right["states"][-1]
            assert x.weights[i][1:] == x.weights[h][1:]
            proof = CommonOpening(ctx, frozenset((ids[i], ids[h])))
            if j == 298:
                try:
                    opening_columns(decision, history, proof)
                except ValueError as e:
                    assert "response history" in str(e)
                else:
                    raise AssertionError("adaptive visits are not aligned")
                signatures = {r.keys for r in history if r.root in proof.members}
                assert len(signatures) > 1
                count["refused"] += 1
            else:
                columns = opening_columns(decision, history, proof)
                assert len(columns) == len(x.rows[i]) + len(x.rows[h])
                vals = [c.value for c in columns]
                assert Counter(vals) == Counter(x.rows[i] + x.rows[h])
                adjusted[i] = adjusted[h] = x.value(i, vals)
                count["draws"] += len(columns)
            d = paths[j, i, h]
            same_front = left["national"][1:] == right["national"][1:]
            assert d["foot"] == [0, int(same_front), int(same_front)]
            assert d["end"][0] == "player"
            assert d["end"][3:7] == [len(d["actors"]), len(d["events"]), len(d["decisions"]),
                                     sum(r[-1] for r in d["decisions"])]
            assert all(0 <= r[-1] <= 96 for r in d["decisions"])
            assert d["rng"][0] == left["rng"][-1]
            for pos, (slot, first, last, start, end, stamp) in enumerate(d["arms"]):
                assert first == by_id[j, slot]["states"][-1] and len(last) == 64
                assert start == end == ([1] * 4 if not pos else [0, int(same_front), int(same_front), 1])
                assert stamp == digest([d["decisions"], d["events"]])
            count.update(actors=len(d["actors"]), events=len(d["events"]),
                         shifted=not same_front, matched=len(left["events"]))
        results[j] = x.winner, x.select(adjusted)
    assert results == {20: (2, 2), 35: (2, 2), 66: (1, 2), 298: (2, 2)}
    assert count == Counter(actors=215, events=1568, shifted=3, matched=4, refused=1, draws=215)
    print("original and offline only", results)
    print(dict(count))


if __name__ == "__main__":
    check()
