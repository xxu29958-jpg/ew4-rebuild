"""Join every step of the two handovers to orders, actions, waits or advances."""
from collections import Counter, defaultdict
import csv
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Use Python without -O")
here = Path(__file__).resolve().parent


def read(path):
    with path.open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def check(ref=here):
    moves = read(ref / "blocked53-moves.tsv")
    runs = read(ref / "release63-runs.tsv")
    tables = {n: read(here / f"orders64-{n}.tsv") for n in ("reviews", "directives", "followups", "waits")}
    assert [len(t) for t in tables.values()] == [64, 151, 64, 252]
    assert [r["group"] for r in runs] == ["play1", "play2"]
    total = Counter()
    actual = defaultdict(list)
    for i, run in enumerate(runs, 1):
        def rows(name):
            return [x for x in tables[name] if int(x["cycle"]) == i]

        actions = [x for x in moves if x["group"] == run["group"]]
        published_waits = [x for x in actions if x["accepted"] == "-1"]
        actions = [x for x in actions if x["accepted"] == "1"]
        orders = {(s["seat"], s["sector"]): s for s in rows("directives")}
        decisions = {s["seat"]: s for s in rows("reviews")}
        assert len(orders) == len(rows("directives")) == (75, 76)[i-1]
        assert len(decisions) == 32 and list(map(int, decisions)) == list(range(2, 32)) + [0, 1]
        assert sum(int(s["nodes"]) for s in decisions.values()) == int(run["total_nodes"])
        assert max(int(s["nodes"]) for s in decisions.values()) == int(run["peak"]) == 96
        visits = {}
        previous = 0
        for seat, review in decisions.items():
            assert int(review["battle_round"]) == i + int(seat in ("0", "1"))
            begin, end = int(review["tick"]), int(review["advance"])
            assert begin == previous + 1 and end >= begin
            visits[end] = ("advance", seat)
            previous = end
        assert previous == int(run["steps"])
        slots = {}
        for key, s in orders.items():
            assert s["reviewed"] == s["battle_round"] == decisions[key[0]]["battle_round"]
            assert 1 <= int(s["committed"]) <= int(s["reviewed"])
            if s["reserves"] == "-":
                continue
            for u in s["reserves"].split(","):
                assert u and int(u) > 0 and (key[0], u) not in slots
                slots[key[0], u] = key[1]
        assert len(slots) == (47, 59)[i-1]
        assert sum("," in s["reserves"] for s in orders.values()) == (10, 12)[i-1]

        def use(x, field, kind):
            n = int(x[field])
            r = decisions[x["seat"]]
            assert int(r["tick"]) <= n < int(r["advance"]) and n not in visits
            visits[n] = (kind, x["seat"])

        def unit(x):
            return x["seat"], x["unit"]

        def match(x):
            s = orders[x["seat"], x["sector"]]
            assert x["mission"] == s["mission"] and x["target"] == s["target"]
            assert int(x["assigned"]) == int(unit(x) in slots)
            if unit(x) in slots:
                assert slots[unit(x)] == x["sector"]

        commands = {x["tick"]: x for x in actions}
        assert len(commands) == len(actions) == int(run["accepted"])
        links = {}
        parents = set()
        for x in rows("followups"):
            a, b = commands[x["moved"]], commands[x["attacked"]]
            assert a["command"] == "1" and b["command"] == "3"
            assert a["sector"] != "-1" and b["sector"] == "-1"
            assert a["issued"] == x["issued"] and b["issued"] == x["follow"]
            assert int(x["follow"]) == int(x["moved"]) + 1
            assert a["next_followup"] == "3" and b["next_followup"] == "-1"
            assert unit(x) == unit(a) == unit(b)
            assert a["src"] == x["start"] and a["dst"] == x["arrive"] == b["src"]
            assert b["dst"] == x["hit"] and b["opp_id"] == x["opponent"]
            assert a["tick"] not in parents and b["tick"] not in links
            links[b["tick"]] = a
            parents.add(a["tick"])

        active, waiting = defaultdict(list), defaultdict(list)
        count = Counter()
        for x in actions:
            actual[int(decisions[x["seat"]]["battle_round"])].append(x)
            use(x, "issued", "submitted")
            use(x, "tick", "executed")
            assert int(x["issued"]) + 1 == int(x["tick"])
            if x["command"] in ("4", "15"):
                assert x["sector"] == "-1"
                count["other"] += 1
            elif x["tick"] in links:
                count["follow"] += 1
            else:
                assert x["command"] in ("1", "3")
                match(x)
                count["direct"] += 1
                if x["command"] == "1":
                    assert x["uid_match"] == "1"
                    if unit(x) in slots:
                        count["moves"] += 1
                        far = int(x["after"]) >= int(x["before"]) >= 0
                        count["no_gain"] += int(far)
                        count["no_gain_anchor"] += int(far and x["src"] == x["anchor"])
                    if int(x["before"]) <= int(x["after"]) and int(x["closer"]) > 0 and unit(x) in slots:
                        assert x["src"] == x["anchor"]
                        count["alternative"] += 1
                        count["alternative_attack"] += int(x["tick"] in parents)
                if unit(x) in slots:
                    active[unit(x)].append(x)
                    count["assigned_commands"] += 1
        for x in rows("waits"):
            use(x, "tick", "waited")
            match(x)
            assert x["src"] == x["dst"]
            waiting[unit(x)].append(x)
            count["waited"] += 1
            count["explicit"] += int(x["oep"] == "oep_explicit_wait")
        for x in published_waits:
            y, = [e for e in rows("waits") if e["tick"] == x["tick"]]
            assert y["oep"] == "oep_explicit_wait"
            assert all(y[k] == x[k] for k in y.keys() & x.keys())
        assert count["explicit"] == len(published_waits) == int(run["wait"])
        assert set(visits) == set(range(1, int(run["steps"]) + 1))
        for slot in slots:
            if active[slot]:
                count["active_slots"] += 1
            else:
                x, = waiting[slot]
                assert x["src"] == x["anchor"] and int(x["legal"]) >= int(x["closer"])
                assert x["oep"] in ("oep_explicit_wait", "no_cluster_context")
                count["idle_slots"] += 1
                count["idle_explicit"] += int(x["oep"] == "oep_explicit_wait")
                count["idle_at_target"] += int(x["src"] == x["target"])
                count["idle_adjacent"] += int(x["before"] == "1")
                count["idle_closer"] += int(int(x["closer"]) > 0)
                if x["oep"] == "no_cluster_context":
                    assert int(x["before"]) <= 1 and x["closer"] == "0"
        assert (count["direct"], count["follow"], count["other"], count["waited"]) == (
            (132, 36, 38, 108), (142, 28, 52, 144))[i-1]
        assert count["active_slots"] + count["idle_slots"] == len(slots)
        total.update(count)
        print("cycle", i, dict(count))
    assert (total["active_slots"], total["idle_slots"], total["idle_explicit"]) == (86, 20, 14)
    assert (total["direct"], total["follow"], total["assigned_commands"]) == (274, 64, 87)
    assert (total["moves"], total["no_gain"], total["no_gain_anchor"]) == (75, 22, 11)
    assert (total["alternative"], total["alternative_attack"]) == (4, 3)
    assert (total["idle_at_target"], total["idle_adjacent"], total["idle_closer"]) == (3, 8, 10)
    assert (total["explicit"], total["waited"]) == (84, 252)
    print("all", dict(total))
    assert set(actual) == {1, 2, 3}
    for n in sorted(actual):
        group = actual[n]
        directed = defaultdict(set)
        fights = [x for x in group if x["command"] == "3"]
        related = 0
        for x in fights:
            a, b = x["seat"], x["opp_country"]
            actors = {x["unit"], x["opp_id"]}
            related += int(bool(actors & directed.get((a, b), set())))
            directed[b, a].update(actors)
        both = sum((a, b) in directed for b, a in directed) // 2
        record = len(group), len(fights), both, related
        assert record == [(172, 43, 8, 14), (223, 54, 13, 18), (33, 9, 0, 0)][n-1]
        print("battle round", n, record)


if __name__ == "__main__":
    check(Path(sys.argv[1]) if len(sys.argv) == 2 else here)
