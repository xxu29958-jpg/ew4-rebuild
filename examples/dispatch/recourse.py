"""Check a relay_recourse trace independently, including all empirical maxima."""
from collections import Counter
from fractions import Fraction as Q
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from strategy_lab.contingent import Choice, Column, Preference, Problem, Restriction, Trace, net, solve
from strategy_lab.continuation import Objective, WorldSet


def verify(lines):
    expected = Counter()
    scores = {}
    for line in lines:
        tag, *fields = line.split()
        if tag == "P":
            case, root, bill, h, x, y, k, u, v, low, high, l, m, a, b = map(int, fields)
            assert case == expected["cases"] and root not in scores and bill >= 0
            columns = tuple(
                Column(i, 1, tuple(Trace((Choice("customer", signal, j),), value)
                                   for j, value in enumerate(values)), True)
                for i, (signal, values) in enumerate(((h, (x, y)), (k, (u, v)))))
            p = Problem(WorldSet(case, "customer", "end", (0, 1)), root, columns,
                        objective=Preference(integer=Objective(Q(1, 4))))
            r = Restriction((("customer", (h, k)),)) if h != k else Restriction()
            result = solve(p, r, max_joins=None)
            assert result.marginal == (high-low, high-low)
            assert (low, high) == (result.restricted.lower, result.opened.lower)
            assert (l, m) == (len(result.restricted.witnesses), len(result.opened.witnesses))
            scores[root] = result, a, b, bill
            expected.update(programs=1, observed=h != k, premium=low < high)
        elif tag == "C":
            case, paid, seen, first, locked, active, *outcomes = map(int, fields)
            assert case == expected["cases"] and 0 < paid <= 96 and len(outcomes) == 30
            assert 6*len(scores) <= paid <= 8*len(scores)
            i, = [k for k in scores if scores[k][1]]
            j, = [k for k in scores if scores[k][2]]
            assert i == min(scores, key=lambda k: (-scores[k][0].restricted.lower, k))
            assert j == min(scores, key=lambda k: (-scores[k][0].opened.lower, k))
            a, b = scores[i][0], scores[j][0]
            assert a.restricted.lower >= b.restricted.lower
            assert b.opened.lower >= a.opened.lower
            if i != j:
                diff = b.restricted.lower-a.restricted.lower + b.marginal[0]-a.marginal[0]
                assert net(b, a) == (diff, diff)
            else:
                assert outcomes[:10] == outcomes[10:20] and first == locked
            known = any(c.traces[0].choices[0].history == seen for c in b.problem.columns)
            if not known or b.marginal == (0, 0):
                assert active == locked
            if locked == active:
                assert outcomes[10:20] == outcomes[20:]
            profit = lambda o: outcomes[o]-outcomes[o+5]
            gain = profit(20)-profit(0)
            assert gain == profit(20)-profit(10) + (profit(10)-profit(0))
            expected.update(cases=1, paid=paid, changes=i != j, exercise=active != locked, higher=(
                            b.opened.lower > a.restricted.lower), unobserved=not known,
                            lower_bill=scores[j][3] < scores[i][3], gains=gain > 0, losses=gain < 0,
                            own=outcomes[20]-outcomes[0], rival=outcomes[25]-outcomes[5])
            scores.clear()
        elif tag == "cases":
            values = dict(zip([tag, *fields[1::2]], map(int, fields[::2]), strict=True))
            for k in ("cases", "programs", "observed", "premium", "paid", "higher", "changes", "unobserved"):
                assert values[k] == expected[k]
            assert values["smaller"] == expected["lower_bill"]
            expected["header"] += 1
        elif tag == "exercise":
            assert int(fields[1]) == expected["exercise"]
            expected["rollup"] += 1
        elif tag == "total":
            assert [int(fields[pos]) for pos in (3, 5, 7, 12)] == [
                expected[k] for k in ("gains", "losses", "own", "rival")]
            expected["footer"] += 1
        elif tag != "first":
            raise ValueError("unknown row")
    assert not scores and expected["cases"] and expected["header"] == expected["footer"] == expected["rollup"] == 1
    return expected


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    print(verify(Path(sys.argv[1]).read_text(encoding="utf8").splitlines()))
