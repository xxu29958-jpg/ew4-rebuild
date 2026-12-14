"""Audit the archived 96-node panel with the portable paired-decision routines. No game runs."""
import csv
from collections import Counter, defaultdict
from dataclasses import replace
from hashlib import sha256
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from strategy_lab.competition import Decision, Entry, compare, lost_draws


def equal(actual, expected):
    if actual != expected:
        raise ValueError((actual, expected))


def table(name, digest):
    path = HERE / f"budget96-{name}.tsv"
    equal(sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest(), digest)
    with path.open(encoding="utf-8", newline="") as src:
        return list(csv.DictReader(src, delimiter="\t"))


def decision(case, rows):
    # Phase counts are repeated for every candidate. Check agreement before using them once.
    fields = ("screen", "contender", "final", "finalists", "draws")
    shared = {tuple(int(row[k]) for k in fields) for row in rows}
    equal(len(shared), 1)
    screen, deep, final, seats, draws = shared.pop()
    equal({row["legal"] for row in rows}, {"1"})
    entries = tuple(Entry(r["directives"], int(r["stage"]), int(r["visits"]), int(r["nodes"]),
                          r["winner"] == "1", r["surge"] == "1") for r in rows)
    return Decision(case, 96, (screen, deep, final), seats, draws, entries)


def examples(panel):
    groups = defaultdict(list)
    for r in table("abc", "ca171d4f8cc836bed1a1d3d0a1a11bb5bbb9ed869980248728ceaf50e21ad06e"):
        groups[(r["case"], r["branch"]), r["U"]].append(r)
    equal(len(groups), 12)
    tracked = "1,0,37,95,85,30,0,1,1,-1:1,|2,0,37,82,55,20,0,1,1,-1:2,6,3,"
    other = "1,0,37,92,85,28,0,1,1,-1:1,6,|2,0,37,88,80,26,0,1,1,-1:2,3,"
    for key in sorted({key for key, _ in groups}):
        case, branch = key
        a, b = (decision(key, groups[key, arm]) for arm in ("0", "1"))
        result = compare(a, b)
        equal((result.removed, result.added, result.optional_won), (set(), set(), False))
        prefix = {"b57d56a": "before", "production": "after"}[branch]
        for field, value in (("stage_loss", bool(result.demoted)), ("visits_changed", bool(result.changed_visits)),
                             ("directives_changed", result.changed_choice), ("nodes_G", sum(a.spent)),
                             ("nodes_GU", sum(b.spent))):
            equal(int(value), int(panel[case][prefix + "_" + field]))
        if case != "2 2 1 15 160 60 1":
            continue
        old = branch == "b57d56a"
        equal(result.demoted, {tracked} if old else set())
        for arm, d in (("0", a), ("1", b)):
            displaced = arm == "1" and old
            expected = (12, 27, 45) if arm == "0" else (13, 31, 52 if old else 45)
            equal((d.spent, d.finalists, d.shared_draws), (expected, 2 if displaced else 3, 2))
            equal(d.winner.key, other if displaced else tracked)
            rows = {r["directives"]: r for r in groups[key, arm]}
            equal(int(rows[d.winner.key]["score"]), 381 if displaced else 387)
            equal(int(rows[tracked]["score"]), 393 if displaced else 387)
            print(branch, "1" + arm, d.spent, sum(d.spent), d.finalists, d.shared_draws,
                  "winner", rows[d.winner.key]["id"], "tracked", rows[tracked]["id"], rows[tracked]["stage"])
    for make_bad in (lambda: replace(a, entries=a.entries + (a.entries[0],), budget=999,
                                     spent=(sum(a.spent) + a.entries[0].cost,)),
                     lambda: replace(a, budget=sum(a.spent) - 1),
                     lambda: replace(a, spent=(sum(a.spent) - 1,)),
                     lambda: compare(a, replace(b, case="mismatched")),
                     lambda: compare(a, replace(b, budget=97))):
        try:
            make_bad()
        except ValueError:
            continue
        raise RuntimeError("invalid decision accepted")


def main():
    rows = table("panel", "495ac39048aa8ef72e081c8d1a2d5dc86f19029179a35add406a95c05ab1b9a8")
    panel = {r["case"]: r for r in rows}
    equal((len(rows), len(panel)), (2304, 2304))
    examples(panel)
    groups = Counter()
    for r in rows:
        def pair(k):
            return tuple(int(r[v + "_" + k]) for v in ("before", "after"))
        equal(pair("matched_replay"), (1, 1))
        equal(all(0 < n <= 96 for k in ("nodes_G", "nodes_GU") for n in pair(k)), True)
        seats = int(r["finalists11"]) - int(r["finalists10"])
        loss = int(r["common_draws10"]) - int(r["common_draws11"])
        groups[pair("u_won"), pair("stage_loss"), pair("directives_changed"),
               pair("orders_changed"), int(r["u_stage"]), seats, loss] += 1
        if r["fixture"] == "C-panel":
            equal((pair("u_won"), int(r["u_stage"]), seats, loss), ((0, 0), 2, 0, 0))
    equal(sum(r["fixture"] == "C-panel" for r in rows), 2)
    equal(len(groups), 15)
    equal(sum(n for k, n in groups.items() if k[0] == (1, 1)), 71)
    common = {k: n for k, n in groups.items() if k[0] == (0, 0)}
    equal(sum(common.values()), 2233)
    totals = [tuple(sum(n * k[field][v] for k, n in common.items()) for v in (0, 1)) for field in (1, 2, 3)]
    equal(totals, [(217, 0), (12, 0), (0, 0)])
    cross = lost_draws((*k[-3:], n) for k, n in common.items())
    equal(cross, {(2, 0, 1): 207, (3, 1, 1): 120, (3, 1, 2): 13})
    missing = sum(k[2] * n for k, n in cross.items())
    equal((sum(cross.values()), missing), (340, 353))
    print("common losses", sum(common.values()), "stage/plan/order", totals,
          "fewer common draws", dict(cross), "pairs", sum(cross.values()), "draws", missing)


if __name__ == "__main__":
    main()
