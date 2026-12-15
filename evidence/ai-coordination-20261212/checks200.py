"""Verify conserved access and new evidence without private worlds or a game executable."""
from collections import Counter, defaultdict
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("assertions required")
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else local
sys.path[:0] = [str(base), str(base.parents[1] / "tools")]
from readshadow189 import read_shadow
from tails189 import answer, question, read
from strategy_lab.batches import Batch, Charge, PanelRun, compare_reuse
from strategy_lab.competition import Decision, Entry

kinds = {"counterattack", "exploit_thinned_flank", "cut_supply", "envelop_exposed_salient"}


def receipts(items, check, reserved=None, first=None):
    count, cap, bill = check
    assert 0 < count == len(items) <= bill and cap >= 1
    seen = set()
    for sector, action, start, held, pressure, value in items:
        assert sector != start and action in kinds and pressure >= 0
        assert (sector, action) not in seen
        seen.add((sector, action))
        assert held in (0, 1) and (reserved is None or held == reserved)
        assert first is None or first == start
    return count


def staged(info):
    previous = runpy.run_path(str(base / "verify-requests194.py"))
    raw = previous["load"]()
    projections = previous["equivalence"](raw)
    old = {j: (arms[-1][1] if arms else r) for j, _, _, _, r, _, _, arms in raw["rows"]}
    assert len(old) == 293
    seen = set()
    tally = Counter()
    for record in info["panels"]:
        i, prior = record[:2]
        assert old.pop(i) == prior
        tally.update(baseline=prior[0], rounds=prior[4], costs=prior[0], draws=prior[4])
        if len(record) == 2:
            continue
        seen.add(i)
        _, _, final, initial, updated, original, charges, a, b, witnesses = record
        assert prior[1:3] == final[1:3]
        assert [c for c in charges if c[0] != 4] == [c for c in original if c[0] != 4]
        assert [(r[0], r[1], r[-1]) for r in initial] == [(r[0], r[1], r[-1]) for r in updated]

        def audit(metrics, rows, work, panels, checks):
            paid, first, deep, last, draws, winner = metrics
            assert first + deep + last == paid <= 96
            entries = tuple(Entry(key, stage, n, bill, key == winner, bool(u))
                            for key, stage, n, bill, score, u in rows)
            declared = Decision(i, 96, (first, deep, last), sum(e.stage == 3 for e in entries), draws, entries)
            effects = {(t[1], t[2]): receipts(*c, 0) for t, c in zip((x for x in work if x[-1]), checks, strict=True)}
            trial = PanelRun(declared, tuple(Charge(*c) for c in work), tuple(Batch(*p) for p in panels),
                             projections.get(i), True, effects)
            support = trial.support()
            assert support.depth == 4
            scores = {key: score for key, _, _, _, score, _ in rows if key in support.eligible}
            assert scores[winner] == max(scores.values())
            return trial

        first = audit(prior, initial, original, a, [])
        last = audit(final, updated, charges, b, witnesses)
        change = compare_reuse(first, last)
        assert change.preserved and not change.changed_choice
        accepted, new = change.accepted
        hits = sum(t.composed_leaves for t in last.charges)
        tally.update(affected=1, saved=change.saved, hits=hits, costs=final[0]-prior[0],
                     draws=final[4]-prior[4], deeper=final[4]>prior[4], rows=new-accepted,
                     excluded=change.excluded[1]-change.excluded[0])
    assert not old
    assert tally["baseline"] == 21865 and tally["costs"] == 21729
    assert tally["rounds"] == 2176 and tally["draws"] == 2233 and tally["deeper"] == 49
    assert len(seen) == 99 and tally["hits"] == 1098
    assert len(info["off"]) == 11 and len(info["observed"]) == 104
    assert seen <= {i for i, *_ in info["observed"]}
    stamps = read(base, "admission185")["rows"]
    for i, v, digest, duration in info["observed"]:
        assert v[1][:16] == stamps[i][0] and len(digest) == 64 and duration > 0
        assert len(v) == 22 and all(len(x) == 64 for x in v[-5:])
    return tally


def possible(x):
    return any(t[7] == 4 and t[12] >= 2 and t[15] % 5 != 3 and t[16] == 0 for t in x.path)


def validate(x, trial, restore):
    assert x.idx == tuple(trial["case"])
    offers = trial["offers"]
    assert list(x.market) == [r[0] for r in offers]
    fees = Counter({i: 1 for i in x.market})
    depth = Counter({i: 1 for i in x.market})
    values = defaultdict(list)
    series = []
    pending = {i: (items, check) for i, items, check in trial["witness"]}
    assert len(pending) == len(trial["witness"])
    cursor = len(offers)
    stats = Counter()
    for j, row in enumerate(trial["rows"]):
        k, draw, before, after, cap, score, ok, h, cut, r, c, f, nr, nc, nf, u, v, w, hits = row
        assert k in fees and before == cursor and before < after <= cap <= 96
        assert 1 + r + c + f == after - before and min(r,c,f) >= 0
        if hits:
            proofs, check = pending.pop(j)
            assert hits == receipts(proofs, check, first=u//5)
            assert v == 0 and u%5 != 3 and check[2] == f + hits
        assert (k, draw) not in series
        series.append((k, draw))
        cursor = after
        fees[k] += after - before
        if ok:
            depth[k] = max(depth[k], h)
            values[k].append(score)
        else:
            assert cut and not nr and not nf
        if j < len(x.path):
            old = x.path[j]
            assert (k, draw) == old[:2]
            unchanged = tuple(row[5:11]+[f+hits]+row[12:18]) == old[5:]
            if not unchanged:
                assert restore and j == len(x.path)-1 and old[3] == 96
                assert nr >= old[12] and nf >= old[14] and h >= old[7] and ok
                stats.update(refined=1, revalued=score != old[5])
        stats.update(hits=hits, rejected=not ok)
    assert not pending and cursor == trial["paid"] and len(series) >= len(x.path)
    for i,p,n,h,g,win in offers:
        assert (fees[i],len(values[i]),depth[i]) == (p,n,h)
        assert n >= x.market[i][1] and h >= x.market[i][2]
        if n:
            assert x.value(i, values[i]) == g
    winner, = [i for i, *_, win in offers if win]
    assert x.select({i:x.value(i, v) for i,v in values.items() if v}) == winner
    stats.update(extra=len(series)-len(x.path), more=len(series)>len(x.path), changed=winner!=x.winner)
    return stats


def narrow(info):
    archive, truth, _, _ = read_shadow(base, base)
    cases = {x.idx: x for x in archive.both}
    assert info["trees"] == sorted(x.idx[0] for x in archive.base if possible(x))
    assert info["narrow"] == [list(k) for k in sorted(cases) if possible(cases[k])]
    observed = {}
    append, restore, shadow = Counter(), Counter(), Counter()
    unresolved = []
    for p, q in info["schedules"]:
        k = tuple(q["case"])
        assert k not in observed and possible(cases[k])
        x = cases[k]
        observed[k] = (p,q)
        append.update(validate(x,p,False))
        restore.update(validate(x,q,True))
        old = x.path[-1]
        t = q["rows"][len(x.path)-1]
        before = answer(old)
        expected = truth[question(x,old)]
        now = tuple(t[5:9]+t[12:18])
        assert now[0] == expected[0] and (before != expected or now == before)
        if now != expected:
            assert t[3] == 96 and t[14] == 3 and expected[6] == 4 and not t[-1]
            assert now[:6]+now[7:] == expected[:6]+expected[7:]
            unresolved.append(k)
        shadow.update(before=before==expected, after=now==expected, scores=before[0]==expected[0],
                      restored=now[0]==expected[0], error=abs(before[0]-expected[0]))
    assert len(observed) == 192
    assert unresolved == [(1,127,11),(1,4064,10),(7,3599,10)]
    assert [append[k] for k in ("hits","extra","rejected","changed")] == [2772,378,25,18]
    assert [restore[k] for k in ("hits","extra","rejected","changed")] == [2874,270,4,24]
    return cases, observed, append, restore, shadow


def pressure(cases, pairs, mode):
    def result(k):
        if k in pairs and mode:
            r = pairs[k][mode-1]
            choice, = [v[0] for v in r["offers"] if v[-1]]
            return choice, {v[0]: v[1:5] for v in r["offers"]}
        return cases[k].winner, cases[k].market

    stats = Counter()
    for j,m,t in cases:
        if t != 10:
            continue
        a, plain = result((j,m,10))
        b, more = result((j,m,11))
        assert list(plain) == [k for k in more if k != 8] and 8 in more
        stats.update(wins=b==8, other=b!=8 and a!=b)
        for k in plain:
            x,y = plain[k],more[k]
            stats.update(first=bool(x[1]) and not y[1], fewer=y[1]<x[1],
                         lost=max(x[1]-y[1],0), shallower=y[2]<x[2],
                         added=y[1]>x[1], gain=max(y[1]-x[1],0), deeper=y[2]>x[2])
    assert [stats[k] for k in ("wins","other","first","fewer","lost","shallower")] == (
        [22,15,0,163,239,3], [23,15,0,158,298,3], [24,13,0,162,282,0])[mode]
    return stats


def wide(record):
    # Include both prior corrections. The subsequent 330 common-input
    # masks used identical recorded trials (verify-requests194.py).
    old = {(j,m,t): q for j,m,t,_,q in read(base,"wide185")["rows"] if m}
    for j,m,t,_,_,q,*_ in read(base,"release186")["panels"]:
        old[j,m,t] = q
    prices = {(j,i,d):p for j,i,d,p in record["prices"]}
    checked = {(j,m,t):r for j,m,t,*r in record["wide"]}
    assert len(old) == 10890 and len(prices) == len(record["prices"]) == 466
    assert len(checked) == len(record["wide"]) == sum(r[0] for r in record["cases"]) == 3902
    assert sum(r[1] for r in record["cases"]) == 60512
    assert not checked.keys()-old.keys()
    current, counts, paths, requested = {}, Counter(), set(), set()
    for k, prior in old.items():
        j,m,t = k
        p, _, mask, n, failed, win = prior
        assert not failed and n
        ids = {i for i in range(13) if mask >> i & 1}
        unique = ids - ({8} if j == 6 and {5,8} <= ids else set())
        jobs = {(j,i,d) for i in unique for d in range(n)}
        paths.update(jobs)
        requested.update((j,i,d) for i in ids for d in range(n))
        saved = sum(prices[q] for q in jobs)
        possible = saved > 0 and 91 + (t==11) - p + saved >= 9*len(unique)
        assert not possible or k in checked
        cost, draws, unused, new, prefix, hits, live = checked.get(k, (p-saved,n,0,win,saved,saved,0))
        assert prefix == saved <= hits and cost <= 96 and not unused
        assert new in ids and win in ids and draws >= n
        if not possible:
            assert (cost,draws,unused,new,hits) == (p-saved,n,0,win,saved)
        if draws == n:
            assert cost == p - saved and new == win
        assert (k in checked) == bool(live)
        current[k] = (cost,draws,new)
        counts.update(affected=saved>0, saved=saved, expanded=draws>n, predicted=possible,
                      extra=draws-n, before=p, after=cost, changed=new!=win,
                      old=n, draws=draws, effects=hits, measured=hits if live else 0)
    assert len(paths) == 432 and len(requested) == 433
    (alias,) = requested - paths
    assert alias[:2] == (6,8) and (6,5,alias[2]) in paths
    assert counts["predicted"] == 3839
    assert counts["before"] == 882970 and counts["after"] == 867180
    assert counts["changed"] == 184 and counts["extra"] == 3839
    assert counts["effects"] == 100540 and counts["measured"] == 60512
    switches = Counter()
    for k,(p,n,winner) in current.items():
        j,m,t = k
        if t != 11:
            continue
        other = j,m,10
        a,b = old[k],old[other]
        _,draws,choice = current[other]
        before, after = a[3]<b[3], n<draws
        assert (a[5]==8 or a[5]==b[5]) and (winner==8 or winner==choice)
        assert (a[5]==8) == (winner==8)
        if winner != a[5]:
            switches[j,a[5],winner] += 1
        counts.update(u=winner==8, fewer_before=before, fewer_after=after,
                      new_gap=after and not before, closed=before and not after,
                      loss0=max(b[3]-a[3],0), loss1=max(draws-n,0))
    assert switches == Counter({(3,4,7):62, (3,10,7):20, (7,10,4):10})
    return counts, current


if __name__ == "__main__":
    print("original decisions", staged(read(local, "panels200")))
    cases, observed, append, restore, truth = narrow(read(local, "paths200"))
    print("append", append, "refine", restore, "archived answers", truth)
    for mode in range(3):
        print("paired tree", mode, pressure(cases, observed, mode))
    print("paired panels", wide(read(local, "wide200"))[0])
