"""Sensitivity only: query one complete plan under a shared column change.

The prior, reveal mechanism and normalized costs here are declared diagnostic
assumptions. No new game observations and no model of an unseen game outcome.
"""
from collections import Counter
from fractions import Fraction as Q
from pathlib import Path
import json
import sys

from panels157 import fixtures, saved, score
from strategy_lab.computation import Reading, Probe, audit_computations
from strategy_lab.continuation import WorldSet


def intervention(data, n, double):
    # One unknown *shared* choice, not independent errors per action.
    for j in range(n):
        def changed(y):
            return y + (y[j],) if double else y[:j] + y[j + 1:]
        yield {i: score(row, changed(row[4])) for i, row in data.items()}


def group_max(values, options, known):
    buckets = {}
    for row in values:
        key = tuple(row[i] for i in known)
        bucket = buckets.setdefault(key, Counter())
        bucket.update(row)
    return sum(max(bucket[i] for i in options) for bucket in buckets.values())


def audit(label, tables, double):
    c = Counter()
    best_example = None
    for key, chosen, data in tables:
        n, = {len(row[4]) for row in data.values()}
        assert all(score(r, r[4]) == r[0] for r in data.values())
        if n == 1 and not double:
            c["empty_if_removed"] += 1
            continue
        states = list(intervention(data, n, double))
        panel = WorldSet((label, key), "original", ("column", double), tuple(range(n)))
        values = [(i, tuple((j, r[i]) for j, r in enumerate(states))) for i in data]
        tasks = [Probe(i, panel, tuple((j, Reading(48, v)) for j, v in outcomes))
                 for i, outcomes in values]
        result = audit_computations(panel, [(j, 1) for j in range(n)], values, tasks, 96)
        base = group_max(states, data, ())
        top = sum(max(x.values()) for x in states)
        old = sum(x[chosen] for x in states)
        single = max(group_max(states, data, (i,)) for i in data)
        paired = max(group_max(states, data, (i, j)) for i in data for j in data)
        # Independent two-stage oracle, choose the next question only by first receipt.
        adaptive = max(sum(max(group_max([x for x in states if x[i] == receipt], data, (j,))
                               for j in data) for receipt in {s[i] for s in states}) for i in data)
        assert top >= adaptive >= paired >= single >= base >= old
        assert result.optimal == result.rolling_two
        assert n * result.optimal.net == adaptive and result.optimal.peak_ticks <= 96
        assert n * result.loss == top - base
        assert (result.incumbent + max(q.information for q in result.quotes)) * n == single
        c.update(dict(roots=1, worlds=n, first_quotes=len(tasks), cached_states=result.states,
                      strict_blind_change=int(base > old), information_matters=int(top > base),
                      after_one=int(single > base), second_helps=int(adaptive > single),
                      adaptive_helps=int(adaptive > paired), missing=int(top > adaptive),
                      greedy_loss=int(result.ratio.net < result.optimal.net),
                      different_replies=int(len({tuple(z.values()) for z in states}) > 1),
                      prior_sum=Q(base - old, n), opportunity_sum=Q(top - base, n),
                      one_sum=Q(single - base, n), adaptive_sum=Q(adaptive - base, n)))
        if top > base and (not best_example or Q(top-base,n) > best_example[0]):
            best_example = (Q(top-base,n), key, chosen, n, data, states, result)
    if best_example:
        regret, key, chosen, n, data, states, result = best_example
        print(label, "double" if double else "remove", regret, key, chosen, n,
              {i: (row[0], row[2], row[3]) for i, row in data.items()},
              Counter(tuple(s.values()) for s in states), result.quotes)
    return {k: str(v) if isinstance(v, Q) else v for k, v in sorted(c.items())}


if __name__ == "__main__":
    output, control, fixed, contracts, relay = map(Path, sys.argv[1:6])
    series = dict(saved(control, fixed, contracts, relay))
    if len(sys.argv) > 6:
        series["supplied"] = fixtures(Path(sys.argv[6]))
    report = {label: {mode: audit(label, tables, mode == "double") for mode in ("remove", "double")}
              for label, tables in series.items()}
    with output.open("x", encoding="utf8", newline="\n") as f:
        json.dump(report, f, indent=2)
        f.write("\n")
