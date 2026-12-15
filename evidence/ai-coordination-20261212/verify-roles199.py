"""Audit the preserved strategic commitments, charged visits and two-sided consequences."""
from collections import Counter
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("enable checks")
here = Path(__file__).resolve().parent
report = Path(sys.argv[1]) if len(sys.argv) > 1 else here
sup = Path(sys.argv[2]) if len(sys.argv) > 2 else here
sys.path[:0] = [str(report), str(report.parents[1] / "tools")]
from state147 import types
from results152 import packet
from tails189 import Archive
from strategy_lab.visits import CommonOpening, compare_visits, opening_columns

helpers = runpy.run_path(str(sup / "verify-support198.py"))
digest, commitment, visits = (helpers[k] for k in ("digest", "commitment", "visits"))


def portfolio(data, ref):
    offers, = [r for r in json.loads((report / "requests194.json").read_bytes())["orders"] if r[0] == 388]
    options = {i: raw for i, raw, _ in offers[2]}
    assert offers[3] == [[5, 8]] and options[5] == options[8] and len(options[8]) == 8
    role, = data["sides"][1][0]["roles"]
    assert role == [7, 1, 1, 12, 6, 5057, 5056, 260, 339, 513, 0]
    assert not data["sides"][0][0]["roles"]
    ids = {i: commitment(raw, role[2:] if i == 8 else ())[1] for i, raw in options.items()}
    assert len(ids) == len(set(ids.values())) == 13
    assert [ids[5], ids[8]] == ref["slots"]
    archive = Archive(report, report)
    group = archive.names.index("gbr-4225648176-01_r12_s10251")
    assert data["group"] == group == 6
    book = {(x.idx[1], x.idx[2]): x for x in archive.both if x.idx[0] == group and 5 in x.market}
    masks = sorted(m for m, t in book if t == 11)
    assert masks == [127, 254, 508, 1016, 2032, 2111, 4064]
    assert all(book[m, 10].winner == 5 for m in masks)
    assert [book[m, 11].winner for m in masks] == [5, 8, 8, 5, 8, 8, 8]
    totals = Counter()
    for m in masks:
        ctx = (ref["source"], ref["ready"], ref["view"], *ref["cases"], m)
        x, y = book[m, 10], book[m, 11]
        assert x.weights == y.weights and y.weights[5][1:] == y.weights[8][1:]
        assert sum(1 << (i - int(i > 8)) for i in x.market) == m and 8 not in x.market
        active, history = visits(y, ctx, ids, 8)
        change = compare_visits(*visits(x, ctx, ids), active, history)
        totals.update(change)
        proof = CommonOpening(ctx, frozenset((ids[5], ids[8])))
        try:
            opening_columns(active, history, proof)
        except ValueError as exc:
            assert "response history" in str(exc)
        else:
            raise AssertionError("unjustified pooling")
        # Deliberately invalid comparison. Keep the original search and tie law fixed.
        tied = {i: y.value(i, y.rows[5] + y.rows[8]) for i in (5, 8)}
        assert tied[5] == tied[8] and y.select(y.scores | tied) == 5
        if m == 254:
            assert tied[5] == 1241 and y.rows[5] == [1230] and y.rows[8] == [1238]
            assert x.rows[5] == [1230, 1304] and x.scores[5] == 1269
            assert [y.scores[k] for k in (5, 8)] == [1238, 1246]
            assert change == Counter(matched=7, valid=7, removed=1)
            assert x.path[-1][:2] == (5, 7) and y.path[-1][:2] == (8, 7)
            assert x.path[-1][-3:] == (47, 3, 15) and y.path[-1][-3:] == (15, 0, 15)
            assert x.path[-2][-3:] == y.path[-2][-3:] == (15, 0, 15)
    assert totals == Counter(matched=47, valid=47, removed=13, new_cut=2, shallower=2,
                             fewer_replies=2, changed_reply_key=3, changed_return=3)
    print("seven paired portfolios", {k: v for k, v in totals.items() if v})
    first = min(m for m in masks if book[m, 11].winner == 8)
    assert first == data["mask"] == 254
    return [book[first, t] for t in (10, 11)], options[5]


def audit(s, side, x, orders, ref):
    a, z = side
    assert a["arm"] == s and a["rng"][:3] == [a["rng"][0]] * 3 and a["rng"][-1] == z["rng"][0]
    if s == 10:
        assert a["states"] == ref["states"] and digest([r[1:] for r in a["A"]]) == ref["events"]
    home = {t: [types[t](s, *r) for r in a[t]] for t in "DRYNBPA"}
    after = {t: [packet[t](0, *r) for r in z[t]] for t in "BNAF"}
    n, = home["N"]
    assert str(n.info) == ref["view"] and n.nodes == x.paid == 95 and list(x.market)[n.choice] == x.winner
    assert (n.seat, n.round, n.front, n.mission, n.target) == (1, 12, 6, 0, 5057)
    assert (n.label, n.reserve, n.city) == (("maintain_prior_commitments", 0, -1) if s == 10
                                            else ("second_echelon_surge", 513, 5057))
    for d, (fields, units, _) in zip(sorted(home["D"], key=lambda d: d.sector), sorted(orders), strict=True):
        assert list(d[2:12]) == fields[:3] + fields[7:9] + fields[3:7] + [fields[9]]
        assert sorted(units) == sorted(r.uid for r in home["R"] if r.sector == d.sector)
    assert all(r.authority and r.eligible and r.received == r.sector for r in home["R"])
    assert {(r.uid, r.sector) for r in home["R"]} == {(339, 6), (513, 6), (22, 10)}
    assert home["B"][0][2:5] == (843, 291, 571) and home["B"][-1][2:5] == (660, 255, 621)
    plans = [r for r in home["P"] if r.command >= 0]
    assert len(plans) == (22 if s == 10 else 23)
    for p, r in zip(plans, home["A"], strict=True):
        assert r.ok and p.tick < r.tick and (p.command, p.src, p.dst, p.card, p.sourceuid) == r[2:6] + (r.uid,)
    p = plans[5]
    assert (p.tick, p.planner, p.osector, p.otarget, p.outcome) == (11, "oep_tactics", 6, 5057, "oep_accepted")
    assert (p.sourceuid, p.src, p.dst, p.alternatives) == ((202, 4841, 5057, 11) if s == 10 else (592, 4190, 4408, 1))
    attacks = [r for r in home["A"] if r.command == 3 and r.other == 5]
    assert all((r.dst, r.opponent, r.newuid, r.newowner) == (5057, 260, 260, 5) for r in attacks)
    assert [r.uid for r in attacks] == [470, 202, 551, 513]
    assert [r.src for r in attacks] == ([5273, 4841, 5056, 4842] if s == 10 else [5273, 4842, 4841, 5056])
    locations = {r.uid: r.tile for r in home["Y"]}
    assert (locations[339], locations[513]) == ((5055, 4842) if s == 10 else (4625, 5056))
    f, = after["F"]
    assert (f.why, f.turn, f.seat, f.episodes, f.reviews) == ("player", 13, 1, 31, 31)
    assert len(after["B"]) == len(after["N"]) == 31 and all(r.seat != 1 for r in after["B"])
    assert all(0 <= r.nodes <= 96 for r in after["N"]) and sum(r.nodes for r in after["N"]) == f.paid
    assert len(after["A"]) == f.count and f.where == locations[513]
    assert (f.count, f.paid, f.gold, f.ind, f.food) == ((437, 2537, 972, 323, 512) if s == 10
                                                       else (432, 2526, 972, 323, 553))
    assert [(b.seat, b.name) for b in after["B"] if b.seat == 5] == [(5, "ned")]
    replies = [r for r in after["A"] if r.command == 3 and r.seat == 5 and r.other == 1]
    assert [r.opponent for r in replies if r.newuid != r.opponent] == ([] if s == 10 else [202, 632])
    assert [r.opponent for r in replies] == ([513] * 3 + [632] * 3 if s == 10 else [202, 632, 632, 632])
    assert sum(r.other_loss for r in replies if r.opponent == 513) == (82 if s == 10 else 0)
    eng = sum(r.own_loss for r in attacks) + sum(r.other_loss for r in replies)
    ned = sum(r.other_loss for r in attacks) + sum(r.own_loss for r in replies)
    assert (eng, ned) == ((163, 119) if s == 10 else (121, 93))
    print(s, "orders", len(plans), "response", f.count, "bilateral command losses", eng, ned)


def check():
    data = json.loads((here / "roles199.json").read_bytes())
    ref = json.loads((sup / "support198.json").read_bytes())["british"]
    assert (data["source"], data["ready"]) == (ref["source"], ref["ready"]) and ref["winner"] == 5
    pair, orders = portfolio(data, ref)
    for s, side, x in zip((10, 11), data["sides"], pair, strict=True):
        audit(s, side, x, orders, ref)
    (a, b), (c, d) = data["sides"]
    assert a["D"] == c["D"] and a["R"] == c["R"] and a["rng"] == c["rng"]
    assert a["A"][:5] == c["A"][:5] and a["A"][5] != c["A"][5]
    assert all(l != r for l, r in zip(a["states"], c["states"], strict=True))
    assert b["rng"][-1] != d["rng"][-1] and b["F"][0][-1] != d["F"][0][-1]


if __name__ == "__main__":
    check()
