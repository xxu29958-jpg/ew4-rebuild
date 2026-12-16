"""Reconcile the paired schedule with archived visits, uncapped tails and order records."""

import sys
from pathlib import Path
from collections import Counter, defaultdict
import json

if not __debug__:
    raise RuntimeError("enable assertions")
local = Path(__file__).resolve().parent
folder = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else local
sys.path[:0] = [str(folder), str(folder.parents[1] / "tools")]
from strategy_lab.visits import Visit, check_tree_reuse
from strategy_lab.competition import Decision, Entry
from late203 import questions, read, attach, result

archive, truth, tracks, closed, tasks = questions(folder, folder)
attach(archive, truth, tracks, tasks, read(folder, "extra203"))
obs = {tuple(key): (n, p, t, r) for key, n, p, t, r in read(folder, "visits204")}
states = {x.idx: x for x in archive.both}


def get(idx):
    x = states[idx]
    if idx in tracks:
        _, q, series = tracks[idx]
        path = [r for _, r in series]
        n, pending, last, table = obs.get(idx, (len(x.path), 0, path[-1], q["offers"]))
        assert n == len(x.path) and last[:5] == path[-1][:5]
        path[-1] = last
        (winner,) = [i for i, *_, w in table if w]
        market = {i: [p, u, h, g] for i, p, u, h, g, w in table}
    else:
        path = x.path
        market = x.market
        winner = x.winner
        pending = 0
    assert len(path) >= len(x.path)
    return x, winner, market, path, pending


data = {i: get(i) for i in states}


def norm(r):
    return [*r, *([0] if len(r) == 18 else [])]


def winners(table):
    return next(a[0] for a in table if a[-1])


def standard(idx):
    x, w, m, r, p = data[idx]
    return (
        [[i, *m[i], int(i == w)] for i in m],
        [norm(y) for y in r],
        [[int(n >= len(x.path)), p if n + 1 == len(r) else 0, 0] for n in range(len(r))],
    )


def parse(idx, package):
    table, path, flags = package
    x = states[idx]
    assert [row[0] for row in table] == list(x.market)
    assert all(row[-1] in (0, 1) for row in table)
    entries = tuple(
        Entry(i, 3 if h == 4 else 2 if v else 1, v, p, bool(w), i == 8) for i, p, v, h, g, w in table
    )
    d = Decision(
        idx, 96, (len(entries), 0, path[-1][3] - len(entries)), sum(e.visits > 0 for e in entries), 0, entries
    )
    values = defaultdict(list)
    depth = Counter({i: 1 for i in x.market})
    visits = []
    for row, (additional, pending, hits) in zip(path, flags, strict=True):
        i, t, b, k, cap, v, ok, h, cut, *s = row
        assert len(s) == 10 and all(z in (0, 1) for z in (ok, cut, additional))
        visits.append(
            Visit(
                i,
                t,
                b,
                cap,
                k,
                v,
                bool(ok),
                h,
                bool(cut),
                tuple(s[:3]),
                tuple(s[3:6]),
                tuple(s[6:9]),
                s[-1],
                bool(additional),
                pending,
                hits,
            )
        )
        if ok:
            depth[i] = max(depth[i], h)
            values[i].append(v)
    scores = {i: x.value(i, z) for i, z in values.items() if z}
    for i, p, v, h, g, w in table:
        assert (v, h) == (len(values[i]), depth[i])
        assert g == (scores[i] if v else x.weights[i][4] - x.weights[i][2])
    assert d.winner.key == x.select(scores)
    return d, visits


def actions(idx, tables):
    # Each arm reproduces the corresponding state in a previous pair,
    # including the handover save. Never splice across unequal states.
    from ops205 import histories, losses

    earlier = next(g for k, g in read(folder, "orders205")["groups"] if tuple(k) == idx)
    later = next(g[-1][1][1] for g in read(folder, "orders201")["groups"] if tuple(g[:3]) == idx)
    history = dict(histories())[idx][::-1]
    new = read(local, "moves225")
    assert new[0]["I"] == new[1]["I"]
    rng = [[r for r in b["Z"] if len(r) == 2] for b in new]
    assert next(t for (t, a), (_, b) in zip(*rng) if a != b) == 18
    assert [r[1:] for r in new[0]["B"]] == [r[1:] for r in new[1]["B"]]
    for bundle, stored, table, (winner, home, away) in zip(
        new, (earlier, later), tables, history, strict=True
    ):
        assert winner == winners(table)
        ticks = [v for v in bundle["Z"] if len(v) == 2]
        assert [v[0] for v in ticks] == list(range(1, bundle["F"][0][0]))
        assert all(len(v) == 64 and int(v, 16) >= 0 for t, v in ticks)
        bundle["Z"] = [v for v in bundle["Z"] if len(v) > 2]
        bundle["U"] = [v[1:] for v in bundle["U"]]
        assert set(bundle) == set(stored) | {"Q", "X"}
        for k, rows in stored.items():
            assert [[str(v) for v in row] for row in rows] == [[str(v) for v in row] for row in bundle[k]]
        for j, (row, obs) in enumerate(zip(table, bundle["Q"], strict=True)):
            assert int(obs[1]) == j and int(obs[2]) == 1
            assert list(map(int, obs[4:9])) == row[1:]
        assert len(bundle["X"]) == 1
        assert home["F"][0].digest == bundle["F"][0][-2]
        assert int(bundle["F"][0][6]) == 0 and int(bundle["F"][0][5]) == len(home["A"])
        stop = away["F"][0]
        print(
            "root",
            winner,
            "commands",
            len(home["A"]),
            len(away["A"]),
            "exchanges",
            losses(home, away),
            "resources",
            stop.gold,
            stop.ind,
            stop.food,
        )


def review():
    observed = {}
    for line in (local / "visits225.jsonl").read_text(encoding="utf8").splitlines():
        key, *columns = json.loads(line)
        assert tuple(key) not in observed
        observed[tuple(key)] = columns
    assert len(observed) == 55 and observed.keys() <= states.keys()
    diff = []
    overall = Counter()
    active = Counter()
    layers = Counter()
    audits = Counter()
    outcomes = {}
    for idx in states:
        before = standard(idx)
        after = observed.get(idx, (*before, []))
        a, left = parse(idx, before)
        b, right = parse(idx, after[:3])
        stats = check_tree_reuse(a, left, b, right)
        records = iter(after[-1])
        for v in right:
            for _ in range(v.reused_steps):
                cursor, sector, action, virtual, base, score = next(records)
                assert v.before < cursor <= v.before + 1 + v.spent[0] + v.reused_steps
                assert sector >= 0 and virtual in (0, 1)
                assert type(base) is int and type(score) is int
                audits[action] += 1
        assert next(records, None) is None
        assert [y[0] for y in after[0]] == [y[0] for y in before[0]]
        for old, new in zip(before[0], after[0], strict=True):
            assert old[2] <= new[2] and old[3] <= new[3]
        if stats["completed"]:
            item = after[1][len(left) - 1]
            assert result(item) == truth[tracks[idx][2][-1][0]]
            layers[left[-1].pending_layer] += 1
        if stats["switched"]:
            diff.append((idx, a.winner.key, b.winner.key))
        stats.update(
            sides=1,
            original=sum(x.accepted for x in left),
            censored=bool(left[-1].pending_layer),
            paid=sum(a.spent),
            new_paid=sum(b.spent),
            score_changes=sum(x[4] != y[4] for x, y in zip(before[0], after[0], strict=True)),
        )
        if stats["saved"]:
            assert idx[-1] == 11
            active.update(stats)
        overall.update(stats)
        outcomes[idx] = (before[0], after[0])
    print("all", overall)
    print("with reads", active)
    print("audits", audits, "completed", layers, "switch", diff)
    assert [
        active[key] for key in ("sides", "saved", "added", "completed", "votes", "score_changes", "switched")
    ] == [43, 84, 15, 7, 7, 7, 1]
    assert audits == dict(counterattack=72, cut_supply=12) and layers == {2: 1, 4: 6}
    assert diff == [((2, 3847, 11), 1, 8)]
    actions(diff[0][0], outcomes[diff[0][0]])
    for step in (0, 1):
        t = Counter()
        for j, m, z in states:
            if z != 10:
                continue
            x, y = outcomes[j, m, 10][step], outcomes[j, m, 11][step]
            assert [v[0] for v in x] == [v[0] for v in y if v[0] != 8]
            t.update(pairs=1, probes=winners(y) == 8, other=winners(y) != 8 and winners(x) != winners(y))
            for p, q in zip(x, (t for t in y if t[0] != 8), strict=True):
                gap = p[2] - q[2]
                t.update(
                    positions=1,
                    gaps=gap > 0,
                    shortfall=max(gap, 0),
                    reverse=max(-gap, 0),
                    lost=bool(p[2] and not q[2]),
                    shallower=p[3] > q[3],
                )
        keys = "positions", "shortfall", "gaps", "reverse", "lost", "shallower", "probes", "other"
        assert (
            tuple(t[k] for k in keys)
            == ((924, 264, 159, 12, 0, 0, 23, 9), (924, 260, 156, 12, 0, 0, 24, 8))[step]
        )
        print("after" if step else "before", t)


if __name__ == "__main__":
    review()
