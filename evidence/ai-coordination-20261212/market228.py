"""Cross two sales forecasts on the same information and policy sets.
Run from a source root, or pass an explicit project root as the first argument.
"""

from collections import Counter
from dataclasses import replace
from itertools import product
from pathlib import Path
import sys

root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
sys.path.insert(0, str(root / "examples/fair"))
from audit import expand
from market import Fair, Market
from planner import project, UNIT
from sample import load_days
from strategy_lab.competition import ScoredPool, crossed_values

if not __debug__:
    raise RuntimeError("assertions required")


def forecast(market):
    tab = project(market, cap=96, reuse=True)
    result = {}
    for offer, study in tab.offers:
        for key, estimate, _, moves in expand(offer, study):
            assert key not in result
            # All complete plans afforded by the current offer. Only the public
            # message, never the hidden day, can select the crew.
            gain = estimate.values
            a, b = sorted(gain)[:2]
            assert UNIT * estimate.score == 3 * sum(gain) + 4 * a + 2 * b and estimate.score == int(
                estimate.score
            )
            result[key] = (
                sum(gain[:3]),
                int(estimate.score),
                offer,
                dict(zip((s for s, _ in study.menus), moves, strict=True)),
                gain,
            )
    return result, tab.nodes


def fixed(market, score):
    _, _, offer, reply, outcomes = score
    gains = []
    for i in range(len(market.prior)):
        game = Fair(market, i, disclose=True)
        msg = game.invite(offer)
        result = game.deploy(msg, reply[msg.signal])
        assert result.gain(market) * UNIT == outcomes[i] and result.treasury >= 0
        gains.append(result.gain(market))
    return gains


def run():
    counts = Counter()
    for name, days in load_days().items():
        # An old model knows the six public messages and marginal sales but
        # aligns only the second seller's receipts one place late. Menu
        # feasibility, effort, outside options and receipts in actual play stay fixed.
        lag = tuple(replace(d, sales=(d.sales[0], days[i - 1].sales[1])) for i, d in enumerate(days))
        for cash, wages in product(range(11), ((3, 4), (2, 2), (6, 1))):
            market = Market(name, cash, wages, days)
            a, n = forecast(replace(market, prior=lag))
            b, m = forecast(market)
            assert n == m <= 96 and tuple(a) == tuple(b)
            counts["cases"] += 1
            counts["peak"] = max(counts["peak"], n)
            counts["policies"] += len(a)
            assert all(a[k][2:4] == b[k][2:4] for k in a)

            def pool(model):
                # A fixed offline screen of half the policies by the first
                # three outcomes. Both arms already paid the full projection.
                keys = tuple(sorted(model, key=lambda k: (-model[k][0], k))[: (len(model) + 1) // 2])
                return ScoredPool((market, 96), keys, max(keys, key=lambda k: model[k][1]))

            x, y = pool(a), pool(b)
            union = set(x.keys) | set(y.keys)
            crossed = crossed_values(x, y, ((k, a[k][1], b[k][1]) for k in union))
            for i, c in enumerate((x, y)):
                for j, model in enumerate((a, b)):
                    assert crossed.maxima[i][j] == max(model[k][1] for k in c.keys)
            assert crossed.selected_change == b[y.chosen][1] - a[x.chosen][1]
            assert crossed.regrets == (0, 0)
            counts["switch"] += x.chosen != y.chosen
            counts["interaction"] += crossed.interaction != 0
            counts["lost"] += crossed.support_change < 0
            counts["added"] += crossed.support_change > 0
            counts["worse_model_winner"] += b[y.chosen][1] < b[x.chosen][1]
            outcomes = [fixed(market, b[k]) for k in (x.chosen, y.chosen)]
            for v, w in zip(*outcomes, strict=True):
                counts["better" if w > v else "worse" if w < v else "tie"] += 1
    print(dict(sorted(counts.items())))


if __name__ == "__main__":
    run()
