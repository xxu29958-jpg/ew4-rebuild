"""Independent small verification by calendar simulation and adaptive tree enumeration."""
from collections import Counter, defaultdict
from fractions import Fraction as Q
from functools import lru_cache
from itertools import product
import json
from pathlib import Path
import random
import sys
from time import perf_counter_ns as clock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.commitments import Posting
from strategy_lab.computation import Probe, Reading
from strategy_lab.contingent import Preference
from strategy_lab.continuation import WorldSet
from strategy_lab.experiments import audit_experiments
from strategy_lab.timeline import Cash, Leg, Snapshot, Transfer, project

if not __debug__:
    raise RuntimeError("enable assertions")


def timeline(seed, stats):
    r = random.Random(seed)
    # Every task issues at a specific time and location. Cancellations
    # in the initial history do not make a vehicle available for reuse.
    events, opening, ready, positions = [], [], [], []
    cash = r.randint(0, 9)
    income = [r.randint(0,2) for _ in range(9)]
    prior, grants = [], []
    for i in range(3):
        at = r.randrange(3)
        dest, when = r.randrange(3), r.randint(2, 5)
        opening.append((i, at))
        positions.append(dest)
        released = r.randrange(2)
        ready.append(when if released else 99)
        claim = ("pending", i)
        def old(t, op, p=None, leg=None):
            return Transfer(t, (claim,op), 0, i, claim, op, p, leg)
        prior.extend((old(0,"assign",at),old(0,"depart",leg=Leg(at,dest,when))))
        if r.randrange(2):
            events.append((1,0,i,old(1,"invalidate")))
        events.append((when,1,i,old(when,"arrive",dest)))
        if released:
            events.append((when,2,i,old(when,"release",dest)))
    for k, n in enumerate(income):
        if n and k >= 1:
            grants.append((k,3,0,Cash("fund", Posting(k, ("credit",k), 0,"credit",n))))
    history = tuple(prior + [v[-1] for v in events if v[0] == 1])
    base = Snapshot("calendar", 0, 1, 1, tuple(opening), (("fund",cash),), history)
    background = sorted([e for e in events if e[0] > 1] + grants)
    tasks = []
    for j in range(3):
        start = r.randint(1,6)
        i = r.randrange(3)
        origin = r.choice((positions[i], r.randrange(3)))
        dest = r.randrange(3)
        end = start + r.randint(1,2)
        price = r.randint(1,7)
        tasks.append((start,j,i,origin,dest,end,price))
    calls = 0
    for mask in range(8):
        schedule = [e for e in tasks if mask >> e[1] & 1]
        pos, free = positions[:], ready[:]
        stock, valid = cash, True
        # Independent resource slots and origin recursion, in calendar order.
        occupied = [{t for t in range(1, min(9,when))} for when in ready]
        for t in range(1,9):
            stock += income[t]
            for start,j,i,origin,dest,end,price in schedule:
                if start != t:
                    continue
                needed = set(range(start,end))
                if occupied[i].intersection(needed) or pos[i] != origin:
                    valid = False
                occupied[i] |= needed
                pos[i], free[i] = dest, end
                stock -= price
                if stock < 0:
                    valid = False
        batch = background[:]
        for start,j,i,origin,dest,end,price in schedule:
            def add(t, rank, op, p=None, leg=None):
                batch.append((t,rank,j,Transfer(t,(j,op),0,i,j,op,p,leg)))
            add(start,5,"assign",origin)
            add(start,6,"depart",leg=Leg(origin,dest,end))
            add(end,1,"arrive",dest)
            add(end,2,"release",dest)
            batch.append((start,4,j,Cash("fund", Posting(start, (j,"pay"),0,"pay",price))))
        seq = tuple(q[-1] for q in sorted(batch, key=lambda k: k[:3]))
        t0 = clock()
        try:
            result = project(base, base, seq)
        except ValueError:
            assert not valid
            stats["rejected"] += 1
        else:
            assert valid and result.balances["fund"].stock == stock
            for i, a in result.assets.items():
                assert a.free == (free[i] <= 8) and a.place == pos[i]
            stats["valid"] += 1
            stats["joint"] += len(schedule) > 1
        stats.update(ns=clock()-t0, rows=len(history)+len(seq), sets=1)
        calls += len(schedule)
    # All routes are supplied. Calendar checks are arithmetic, not new transitions.
    stats.update(instances=1, candidates_checked=calls)


def rank(z, weights, weight, alpha):
    expanded = sorted(x for x,n in zip(z,weights) for _ in range(n))
    n = len(expanded)
    # Direct integration of the lower quantile on a refined grid.
    m = n*alpha.numerator
    return (1-weight)*Q(sum(expanded),n) + weight*Q(sum(expanded[i//alpha.denominator] for i in range(m)),m)


def computation(seed, stats):
    r = random.Random(seed)
    n, k, m = r.randint(2,4), r.randint(1,3), r.randint(2,3)
    atoms = tuple(range(n))
    weights = tuple(r.randint(1,3) for _ in atoms)
    w, alpha = r.choice((Q(), Q(1,4), Q(1,2), Q(1))), r.choice((Q(1,4), Q(1,3), Q(1,2), Q(1)))
    price = r.choice((0,Q(1,2),1,2))
    budget = r.randint(1,4)
    values = [[r.randint(-6,9) for _ in atoms] for _ in range(m)]
    reads = [[(r.choice((1,1,2)),r.randrange(2)) for _ in atoms] for _ in range(k)]
    reserve = [None if r.randrange(2) else r.randint(2,3) for _ in range(k)]
    need = [() if not i or r.randrange(3) else (r.randrange(i),) for i in range(k)]

    # Enumerate complete observable policy trees. Retain distinct root
    # choices even if observations, expenses and final outcomes match.
    @lru_cache(None)
    def all_trees(worlds, done, elapsed):
        result = set()
        for j in range(m):
            result.add((False,j,tuple((a, values[j][a]-elapsed*price, elapsed) for a in worlds)))
        for q in range(k):
            if q in done or not set(need[q]) <= set(done):
                continue
            if reserve[q] and reserve[q]+elapsed > budget:
                continue
            if max(reads[q][a][0] for a in worlds)+elapsed > budget:
                continue
            obs = {reads[q][a] for a in worlds}
            branches = []
            for receipt in sorted(obs):
                ids = tuple(a for a in worlds if reads[q][a] == receipt)
                options = all_trees(ids, done+(q,), elapsed+receipt[0])
                branches.append({z for _, _, z in options})
            for parts in product(*branches):
                result.add((True,q,tuple(sorted(t for p in parts for t in p))))
        return result

    start = clock()
    scores = {}
    full = all_trees(atoms, (), 0)
    for test,j,z in full:
        value = rank([u for _,u,_ in z], weights,w,alpha)
        cost = sum(weights[a]*p for a,_,p in z)
        scores[test,j] = max(scores.get((test,j),(value,-cost)), (value,-cost))
    top, saving = max(scores.values())
    truth = {op for op,v in scores.items() if v[0] == top}
    stats.update(trees=len(full), enumerator_ns=clock()-start)

    panel = WorldSet("entry","observer","passive",atoms)
    tasks = tuple(Probe(i,panel,tuple((a,Reading(*row[a])) for a in atoms),need[i],reserve[i])
                  for i,row in enumerate(reads))
    rows = tuple((j,tuple(enumerate(v))) for j,v in enumerate(values))

    def audit(cap, grid=None):
        begin = clock()
        result = audit_experiments(panel,tuple(enumerate(weights)),rows,tasks,budget,preference=Preference(w,alpha),
                                   price=price,expansions=cap,grid=grid)
        ns = clock()-begin
        outcome, charges = [], []
        for a in atoms:
            seq, used = [], 0
            p = result.policy
            while p.step.test:
                i = p.step.key
                assert i not in seq and set(need[i]) <= set(seq)
                seq.append(i)
                assert used + (reserve[i] or 0) <= budget
                dt,s = reads[i][a]
                used += dt
                assert used <= budget
                p = p.after(Reading(dt,s))
            outcome.append(values[p.step.key][a] - price*used)
            charges.append(used)
        assert result.value == rank(outcome,weights,w,alpha)
        assert result.peak_ticks == max(charges)
        assert result.expected_ticks == Q(sum(x*y for x,y in zip(weights,charges)),sum(weights))
        assert result.value <= top <= result.ceiling and truth <= {(s.test,s.key) for s in result.possible}
        if result.complete:
            assert {(s.test,s.key) for s in result.witnessed} == truth
        return result, ns

    ref, dt = audit(5000)
    assert ref.complete and ref.value == top and ref.expected_ticks == Q(-saving,sum(weights))
    cut, short = audit(r.randrange(4))
    approx, gridtime = audit(5000,(-16,-8,0,8,16))
    assert approx.ceiling - top <= w*(1-alpha)*8
    stats.update(instances=1, paid_peak=ref.peak_ticks, pay_paths=n, tied=len(truth)>1,
                 spends=ref.peak_ticks>0, gains=ref.value>ref.stop,
                 dp_ns=dt,states=ref.states,edges=ref.edges,knots=ref.thresholds,ops=ref.evaluations,
                 short_ns=short,frontier=cut.frontiers,short_complete=cut.complete,short_ops=cut.evaluations,
                 short_loss=cut.value<top,grid_ns=gridtime,grid_complete=approx.complete,
                 grid_ops=approx.evaluations,grid_loss=approx.value<top)
    stats["peak"] = max(stats["peak"],ref.peak_ticks)


if __name__ == "__main__":
    groups = defaultdict(Counter)
    if len(sys.argv) == 1:
        samples = [(k,i) for i in range(401,529) for k in ("timed","compute")]
    else:
        samples = [tuple(line.split()) for line in Path(sys.argv[1]).read_text().splitlines()
                   if line.startswith(("timed ", "compute "))]
    assert samples and len(set(samples)) == len(samples)
    for tag,key in samples:
        (timeline if tag == "timed" else computation)(int(key),groups[tag])
    print(json.dumps(groups, sort_keys=True))
