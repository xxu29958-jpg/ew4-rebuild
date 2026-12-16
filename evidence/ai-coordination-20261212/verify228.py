"""Check the decision-local receipts. No game states, network or replay needed."""

from collections import Counter
from pathlib import Path
import json
import math
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools"))
from strategy_lab.competition import ScoredPool, crossed_values

if not __debug__:
    raise RuntimeError("assertions required")


def rounded(x):
    return (1 if x >= 0 else -1) * math.floor(abs(x) + 0.5)


def audit(k, d):
    before, after = d["result"]
    assert before[1] != after[1] and before[2] == after[2] == "1"
    orders = [tuple(t) for t in d["orders"]]
    data = d["scored"]
    assert len(orders) == len(data) == len(set(orders))
    for a, b in data:
        assert a[1] == b[1]
        for score, first, response, followup, has2, has3, total, potential in (a, b):
            assert has2 == has3 == 1 and not potential
            assert score == total == first + rounded(0.85 * response) + rounded(0.45 * followup)

    def pool(i):
        own = tuple(dict.fromkeys(d["paid_list"][i] + [d["selected"][i]]))
        assert all(type(x) is int and 0 <= x < len(data) for x in own)
        assert data[d["selected"][i]][i] == d["result"][i][0]
        return ScoredPool(
            (k, tuple(d["menu"][i]), 96), tuple(orders[j] for j in own), orders[d["selected"][i]]
        )

    values = crossed_values(
        pool(0), pool(1), [(order, a[0], b[0]) for order, (a, b) in zip(orders, data, strict=True)]
    )
    assert values.regrets == (0, 0) and values.selected_change == after[0][0] - before[0][0]
    assert len(d["changes"]) == 1
    role, _, age, _, prior, reset, used, category = d["changes"][0]
    assert role == 2 and age == 2 and prior == 3 and reset == used == 2 and category == 3
    routes = {}
    for goal, actual, cap, path in d["routes"]:
        assert actual == reset and cap in (-1, prior)
        if path != "-":
            assert int(path.split(",")[-1]) == goal
        routes.setdefault(goal, {})[cap] = path != "-"
    assert len(routes) == 2 and all(a[prior] for a in routes.values())
    assert sum(a[-1] for a in routes.values()) == 1
    for i, trace in enumerate(d["observed"]):
        seat, uid, verb, src, dst = trace["own"][0][:5]
        cmd = [int(x) for x in d["result"][i][1].split(",")]
        assert d["result"][i][3] == uid and cmd[:4] == [verb, seat, src, dst]
        assert trace["nodes"] <= 96 and trace["accepted"] >= len(trace["own"]) > 0
        assert trace["steps"] >= trace["accepted"] * 2
        assert all(t[5] == seat and t[2] == 3 for t in trace["against"])
    if not d["first"]:
        assert d["prefix"] == 12 and d["seen_first"] == [[True, False], [False, True]]
        assert all(data[j][0] == data[j][1] for j in d["selected"])
    return values


def verify(r):
    assert (r["eligible"], r["tactics"], r["projections"]) == (835, 353, 179)
    assert r["seen"]["minus"] == r["seen"]["iso"] == r["seen"]["count"] == 1008
    assert r["seen"]["gear"] == r["seen"]["plus"] == 0
    ids = Counter()
    s = Counter()
    effects = []
    for i, d in enumerate(r["cases"]):
        s["cases"] += 1
        assert d["menu"][0] == d["menu"][1]
        s["actions"] += d["menu"][0][0]
        if d["changes"]:
            s["relevant"] += 1
        for role, uid, age, now, prior, reset, used, category in d["changes"]:
            assert age >= 2 and prior > reset and now >= 0
            assert used == (reset if role == 2 else prior)
            ids[role] += 1
        if not d["changes"]:
            assert all(d[t] for t in ("first", "paid", "search_rng", "settled_rng", "plan", "end"))
            assert d["result"][0] == d["result"][1]
        for key in ("first", "paid", "search_rng", "settled_rng", "plan", "end"):
            s[key] += not d[key]
        if "observed" in d:
            v = audit(i, d)
            effects.append((v.selected, v.revaluation, v.support_change, v.interaction))
            s["policies"] += len(d["scored"])
            s["later"] += d["observed"][0]["later"] != d["observed"][1]["later"]
            for a in d["observed"]:
                for key in ("accepted", "steps", "national"):
                    s[key] += a[key]
        else:
            assert d["result"][0][1] == d["result"][1][1]
        for uid, x, y, actions in d.get("own_end", []):
            if y is None:
                assert actions[-1][1] == uid and actions[-1][2] == 3 and actions[-1][7] == x[-1]
                s["lost_unit"] += 1
            else:
                assert y[1] == (0 if y[2] >= 0 else min(4, x[1] + 1))
                s["continued"] += int(y[1] > 0)
                s["restored"] += int(y[1] == 0)
                s["same_refresh"] += int(x[4] == y[4])
    assert ids == {1: 10, 2: 30, 3: 9}
    assert [s[i] for i in ["cases", "actions", "relevant", "accepted", "steps", "policies", "later"]] == [
        41,
        1254,
        29,
        1915,
        5280,
        52,
        4,
    ]
    assert [s[i] for i in ["continued", "restored", "lost_unit", "same_refresh"]] == [15, 3, 1, 4]
    assert sorted(x[2] for x in effects) == [-23, -12, -5, 0, 0, 0]
    assert len(r["held"]) == 8
    for (
        actor,
        side,
        initial,
        round_no,
        physical,
        tile,
        hp,
        age,
        fixed,
        restore,
        continuing,
        cost,
        at_open,
        budget,
        after,
    ) in r["held"]:
        assert initial < side and not physical and age == at_open == 2 and budget == fixed == 2
        assert tile >= 0 and hp == after > 0 and cost < 0 and restore == 3 and continuing == 1
    query = {}
    orders = [[], []]
    for typ, a, b, *v in r["paired"]:
        if typ == "query":
            query[int(a), int(b)] = v[0]
        else:
            assert typ == "settled"
            uid, src, dst, status, path = v
            assert status == "0" and path.split(",")[0] == src and path.split(",")[-1] == dst
            orders[int(a)].append(int(uid))
            if len(orders[int(a)]) > 1:
                assert path == query[int(uid), 1]
    assert orders == [[162, 130, 131], [162, 131, 130]]
    assert len(r["vacancies"]) == 4
    for uid, src, dst, real, nominal, left, blocking, clipped, path in r["vacancies"]:
        assert path == query[uid, int(left >= 0)] and not clipped and nominal == real
        assert (left < 0) == (path == "-") and left in (-1, 21771)
        if left >= 0:
            assert blocking == 162
    print(dict(s))
    print(effects)


if __name__ == "__main__":
    verify(json.loads(Path(__file__).with_name("phase228.json").read_text("utf8")))
