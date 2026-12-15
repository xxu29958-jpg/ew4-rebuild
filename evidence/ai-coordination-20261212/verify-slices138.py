"""Verify one-pass bounds, observed costs and the published handover projections."""
from pathlib import Path
from collections import defaultdict
import hashlib
import csv
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.slices import minimax_gap, simulate


def table(suffix, digest):
    data = (here / ("slices138" + suffix + ".tsv")).read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("projection hash mismatch")
    return list(csv.DictReader(data.decode("ascii").splitlines(), delimiter="\t"))


def require(ok):
    if not ok:
        raise ValueError("inconsistent pass or handover")


def num(row, fields):
    return tuple(int(row[x]) for x in fields.split())


def check():
    domain = 0
    for n in range(1, 9):
        for b in range(3 * n, 97):
            domain += 1
            gap = minimax_gap(n, b)
            # Generate a lower-bound adversary for gap - 1, exact completions
            # before the first failure, then a long job followed by unit jobs.
            if not gap:
                require(n == 1)
                continue
            prefix = []
            for i in range(n):
                f = n - 1 - i
                q = next(x for x in range(b, 0, -1) if x + sum(min(x, y) for y in prefix) + f <= b)
                floor = max(3, q - gap + 1)
                if floor > b - sum(prefix) - 3 * f:
                    require(q - (b - sum(prefix) - 3 * f) >= gap)
                    break
                prefix.append(floor)
            else:
                raise ValueError("missing adversary")
            for method in ("paid", "certified"):
                case = simulate([b + 1] + [1] * (n - 1), b, policy=method)
                require(case.gap == gap)
    require(domain == 668)
    rows = table("", "f5eae4e79daff76879bfa91776be3ddf7e3581026b73d6ea72888ba5ee1ee7a0")
    ends = table("-ends", "96420b4f29e9e2e54d0a3698e523d66d25167c3ba3e86e0bfc5589fdddaa93b7")
    orders = table("-actions", "01b98801bba56ca6dd17b48ee5f1d68781c856b0a6011716808e026f7c742f48")
    require((len(rows), len(ends), len(orders)) == (8, 35, 180))
    for k in rows:
        n = int(k["cases"])
        require(int(k["used"]) <= n * 96 and int(k["seenU"]) == n)
        require(num(k, "zero lostinc lostincU") == (0, 0, 0))
        if k["split"] == "hidden":
            require(n == 264 and int(k["drop"]) == 56 + int(k["new_drops"]) - int(k["saved"]))
            require(int(k["hits"]) == 1237 + int(k["increased"]) - int(k["reduced"]))
    keyed = {(r["case"], r["policy"]): r for r in ends}
    require(len(keyed) == 35)
    for (case, policy), r in keyed.items():
        require(1 <= int(r["used"]) <= 96 and int(r["splash"]) == 0)
        if policy == "certified":
            require(dict(r, policy="paid") == keyed[case, "paid"])
        if case in ("A14", "B15"):
            require(0 < int(r["next_count"]) <= 84)
            require(min(num(r, "cash industry food")) >= 0)
        else:
            require(r["command_sha"] == keyed[case, "without"]["command_sha"])
            require(r["random_sha"] == keyed[case, "without"]["random_sha"])
    traces = defaultdict(list)
    for r in orders:
        traces[r["case"], r["result"]].append(r)
    require(len(traces) == 5)
    for case in ("A14", "B15"):
        seat = "2" if case == "A14" else "1"
        for method in ("without", "current", "equal", "paid", "certified"):
            result = keyed[case, method]
            group = traces[case, result["end_sha"][:10]]
            own = [e for e in group if e["seat"] == seat]
            strikes = [e for e in own if e["command"] == "3"]
            replies = [e for e in group if e["command"] == "3" and e["opp_country"] == seat]
            require(num(result, "own attack attacked") == (len(own), len(strikes), len(replies)))
            for name, direct, counter in (("loss", "self_loss", "other_loss"), ("other", "other_loss", "self_loss")):
                require(int(result[name]) == sum(int(t[direct]) for t in strikes) +
                        sum(int(t[counter]) for t in replies))
            require(num(result, "spend_cash spend_industry spend_food") ==
                    tuple(sum(int(e[a+"0"]) - int(e[a+"1"]) for e in own) for a in ("money", "industry", "food")))
            require(num(result, "gross_land gross_cities") ==
                    tuple(sum(int(t[k]) for t in own) for k in ("claims", "cities")))
    base, proposal = (keyed["B15", k] for k in ("current", "paid"))
    require(base["next5057"] == "5:748:110" and proposal["next5057"] == "1:599:75")
    require(proposal["next5274"] == "1:472:63")
    [card] = [t for t in traces["B15", base["end_sha"][:10]] if t["seat"] == "5" and t["command"] == "4"]
    require(num(card, "tick card dst money0 money1") == (420, 2, 5057, 264, 109))
    print(domain, "budgets and arities,", len(ends), "branches,", len(orders), "selected actions")


if __name__ == "__main__":
    check()
