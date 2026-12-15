"""Follow conserved tree visits through one more independently checked selector."""
from collections import Counter, defaultdict
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("enable assertions")
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]) if len(sys.argv) > 1 else local
sys.path[:0] = [str(base), str(base.parents[1] / "tools")]
from strategy_lab.visits import Visit, ledger
from strategy_lab.competition import Decision, Entry
from late203 import questions, attach, read, result


def with_observation(values, key, score):
    return {**values, key: [*values.get(key, ()), score]}


def verify(folder, data):
    archive, truth, tracks, closed, tasks = questions(folder, folder)
    attach(archive, truth, tracks, tasks, read(folder, "extra203"))
    obs = {tuple(i): (n,p,t,r) for i,n,p,t,r in data}
    expected = {i for i,(x,q,s) in tracks.items()
                if len(x.path) < len(s) and s[-1][1][3] == s[-1][1][4]}
    assert len(data) == len(obs) == len(expected) == 166 and expected == obs.keys()
    total = Counter()
    market = {x.idx: (x.winner, x.market) for x in archive.both}
    diff = []
    changes = []
    for idx,(x,q,series) in tracks.items():
        path = [r for _,r in series]
        key, old = series[-1]
        previous, = [i for i,*_,w in q['offers'] if w]
        correct = truth[key]
        n, pending, last, table = obs.get(idx,(len(x.path),0,old,q["offers"]))
        assert n == len(x.path) and last[:5] == old[:5]
        assert list(x.market) == [row[0] for row in table]
        assert [r[:2] for r in path[:n]] == [list(r[:2]) for r in x.path]
        path[-1] = last
        winner, = [i for i,*_,w in table if w]
        market[idx] = winner, {i:[p,u,h,g] for i,p,u,h,g,w in table}
        entries = tuple(Entry(i, 3 if h==4 else 2 if v else 1, v, p, bool(w), i==8)
                        for i,p,v,h,g,w in table)
        d = Decision(idx,96,(len(entries),0,last[3]-len(entries)),sum(e.visits>0 for e in entries),0,entries)
        values = defaultdict(list)
        depths = Counter({i:1 for i in x.market})
        visits = []
        for a,r in enumerate(path):
            i,t,b,k,cap,v,ok,h,cut,*s = r
            assert ok in (0,1) and cut in (0,1)
            wait = pending if a+1 == len(path) else 0
            visits.append(Visit(i,t,b,cap,k,v,bool(ok),h,bool(cut),tuple(s[:3]),tuple(s[3:6]),
                                tuple(s[6:9]),s[-1],a>=n,wait))
            if a < n:
                o = x.path[a]
                assert ok
                assert (a+1 == n and o[3] == 96) or tuple(r[5:11]+[r[11]+r[-1]]+r[12:18]) == o[5:]
            else:
                total.update(extra=1, supported=ok, first=not values[i],
                             new_root=bool(ok and not values[i]))
                if ok:
                    assert result(r) == truth[series[a][0]]
                    total.update(exact_fit=k==cap)
            if a+1 == len(path):
                complete = with_observation(values, i, correct[0])
                actual = {j:x.value(j,z) for j,z in complete.items() if z}
                ref = x.select(actual)
                if pending:
                    total.update({f"layer_{pending}":1})
                    total.update(omitted_match=result(old)==correct)
                if idx in obs:
                    assert r[-1] >= old[-1]
                    total.update(added_reads=r[-1]-old[-1], extended_exact=int(r[-1]>old[-1] and not pending),
                                 used_old=old[6],
                                 exact_old=result(old)==correct)
                if previous != winner:
                    changes.append(idx)
                if ref != winner or ref != previous:
                    diff.append((idx, pending, x.winner, previous, winner, ref,
                                 actual[ref]-actual[previous], actual[ref]-actual[winner]))
                total.update(would=ref!=x.winner, original=ref!=previous, current=ref!=winner,
                             recovered=ref!=previous and ref==winner, lost=ref==previous and ref!=winner,
                             old_gap=actual[ref]-actual[previous], gap=actual[ref]-actual[winner])
            if ok:
                depths[i] = max(depths[i], h)
                values[i].append(v)
            total.update(hits=s[-1])
        ledger(d, visits)
        scores = {i:x.value(i,z) for i,z in values.items() if z}
        for i,p,v,h,g,w in table:
            assert (v,h) == (len(values[i]),depths[i])
            assert v >= x.market[i][1] and h >= x.market[i][2]
            assert (v and g == scores[i]) or (not v and g == x.weights[i][4] - x.weights[i][2])
        assert winner == x.select(scores)
        total.update(changed=winner!=x.winner, switched=winner!=previous,
                     touched=bool(len(x.path)<len(path)), paid=last[3])
    pressure = Counter()
    for j,m,t in market:
        if t != 10:
            continue
        a,u = market[j,m,10]
        b,v = market[j,m,11]
        assert list(u) == [i for i in v if i!=8]
        pressure.update(u=b==8, other=b!=8 and a!=b)
        for i,y in u.items():
            z = v[i]
            pressure.update(first=bool(y[1]) and not z[1], fewer=y[1]>z[1],
                            loss=max(0,y[1]-z[1]), shallower=y[2]>z[2])
    assert [total[k] for k in ("supported","layer_2","layer_3","layer_4","exact_fit","extended_exact")] == [
        120,85,9,56,16,2]
    assert [total[k] for k in ("changed","original","current","recovered","lost","old_gap","gap")] == [
        17,11,5,8,2,74,11]
    assert [pressure[k] for k in ("u","other","first","fewer","loss","shallower")] == [23,9,0,159,264,0]
    return total, pressure, diff, sorted(changes)


def stopping():
    # All started observations finish, only their number depends on previous costs.
    # The second draw is enumerated even on paths where it is never seen.
    from fractions import Fraction as F
    outcomes = ((1,1),(2,-1))
    means = []
    for cost,r in outcomes:
        for _,s in outcomes:
            taken = (r,s) if 3-cost>=2 else (r,)
            means.append(F(sum(taken),len(taken)))
    assert sum(means)/4 == F(-1,4)
    assert sum(r for _,r in outcomes) == 0
    return means


if __name__ == "__main__":
    counts, pressure, diff, changed = verify(base, read(local,"visits204"))
    print("new visits", counts)
    print("ordinary access", pressure)
    print("adaptive mean", stopping())
    for row in diff:
        print(*row)
