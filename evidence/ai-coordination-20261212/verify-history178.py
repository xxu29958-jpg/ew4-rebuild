"""Offline verification of paired accounting, winner evidence and command windows."""
from collections import Counter
from pathlib import Path
from statistics import median
import json
import sys

if not __debug__:
    raise RuntimeError("keep assertions enabled")
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.competition import Decision, Entry, compare
from strategy_lab.visits import Visit, ledger, compare_visits


def read(name):
    return json.loads((here / name).read_text(encoding="utf8"))


def roots(raw):
    result = {}
    for pos, seen, seat, mask, side, total, screen, end, finalists, roster, trials, visits in raw:
        assert mask.bit_count() == 7 and side in (10, 11) and screen == len(roster) == 7 + (side == 11)
        assert screen + end == total <= 96
        keys = [r[0] for r in roster]
        assert keys == [i for i in range(13) if (i == 8 and side == 11)
                        or i != 8 and mask & (1 << (i - (i > 8)))]
        rows = tuple(Entry(i, 3 if depth == 4 else 2 if v else 1, v, paid, bool(w), i == 8)
                     for i, paid, v, depth, score, w in roster)
        d = Decision((pos, seen, seat, mask), 96, (screen, 0, end), finalists, 0, rows)
        assert max(r[4] for r in roster if r[2]) == next(r[4] for r in roster if r[5])
        trail = []
        for event, obs in zip(trials, visits, strict=True):
            idx, draw, start, finish, limit, value, valid = event
            a, b, depth, cut, *tail = obs
            assert (idx, draw) == (a, b) and 0 <= idx < len(roster)
            assert valid in (0, 1) and cut in (0, 1)
            trail.append(Visit(keys[idx], draw, start, limit, finish, value, bool(valid), depth, bool(cut),
                               tuple(tail[:3]), tuple(tail[3:6]), tuple(tail[6:])))
        by_draw = ledger(d, trail)
        for i, _, _, depth, _, _ in roster:
            eligible = [v.depth for v in trail if v.root == i and v.accepted]
            assert depth == max(eligible, default=1)
        result[pos, mask, side] = d, by_draw, roster
    assert len(raw) == len(result) == 264
    return result


def compare_sides(table):
    r = Counter()
    changes = set()
    for (pos, mask, side), (a, left, _) in table.items():
        if side == 11:
            continue
        b, right, _ = table[pos, mask, 11]
        counts = compare_visits(a, left.values(), b, right.values())
        op = compare(a, b)
        assert not op.added and not op.removed
        assert not any(e.visits and not h.visits for e, h in
                       zip(a.entries, (h for h in b.entries if not h.optional), strict=True))
        r.update(counts)
        flip = op.changed_choice and not op.optional_won
        r.update(dict(pairs=bool(op.demoted), lost=len(op.demoted), different=flip,
                      overlap=bool(op.demoted) and flip, won=op.optional_won))
        if pos.endswith("r15_s14957") and flip:
            changes.add(mask)
    return r, changes


def narrow(raw):
    old, new = map(roots, raw)
    assert old.keys() == new.keys()
    gains = Counter()
    for key, (d, left, _) in old.items():
        e, right, _ = new[key]
        assert d.case == e.case
        for a, b in zip(d.entries, e.entries, strict=True):
            assert a.key == b.key and a.visits <= b.visits and a.stage <= b.stage
            gains[key[-1]] += b.stage == 3 and a.stage < 3
        for k in left.keys() & right.keys():
            assert not left[k].accepted or right[k].accepted
    assert gains == {10: 12, 11: 27}
    metrics = "pairs lost different overlap won matched valid lost_valid new_cut fewer_replies changed_return".split()
    selected = set()
    for table, counts in ((old, [21, 25, 14, 7, 25, 1066, 1064, 0, 44, 47, 110]),
                          (new, [11, 12, 12, 4, 21, 1149, 1143, 4, 38, 35, 114])):
        audit, changed = compare_sides(table)
        assert [audit[n] for n in metrics] == counts
        selected |= changed
    pos = next(k for k, _, _ in old if k.endswith("r15_s14957"))
    for side, choices, value, score, reply in ((10, 4, 1201, 1209, 52), (11, 1, 1228, 1236, 5)):
        _, u, roster = old[pos, 127, side]
        v = u[5, 6]
        assert (v.depth, v.choices[0], v.value, v.keys[0]) == (3, choices, value, reply)
        assert next(r[4] for r in roster if r[0] == 5) == score
    return pos, sorted(selected), (old, new)


def windows(info, case):
    pos, selected, matrices = case
    assert info["masks"] == selected == [127, 254, 508, 1016, 2111, 3103]
    keys = [[m[pos, k, s][0].winner.key for k in selected for s in (10, 11)] for m in matrices]
    assert keys == [[0, 5, 7, 5, 6, 5, 7, 7, 0, 5, 0, 0], [4, 0, 7, 7, 7, 6, 4, 7, 4, 0, 0, 4]]
    groups = {int(k): v for k, v in info["by_plan"].items()}
    assert set(groups) == set(keys[0]+keys[1]) and len({v["start"] for v in groups.values()}) == 1
    assert len({v["end"][0] for v in groups.values()}) == 5
    for slot, facts in groups.items():
        home, out = facts["home"], facts["respond"]
        assert all(t[4] for t in home) and facts["next"][:4] == ["player", 16, 1, 31]
        attacks = [t for t in home if t[0] in (3, 10)]
        returns = [t for t in out if t[8] == 1 and t[2] in (3, 10)]
        loss = sum(t[12] for t in attacks) + sum(t[14] for t in returns)
        caused = sum(t[13] for t in attacks) + sum(t[13] for t in returns)
        initial = [t for t in home if t[2] == 5057]
        replies = [t for t in out if t[4] == 5057]
        assert facts["names"]["5"] == "ned"
        target = next(d[2] for d in facts["orders"] if d[0] == 6)
        assert [len(home), len(attacks), len(returns), loss, caused, target, facts["next"][9]] == {
            0: [36, 5, 8, 229, 125, 5057, 1], 4: [41, 8, 10, 265, 216, 5057, 1],
            5: [35, 2, 8, 248, 68, 5701, 5], 6: [34, 3, 6, 158, 88, 5918, 5],
            7: [39, 7, 10, 263, 264, 5057, 1]}[slot]
        if slot == 6:
            assert [t[0] for t in initial] == [3, 3, 3] and initial[-1][9] == 0
            assert [(t[1], t[2], t[10]) for t in replies] == [(5, 4, 748)]
        if slot in (0, 4, 7):
            assert [t[0] for t in initial] == [3, 3, 3, 3, 1]
            assert initial[-1][5] == 599 and len(replies) == (slot != 7)
            assert all((t[1], t[2], t[7]) == (5, 3, 599) for t in replies)


def whole(data):
    rows, proofs, changes = (data[k] for k in ("rows", "lookups", "changes"))
    assert len(rows) == len({r[0] for r in rows}) == 445
    assert [sum(r[i] for r in rows) for i in range(1, 7)] == [438, 191, 112, 1, 0, 7]
    assert len(proofs) == 4039 and len({tuple(q[:5]) for q in proofs}) == 3180
    touched = {q[0] for q in proofs}
    assert len(touched) == 245
    assert all(rows[i][1] and n > 0 and j >= 0 and 0 <= used <= cap <= 96 and need in range(4)
               for i, n, j, t, need, used, cap in proofs)
    assert set(map(int, changes)) == {i for i, r in enumerate(rows) if r[7][5] != r[8][5]}
    for i, r in enumerate(rows):
        a, b = r[7:]
        if r[2]:
            assert i in touched
        else:
            assert a == b
        assert a[1:3] == b[1:3] and a[10] == b[10] and a[4] <= b[4]
        for x in (a, b):
            assert 0 < x[0] == sum(x[1:4]) <= 96 and 0 <= x[8] <= x[0]
            assert 0 <= x[6] <= x[9] and 0 <= x[7] <= x[9]
            assert bool(x[9]) != bool(x[4])
            if x[4]:
                assert x[5] in x[10]
    assert Counter(r[8][4]-r[7][4] for r in rows) == {0: 364, 1: 78, 2: 3}
    for version, totals in zip((7, 8), ([36551, 1257, 2173, 35, 472, 2734], [36450, 1341, 2294, 32, 350, 2860])):
        assert [sum(x[version][i] for x in rows) for i in (0, 4, 6, 7, 8, 9)] == totals
    before, extra = 0, 0
    assert len(data["trees"]) == 152
    for index, pair in data["trees"].items():
        record = rows[int(index)]
        paths = []
        for x, events in zip(record[7:], pair, strict=True):
            entries = {(i, j): (depth, cut, responses) for i, j, depth, cut, responses in events}
            assert len(entries) == x[9] == len(events)
            assert sum(c for d, c, n in entries.values()) == x[7]
            assert sum(d == 4 for d, c, n in entries.values()) == x[6]
            paths.append(entries)
        left, right = paths
        assert left.keys() <= right.keys()
        for key, (depth, cut, count) in left.items():
            d, c, n = right[key]
            assert d >= depth and c <= cut and n >= count
        before += len(left)
        extra += sum(right[k][1] for k in right.keys() - left.keys())
    assert (before, extra) == (2734, 4)
    runtime = data["runtime"]
    assert len(runtime["cases"]) == len(set(runtime["cases"])) == 24
    assert len(runtime["closed"]) == 11 and sum(a[1] for a in runtime["closed"]) == 1055
    for batch in runtime["bench"]:
        assert len(batch) == 4 and all(len(v) == 24 and m > 0 for v, m in batch)
        ms = sorted(x / 1e6 for v, m in batch for x in v)
        assert ms[0] > 0
        print("ms median, p95, peak bytes", median(ms), ms[(len(ms)*95-1)//100], max(m for v, m in batch))
    assert [sum(len(d["options"][n]["home"]) for d in changes.values()) for n in (0, 1)] == [35, 37]
    assert [sum(d["options"][n]["next"][4] for d in changes.values()) for n in (0, 1)] == [880, 881]
    for k, change in changes.items():
        left, right = change["options"]
        assert left["first"][2:5] == right["first"][2:5] and not change["tasks"]
        assert (left["first"][0] != right["first"][0]) == (k == "392")
        assert (left["home"] != right["home"]) == (k in {"392", "407"})
        assert (left["subsequent"] != right["subsequent"]) == (k == "407")
        assert left["plans"] == right["plans"]
        for i, side in enumerate((left, right)):
            assert side["next"][0] == "player" and side["first"][1] == "1"
            assert side["leading"][0] == rows[int(k)][7+i][5]
            assert all(t[4] == 1 for t in side["home"])
            assert side["numbers"] and len(side["numbers"]) == len(set(x[0] for x in side["numbers"]))
            assert sum(t[10] for t in side["orders"]) == len(side["reserves"])
    us = changes["392"]["options"]
    assert [(s["leading"][-1], s["home"][0][2], s["home"][0][17]) for s in us] == [
        (16650, 15794, 60), (14294, 12993, 60)]
    assert [[x[7] for x in s["numbers"] if x[0] in (2, 4)] for s in us] == [[453, 453], [454, 453]]
    eg = changes["407"]
    assert eg["orders"] == [30] and eg["settlements"] == [28, 29, 30]
    for s, stats in zip(eg["options"], ([15900, 85, 85], [15039, 55, 62])):
        assert [s["leading"][-1], *[sum(t[j] for t in s["home"]) for j in (12, 13)]] == stats
        assert not s["incoming"]


def wide(rows):
    before = {m: pair[-2:] for m, *pair in read("pressure175.json")["pairs"]}
    after = {m: arms for m, *arms in rows}
    assert len(rows) == len(after) == len(before) == 507 and before.keys() == after.keys()
    pool = [m for m in after if m.bit_count() == 8]
    assert len(pool) == 495
    for table, cost, waste, fewer in [(before, 85940, 125, 5), (after, 80635, 0, 0)]:
        arms = [a for m in pool for a in table[m]]
        assert all(0 < a[0] <= 96 and a[2].bit_count() == 2 for a in arms)
        assert sum(a[0] for a in arms) == cost and sum(a[4] for a in arms) == waste
        for m in pool:
            a, b = table[m]
            assert a[5] == b[5] != 8 and not a[2] & ~b[2] and not a[1] & ~b[1]
        assert sum(table[m][0][3] > table[m][1][3] for m in pool) == fewer
    assert all(a[3] == 2 for m in pool for a in after[m])


if __name__ == "__main__":
    common = read("history178.json")
    whole(common)
    wide(common["british"])
    windows(read("turns179.json"), narrow(read("tree179.json")))
    print("445 decisions, 495 panel pairs, 132 tree pairs, 7 live switches, 5 conditional handoffs")
