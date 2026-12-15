"""Offline recourse ceilings on common paid draws. Never reveal a draw to a player."""
import csv
import json
from collections import Counter
from fractions import Fraction as Q
from pathlib import Path
import sys

from against153 import reference, setup
from strategy_lab.continuation import Estimate, WorldSet, Objective
from strategy_lab.recourse import Observation, Payoff, Study, score_policies, solve_independent

if not __debug__:
    raise RuntimeError("keep checks enabled")


def strategy(b, fixed, root_file):
    active, contracts, _ = reference(b, fixed, root_file)
    for k, x in sorted(active.items()):
        common, _, pool, _ = setup(x, contracts[k])
        if not common:
            yield k, None, None, None, None
            continue
        winner = int(x.summary[6])
        estimates, info = {}, {}
        for i in sorted(pool):
            c = x.candidates[i]
            obj = contracts[k][i][0]
            info[i] = obj.adjustment + int(c[13])
            n = int(c[21])
            assert int(c[8]) == 3 and 0 <= info[i] <= 18
            series = [(int(t[3]), int(t[8])) for t in x.events
                      if t[0] == "E" and t[1] == "4" and int(t[2]) == i and t[9] == "1"][:n]
            panel = WorldSet((k, x.brief[1]), (x.summary[1], x.brief[6]),
                             (4, x.summary[3], x.brief[4]), tuple(range(n)))
            estimates[i] = Estimate.evaluate(panel, obj, series, recorded=pool[i])
        yield k, winner, estimates, info, int(x.summary[2])


def dispatch(folder):
    import adapter
    (raw,) = csv.DictReader((folder / "results.tsv").read_text().splitlines(), delimiter="\t")
    meta = {k: v if k in ("source", "model", "rules", "network", "left", "right") else int(v)
            for k,v in raw.items()}
    logs, ledger = adapter.inspect(folder, meta)
    for idx, (row, d) in enumerate(zip(logs["actions"], ledger, strict=True)):
        if row["mode"] != "staged_shared_panel_ply4":
            yield idx, None, None, None, None
            continue
        def group(key):
            return [r for r in logs[key] if int(r["turn"]) == idx]
        side = int(row["side"])
        risk = Q(int(meta[("left","right")[side]].split(",")[0]), 100)
        n = int(row["draws"])
        panel = WorldSet(d.case, (side,row["view"]), (row["mode"],risk), tuple(range(n)))
        estimates = {}
        for r in group("roots"):
            if r["stage"] == "3":
                i = int(r["offer"])
                series = [(int(z["draw"]), int(z["value"])) for z in group("charges")
                          if z["phase"] == "4" and int(z["offer"]) == i and int(z["draw"]) < n]
                estimates[i] = Estimate.evaluate(panel, Objective(risk), series, recorded=int(r["total"]))
        assert len(estimates) == d.finalists
        yield idx, int(row["winner"]), estimates, {i:0 for i in estimates}, int(row["nodes"])


def winners(scores):
    return {k for k,v in scores.items() if v == max(scores.values())}


def report(source):
    counts, best_cases = Counter(), []
    for k, winner, rows, info, nodes in source:
        if not rows:
            counts["not_common"] += 1
            continue
        assert 0 < nodes <= 96
        first = rows[winner]
        panel = first.panel
        labels = panel.worlds
        assert labels == tuple(range(len(labels)))
        w = first.objective.weight
        assert all(e.panel == panel and e.objective.weight == w for e in rows.values())
        options = tuple(rows)
        scores = {i:e.score for i,e in rows.items()}
        assert winner in winners(scores)
        exact = {i:e.raw + e.objective.adjustment for i,e in rows.items()}
        # One authorized signal at the root. Only full constant policies enter.
        outcomes = tuple(Payoff(j, i, e.values[j]) for i,e in rows.items() for j in labels)
        blind = Study(panel, tuple(Observation(j, 0, 1) for j in labels), ((0, options),), outcomes)
        certified = score_policies(blind, (((i,), e.objective) for i,e in rows.items()))
        assert certified.score == scores[winner] and {i for i, in certified.witnesses} == winners(scores)
        # Relaxation only. Pretend the entire world index could be read FOR FREE, using
        # only raw utilities on this finite menu. Do not mix plan-level adjustments.
        secret = Study(panel, tuple(Observation(j, j, 1) for j in labels),
                       tuple((j, options) for j in labels), outcomes)
        base = solve_independent(blind, weight=w)
        full = solve_independent(secret, weight=w)
        merged = solve_independent(secret, weight=w, labels=(0,)*len(labels))
        high = Estimate.evaluate(panel, Objective(w),
                                 ((j, max(e.values[j] for e in rows.values())) for j in labels))
        assert base.score == merged.score == max(e.raw for e in rows.values())
        assert {t[0] for t in base.policies()} == {t[0] for t in merged.policies()}
        assert full.score == high.raw and full.score >= base.score
        diff = full.score - base.score
        gain = high.score - max(e.rounded for e in rows.values())
        assert gain >= 0
        vary = len(set(info.values())) > 1
        net = {i:v-info[i] for i,v in scores.items()}
        nonzero = info[winner] > 0
        mixed = len({e.objective.adjustment for e in rows.values()}) > 1
        counts["common"] += 1
        counts["candidates"] += len(rows)
        counts["paired_rows"] += len(outcomes)
        counts["charged_decision_nodes"] += nodes
        counts["one_draw"] += len(labels)==1
        counts["outer_terms_differ"] += mixed
        counts["winner_set_differs_continuous"] += winners(scores)!=winners(exact)
        counts["winner_sets_disjoint_continuous"] += winners(scores).isdisjoint(winners(exact))
        counts["winner_not_continuous_best"] += winner not in winners(exact)
        counts["positive_free_ceiling_continuous"] += diff > 0
        counts["positive_free_ceiling_integral"] += gain > 0
        counts["zero_continuous_positive_integer"] += gain>0 and diff==0
        counts["positive_continuous_zero_integer"] += diff>0 and gain==0
        counts["positive_credit"] += nonzero
        counts["different_credits"] += vary
        counts["credit_but_zero_ceiling"] += nonzero and not diff
        counts["different_credits_zero_ceiling"] += vary and not diff
        counts["one_draw_diff_credits"] += len(labels)==1 and vary
        counts["positive_credit_gt_ceiling"] += info[winner]>diff
        counts["no_credit_best_changes"] += winners(scores) != winners(net)
        lost = winner not in winners(net)
        counts["no_credit_original_strictly_lower"] += lost
        counts["no_credit_strict_zero_ceiling"] += lost and not diff
        counts["no_credit_strict_zero_ceiling_same_outer"] += lost and not diff and not mixed
        if lost or winners(scores).isdisjoint(winners(exact)) or diff > 0 or gain > 0:
            best_cases.append(dict(case=k, winner=winner, nodes=nodes, draws=len(labels),
                                   raw_ceiling=str(diff), integer_ceiling=gain, strict=lost,
                                   choices=[[i,e.score,info[i],info[i]-e.objective.adjustment,
                                             str(e.raw),str(w),list(e.values)] for i,e in rows.items()]))
    return dict(stats=dict(counts), examples=best_cases)


if __name__ == "__main__":
    b, fixed, roots, dist, out = map(Path,sys.argv[1:6])
    data = {"1805":report(strategy(b,fixed,roots)), "relay":report(dispatch(dist))}
    with out.open("x", encoding="utf8", newline="\n") as f:
        json.dump(data,f,indent=2)
        f.write("\n")
    for label, part in data.items():
        print(label, part["stats"])
