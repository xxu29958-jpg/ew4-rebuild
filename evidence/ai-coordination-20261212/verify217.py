"""Verify the public fee summaries without a binary or a game save."""

from collections import Counter
from fractions import Fraction as Q
from math import factorial
from pathlib import Path
import json
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.continuation import Estimate, Objective, WorldSet
from strategy_lab.stopping import Bill, PaidOrder


def read(name):
    return json.loads((here / f"{name}217.json").read_text("utf8"))


def check_swaps(data):
    t = data["summary"]
    samples = data["comparisons"]
    assert len(samples) == t["tested"] == 31 and t["inputs"] == 130
    assert t["fee_change"] == sum(bool(row["prices_changed"]) for row in samples) == 4
    assert t["outcome"] == t["weight"] == t["choice"] == 0 and t["count_change"] == 1
    for row in samples:
        begin = row["before"]
        assert row["winner"][0] == row["winner"][1]
        for key, total in zip(["original", "reversed"], row["paid"], strict=True):
            used = begin
            for fee in row[key]:
                assert row["limit"] - used >= row["gate"] and fee > 0
                used += fee
            assert used == total <= row["limit"] <= 96
        if len(row["original"]) == len(row["reversed"]):
            continue
        # An unchanged decision can cover strictly fewer complete draws.
        assert row["exchange"] == [1, 2] and row["original"] == [20, 29] and row["reversed"] == [29]
        assert row["payoff"][:3] + [[i, 1, v] for i, d, v in row["payoff"] if d == 2] == row["reverse_payoff"]
        room = row["limit"] - begin
        panel = WorldSet(row["index"], row["info"], "two", (1, 2))
        o = PaidOrder(panel, room, row["gate"], 96, tuple(map(Bill, row["original"])), "gate")
        assert o.first_weights() == (1, 0) and o.eligible == (1,)
        assert room - row["reversed"][0] < row["gate"] <= room - row["original"][0]
    return len(samples)


def check_orders(rec):
    private = rec["private"]
    n = len(rec["once"])
    ids = tuple(range(1, n + 1))
    panel = WorldSet(rec["index"], "fixed", "permuted", ids)

    def fees(mode):
        return tuple(Bill(c, once=frozenset(x)) for c, x in zip(private[mode], rec["once"], strict=True))

    o = PaidOrder(panel, rec["credit"], rec["gate"], 96, fees("common"), "gate")
    assert len(o.eligible) == n and 0 < rec["credit"] <= rec["limit"] <= 96
    earlier = o.earlier(zip(ids, fees("independent"), strict=True))
    checked = Counter()
    for mode, law in [("common", {ids: Q(1)}), ("independent", earlier)]:
        table = rec["observations"][mode]
        got = {}
        for paid, active, scores, winner, worst, count in table["rows"]:
            sub = tuple(active)
            assert sub not in got and list(sorted(set(active))) == active and set(active) <= set(ids)
            raw = fees(mode)
            charge = sum(raw[i - 1].private for i in active) + len(
                set().union(*(raw[i - 1].once for i in active))
            )
            assert rec["limit"] - rec["credit"] + charge == paid <= 96 and paid > rec["limit"] - rec["gate"]
            p = WorldSet(rec["index"], "fixed", "joint", (0, *active))
            verified = {}
            for prop, score in zip(rec["proposals"], scores, strict=True):
                weight, cost, info, cap = prop["adjustment"]
                objective = Objective(Q.from_float(weight), -cost + min(info, cap))
                vector = prop["payoff"]
                Estimate.evaluate(p, objective, ((i, vector[i]) for i in p.worlds), recorded=score)
                verified[prop["id"]] = (score, -prop["rank"])
                if prop["id"] == winner:
                    tails = [i for i in p.worlds if vector[i] == min(vector[j] for j in p.worlds)]
                    assert tails == [worst]  # unique here, no tie-order assumption
            assert max(verified, key=verified.get) == winner
            (reply,) = [r for r in table["binding"] if r[:2] == [winner, worst]]
            checked[mode, winner, worst, int(reply[-2])] += count
            got[sub] = Q(count, factorial(n))
        assert got == law
        assert table["binding_records"] == factorial(n) - int(mode == "independent")
    return checked


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    print("swaps", check_swaps(read("exchanges")))
    for row in read("native"):
        print(row["index"], dict(check_orders(row)))
