"""An exact witness audit in a second ruleset. No game files required."""

from pathlib import Path
from itertools import product
from dataclasses import astuple
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
sys.path[:0] = [str(root / "tools"), str(root / "examples/fair")]
from market import Fair, Market, assignments, terminal_values
from sample import load_days
from strategy_lab.replay import audit_reuse, ReuseAudit

if not __debug__:
    raise RuntimeError("run with assertions")


def capture(market):
    nodes = 0

    def charge():
        nonlocal nodes
        nodes += 1

    data = []
    for offer, panel in terminal_values(market, charge, True):
        for day, (signal, gains) in enumerate(panel):
            wait = gains[0][1]
            paid = []
            for crew, net, reused in gains:
                # Each invitation belongs to a new booking, including equal income days.
                game = Fair(market, day)
                msg = game.invite(offer)
                assert msg.signal == signal and tuple(g[0] for g in gains) == assignments(market, msg)
                result = game.deploy(msg, crew)
                assert result.gain(market) == net
                paid.append(crew)
                scope = (market.name, market.treasury, market.wages, day)
                data.append(
                    (scope, (offer.stall, offer.fee, crew), crew, net, net - wait, astuple(result), reused)
                )
            assert len(set(paid)) == len(gains)
    assert nodes <= 96
    return data, nodes


def reference(observations):
    # Independent pairwise oracle on canonical integers and tuples.
    seen = set()
    counts = [0, 0, 0]
    examples = {}
    for j, (scope, _, key, value) in enumerate(observations):
        seen.add((scope, key))
        for i, (parent, _, k, v) in enumerate(observations[:j]):
            if scope != parent or key != k:
                continue
            if v is None or value is None:
                counts[2] += 1
            elif v == value:
                counts[0] += 1
            else:
                counts[1] += 1
                examples.setdefault((scope, key), (i, j))
    return ReuseAudit(len(observations), len(seen), *counts, tuple(examples.values()))


def test():
    for trial in product((None, 1, 2, 3), repeat=5):
        rows = [("s", i, i == 3, x) for i, x in enumerate(trial)]
        assert audit_reuse(iter(rows)) == reference(rows)
    # In one group the first complete value arrives late. Mixed types
    # or a signed zero must not disappear through Python equality.
    rows = [("x", i, 0, v) for i, v in enumerate((None, 0, False, -0.0, 0.0, 0))]
    assert audit_reuse(rows) == ReuseAudit(6, 1, 1, 9, 5, ((1, 2),))
    independent = [("a", 1, k, 0) for k in (1, 2)]
    assert audit_reuse([("a", 0, 1, 0), ("b", 0, 1, 1)]).conflicts == 0
    for invalid in (
        [],
        independent,
        [("a", 0, None, 3)],
        [("a", 0, {}, 3)],
        [("a", 0, 1, (None,))],
        [("a", 0, 1, float("inf"))],
        [("", 0, 1, 3)],
        [((), 0, 1, 1)],
        [("a", None, 1, 0)],
    ):
        try:
            audit_reuse(invalid)
        except ValueError:
            continue
        raise ValueError("bad data accepted")

    records = []
    costs = []
    for name, days in load_days().items():
        for cash, wages in product((3, 5, 8, 10), ((4, 1), (3, 5))):
            current, nodes = capture(Market(name, cash, wages, days))
            records.extend(current)
            costs.append(nodes)
    print(
        "market cases, settled rows, reused effects, peak forecast",
        len(costs),
        len(records),
        sum(r[-1] for r in records),
        max(costs),
    )
    for key, field in [(2, 4), (2, 5), (3, 5)]:
        rows = [(r[0], r[1], r[key], r[field]) for r in records]
        result = audit_reuse(rows)
        assert result == reference(rows)
        assert result.matches > 0 and (result.conflicts > 0) == (field == 5)
        print(
            "key, result, matches, conflicts, groups with witnesses",
            key,
            field,
            result.matches,
            result.conflicts,
            len(result.witnesses),
        )


if __name__ == "__main__":
    test()
