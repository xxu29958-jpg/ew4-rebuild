"""Ordered-choice checks on supplied, already charged panels. No simulation."""
from collections import Counter
from pathlib import Path
import csv
import json
import sys

if not __debug__:
    raise RuntimeError("checks require assertions")

if __name__ == "__main__":
    report = Path(sys.argv.pop(1)).resolve()
    repo = report.parents[1]
    sys.path[:0] = [str(Path(__file__).resolve().parent), str(report), str(repo/"tools"), str(repo/"examples/dispatch")]

from exposure166 import cohort
from projection167 import projections, test
from against153 import setup
from panels154 import dispatch
from verify168 import evaluate, run


def strategy(b, original, contracts, q, pre, folder):
    assert (folder/"96").exists() and (pre/"96").exists()
    key, prior, off, after = test(b, original, contracts, q, pre, folder, None)
    active, plans, _ = cohort(b, original, contracts, q)
    active[key] = after
    for k, x in sorted(active.items()):
        common, early, pool, paths = setup(x, plans[k])
        if not common:
            yield None
            continue
        signature = projections(x, plans[k])
        rows = []
        for i in pool:
            c = x.candidates[i]
            assert int(c[8]) == 3
            obj, (lead, orders, surge) = plans[k][i]
            n = int(c[21])
            results = [(int(t[3]),int(t[8])) for t in x.events
                       if t[0]=="E" and t[1]=="4" and int(t[2])==i and t[9]=="1"][:n]
            assert n>0 and [d for d,y in results] == list(range(n))
            priority = (-int(c[10]),orders,surge,lead)
            rows.append((priority, i, signature[i], obj, tuple(y for d,y in results), pool[i]))
        yield int(x.summary[2]),int(x.summary[6]),rows


def relay(folder):
    order = {}
    with (folder/"roots.tsv").open() as f:
        for row in csv.DictReader(f, delimiter="\t"):
            order[int(row["turn"]),int(row["offer"])] = (
                -int(row["base"]),tuple(map(int,row["loads"].split(","))))
    for t, winner, estimates, _, paid in dispatch(folder):
        if not estimates:
            yield None
            continue
        rows = [(order[t,i], i, i, e.objective, tuple(e.values), e.score)
                for i,e in estimates.items()]
        yield paid,winner,rows


def encode(data):
    paid,winner,rows = data
    assert 0 < paid <= 96
    rows.sort(key=lambda t:t[0])
    assert len(set(row[0] for row in rows)) == len(rows)
    groups, jobs, actual = {}, [], []
    for priority,i,signature,obj,values,total in rows:
        g = groups.setdefault(signature,len(groups))
        w = obj.weight
        if g == len(actual):
            actual.append(values)
        assert values == actual[g] and len(values) == len(actual[0])
        item = g,w.numerator,w.denominator,obj.adjustment,obj.floor,obj.ceiling
        assert evaluate(actual,item) == total
        jobs.append(item)
    pick = max(range(len(rows)),key=lambda i:rows[i][5])
    assert winner == rows[pick][1], (winner, pick, [(r[1],r[5]) for r in rows])
    return actual,jobs,pick


def queries(n):
    ids = list(range(n))
    return [([j],[i]) for i in ids for j in ids] + [(ids,[i]) for i in ids] + [
        (ids,ids[:i]) for i in range(1,n+1)]


def bounds(values, known):
    # Endpoints are a deliberate masking of completed evidence.
    # They are NOT prediction intervals inferred before the observation.
    return [[(v,v) if j < known else (v//8*8,v//8*8+7)
             for j,v in enumerate(row)] for row in values]


def audit(binary, stream):
    count, compare = Counter(), []
    for data in stream:
        if data is None:
            count["unsupported"] += 1
            continue
        actual, jobs, pick = encode(data)
        count["panels"] += 1
        count["recorded_nodes"] += data[0]
        m = len(jobs)
        count["offers"] += m
        count["paid_groups"] += len(actual)
        count["single"] += m == 1
        count["common_projection"] += m != len(actual)
        count["multiple_draws"] += len(actual[0]) > 1
        compare.append((actual,jobs,pick))
    previous = None
    for label in ["masked","first","all"]:
        tasks = []
        for actual, jobs, _ in compare:
            known = dict(masked=0,first=1,all=len(actual[0]))[label]
            tasks.append((bounds(actual,known),jobs,queries(len(jobs)),4096))
        out = run(binary, tasks)
        stats = Counter()
        for t, (row,(actual,jobs,pick),(boxes,_,qs,_)) in enumerate(zip(out,compare,tasks,strict=True)):
            assert all(lo==hi for lo,hi in row)
            if previous is not None:
                assert all(new[1]<=old[1] for new,old in zip(row,previous[t],strict=True))
            gaps = [x for x,_ in row]
            n = len(jobs)
            full = [evaluate(actual,j) for j in jobs]
            for (a,b),delta in zip(qs,gaps,strict=True):
                observed = max(full[i] for i in a)-max(full[i] for i in b)
                assert observed<=delta and (label!="all" or delta==observed)
            costs = gaps[n*n:n*n+n]
            assert gaps[-1] == 0 and gaps[n*n+n]==costs[0]
            assert all(v>=0 for v in costs)
            assert all(x>=y for x,y in zip(gaps[n*n+n:-1],gaps[n*n+n+1:]))
            lo = [[l for l,h in b] for b in boxes]
            hi = [[h for l,h in b] for b in boxes]
            independent = []
            for i in range(n):
                assert costs[i]==max(gaps[i*n:i*n+n])
                for j in range(n):
                    naive = evaluate(hi,jobs[j])-evaluate(lo,jobs[i]) if j!=i else 0
                    d = gaps[i*n+j]
                    independent.append(naive)
                    assert d<=naive and (d==naive or jobs[i][0]==jobs[j][0])
                    stats["tighter_pairs"] += d<naive
                    stats["excess"] += naive-d
            def certified(matrix):
                return [i for i in range(n) if all(
                    matrix[i*n+j]<=-int(j<i) for j in range(n))]
            good, weak = certified(gaps),certified(independent)
            assert set(weak)<=set(good)<=set([pick]) and (good or label!="all")
            stats["ordered"] += bool(good)
            stats["without_sharing"] += bool(weak)
            stats["zero_score_loss"] += min(costs)==0
            stats["minimax_includes_pick"] += costs[pick]==min(costs)
            stats["maximum_minimax"] = max(stats["maximum_minimax"],min(costs))
            stats["sum_minimax"] += min(costs)
            stats["queries"] += len(qs)
        count[label] = dict(stats)
        previous = out
    return dict(count)


if __name__ == "__main__":
    binary,b,orig,r,q,pre,folder,archive,dest = map(Path,sys.argv[1:])
    result = dict(saved=audit(binary,strategy(b,orig,r,q,pre,folder)),
                  relay=audit(binary,relay(archive)))
    with dest.open("x",encoding="utf8",newline="\n") as f:
        json.dump(result,f,indent=2)
        f.write("\n")
    print(result)
