"""Receipt-only recovery of the two-shift dispatch program, on saved Relay traces."""
from collections import Counter
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import json
import sys

if not __debug__:
    raise RuntimeError("Checks required")

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools"))
from strategy_lab.channels import Delivery, audit, common_optimum
from strategy_lab.contingent import Choice, Column, Preference, Problem, Trace
from strategy_lab.continuation import Objective, WorldSet
from strategy_lab.joint_regret import minimax_regret


def test(file):
    table = []
    result = Counter()
    for line in file.read_text(encoding="utf8").splitlines():
        key, *row = line.split()
        if key == "P":
            ix, proposal, bill, s, u, v, t, a, b, base, peak, _, _, fixed, best = map(int, row)
            assert ix == result["cases"]
            offers = ((s, (u, v)), (t, (a, b)))
            signal = tuple(dict.fromkeys((s, t)))
            cols = tuple(Column(i, 1, tuple(
                Trace((Choice("fleet", h, j),), amount) for j, amount in enumerate(pay)), True)
                for i, (h, pay) in enumerate(offers))
            p = Problem(WorldSet(ix, "team", "forecast", (0, 1)), proposal, cols, (),
                        Preference(integer=Objective(Q(1, 4))))
            profiles = []
            for play in product(range(2), repeat=len(signal)):
                code = dict(zip(signal, play))
                values = [pay[code[h]] for h, pay in offers]
                value = p.objective.score(values, (1, 1))
                profiles.append(Trace(tuple(Choice("fleet", h, j) for h, j in code.items()), value))
            assert max(e.total for e in profiles) == peak
            assert max(e.total for e in profiles if len({c.action for c in e.choices}) == 1) == base
            # Public fleet status, status with remembered bill, or status
            # with complete memory of our own first transaction. No key
            # includes the scenario, realized payoffs or rival intentions.
            variants = []
            for context in ((), ("bill",bill), ("order",proposal)):
                messages = tuple(Delivery("fleet", h, (context,h)) for h in signal)
                variants.append(audit(p, messages, max_joins=8))
                assert variants[-1].comparison.restricted.complete
                assert variants[-1].comparison.restricted.lower == peak
                result["joins"] += variants[-1].comparison.joins
            table.append((variants, Column(proposal, 1, tuple(profiles), True), offers, base, peak, fixed, best))
            result["roots"] += 1
        elif key == "C":
            ix, cost, seen, first, locked, active, *net = map(int, row)
            assert ix == result["cases"] and len(net) == 30 and 0 < cost <= 96
            for j in range(3):
                common = common_optimum(tuple(item[0][j] for item in table), max_attempts=None)
                assert common.status in ("incompatible", "witness")
                result["compared profiles"] += common.attempts
                result["incompatible "+str(j)] += common.status != "witness"
                if j == 0:
                    loss = minimax_regret(tuple(item[1] for item in table), max_joins=500000)
                    assert loss.status == "optimal" and (loss.lower == 0) == (common.status == "witness")
                    result["regret joins"] += loss.joins
                    result["largest regret"] = max(result["largest regret"], int(loss.lower))
                    result["sum regret"] += int(loss.lower)
                else:
                    if j == 2:
                        assert common.status == "witness"
            result["cases"] += 1
            result["paid"] += cost
            xf, = [v for v in table if v[5]]
            yf, = [v for v in table if v[6]]
            assert xf[3] == max(v[3] for v in table)
            assert yf[4] == max(v[4] for v in table)
            known = seen in tuple(h for h, _ in yf[2])
            result["missing signal"] += not known
            if not known or yf[3] == yf[4]:
                assert locked == active
            if xf == yf:
                assert first == locked and net[:10] == net[10:20]
            actual = net[20]-net[25]
            fixed = net[10]-net[15]
            prior = net[0]-net[5]
            if locked == active:
                assert fixed == actual
            for name, shift in (("choice",fixed-prior), ("exercise",actual-fixed), ("total",actual-prior)):
                result[name+" higher"] += shift > 0
                result[name+" lower"] += shift < 0
            result["root switches"] += xf != yf
            result["exercised"] += locked != active
            result["own profit"] += net[20]-net[0]
            result["opposing profit"] += net[25]-net[5]
            table.clear()
        elif key == "cases":
            assert result["cases"] == int(row[0]) and result["paid"] == int(row[2])
    assert not table and result["cases"]
    return result


print(json.dumps([test(Path(name)) for name in sys.argv[1:]], sort_keys=True))
