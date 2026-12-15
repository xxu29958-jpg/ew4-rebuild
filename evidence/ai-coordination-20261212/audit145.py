"""Read saved observations and check complete batches, per-visit charges and decision boundaries."""
from collections import Counter, defaultdict
from math import isqrt
from pathlib import Path
import sys
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from run145 import collect
if __name__ == '__main__':
    sys.path.insert(0, str(Path(sys.argv[2]) / 'tools'))
from strategy_lab.batches import integer_risk
from strategy_lab.competition import Decision, Entry
from strategy_lab.visits import Visit, ledger as tree_ledger
from strategy_lab.batches import Batch, Charge, ledger as batch_ledger


def flag(s):
    assert s in ("0", "1")
    return s == "1"


def check(z):
    rows, m, t, brief = z.candidates, z.meta, z.summary, z.brief
    b, variant = map(int, m[2:4])
    paid = int(t[2])
    assert paid == sum(map(int, t[9:12]))
    if not paid:
        assert not rows and not z.events and int(t[6]) == -1
        return
    assert m[4:6] == ["1", "1"]
    legal = {i: r for i, r in enumerate(rows) if flag(r[3])}
    assert all(int(r[5]) == 0 and r[20] for i, r in enumerate(rows) if i not in legal)
    optional = [i for i, r in legal.items() if flag(r[4])]
    ordinary = [i for i, r in legal.items() if not flag(r[4])]
    assert len(optional) <= 1 and all(i < z.prefix or flag(legal[i][19]) for i in ordinary)
    assert bool(optional) == flag(t[8]) == flag(m[22])
    route = 96 if variant == 2 else b
    panel = route >= 64 and len(ordinary) > route // 13
    probe = optional[0] if optional and route >= 64 else -1
    assert z.route == (int(panel), int(panel), probe)
    d = Decision(brief[1], b, tuple(map(int, t[9:12])), int(t[5]), int(t[4]), tuple(
        Entry(i, int(r[8]), int(r[6]), int(r[5]), i == int(t[6]), flag(r[4])) for i, r in legal.items()))
    trials, groups, visits, pending = [], [], [], None
    for v in z.events:
        if v[0] == "V":
            assert len(v) == 14 and pending
            i, draw, depth, cut, *data = map(int, v[1:])
            assert (i, draw) == (pending.root, pending.draw) and cut in (0, 1)
            visits.append(Visit(i, draw, pending.before, pending.limit, pending.after, pending.value,
                                pending.complete, depth, bool(cut), tuple(data[:3]), tuple(data[3:6]), tuple(data[6:])))
            pending = None
        elif v[0] == "E":
            assert len(v) in (10,11) and not pending
            origin = int(v[10]) if len(v)==11 else None
            event = Charge(*map(int, v[1:9]), flag(v[9]), origin)
            trials.append(event)
            if event.stage == 2:
                pending = event
        else:
            assert len(v) == 5 and v[0] == "P" and not pending
            groups.append(Batch(*map(int, v[1:4]), flag(v[4])))
    assert not pending
    n = len(legal)
    screen = trials[:n]
    assert {e.root for e in screen} == set(legal)
    for j, e in enumerate(screen):
        assert (e.stage, e.draw, e.before, e.after, e.complete, e.reused) == (0, 0, j, j + 1, True, 0)
    stats = Counter(paid=paid, rows=len(rows), legal=n, ordinary=len(ordinary), rejected=len(rows)-n,
                    decisions=1, screen=n, contender=d.spent[1], final=d.spent[2],
                    applied=int(brief[22] == "1"), optional=len(optional), u_won=int(d.winner.optional),
                    widening=sum(i >= z.prefix for i in ordinary), tree=int(not panel), panel=int(panel))
    seen, accepted = set(), set()
    if panel:
        assert not visits
        log = batch_ledger(d, trials, groups, projections=getattr(z, "projections", None),
                           finish_started=getattr(z, "finish_started", False))
        assert t[3] == {1: "staged_comparable_screen_fallback", 3: "staged_shared_panel_ply3_fallback",
                        4: "staged_shared_panel_ply4"}[log.depth]
        width = max(n, min(b // 4, 9 + (isqrt(b) // 2 if b >= 64 else 0)))
        assert log.limit == b - (width - n)
        stats.update(ply3=log.draws[0], ply4=log.draws[1], panel_limit=log.limit, excluded=log.incomplete_cost,
                     excluded_rows=log.incomplete_rows, excluded_upgrade=log.unused_upgrade_cost,
                     incomplete=sum(not g.complete for g in groups), reserved=b-log.limit,
                     reused1=sum(e.reused == 1 for e in trials), reused3=sum(e.reused == 3 and e.shared_from is None for e in trials),
                     ply3_fallback=int(log.depth == 3), screen_fallback=int(log.depth == 1))
        shared = sum(e.shared_from is not None for e in trials)
        if shared:
            stats["shared"] = shared
        eligible = set(log.eligible)
        vals = log.values
        for e in trials[n:]:
            seen.add(e.root)
        accepted = {e.key for e in d.entries if e.stage >= 2}
    else:
        assert t[3] == "ismcts_ucb" and not groups and len(trials) == n + len(visits)
        assert all(e.limit == b for e in screen)
        tree_ledger(d, visits)
        vals = defaultdict(list)
        canonical = sum(i < z.prefix for i in legal)
        expansion = {e.root: j + 1 for j, e in enumerate(screen[canonical:])}
        assert all(e.root < z.prefix for e in screen[:canonical]) and all(i >= z.prefix for i in expansion)
        ordinary_draw = 0
        for j, (e, v) in enumerate(zip(trials[n:], visits)):
            assert e.stage == 2 and e.reused == 0
            if e.root in expansion:
                assert 4 * expansion[e.root] ** 2 <= j
            if probe >= 0 and canonical > 1 and e.root != probe:
                if e.root not in seen and e.root in expansion:
                    ordinary_draw = max(ordinary_draw, 4 * expansion[e.root] ** 2)
                assert e.draw == ordinary_draw
                ordinary_draw += 1
            else:
                assert e.draw == j
            seen.add(e.root)
            if v.accepted:
                vals[e.root].append(v.value)
        eligible = accepted = set(vals)
        stats.update(tree_attempts=len(visits), cuts=sum(v.reply_cut for v in visits),
                     tree_reject=sum(not v.accepted for v in visits),
                     excluded=sum(v.after-v.before for v in visits if not v.accepted),
                     cap512=int(len(visits) == 512), no_valid=len(set(ordinary) - accepted))
    for i, r in legal.items():
        values = vals.get(i, ())
        assert int(r[21]) == len(values), (brief[0], i, r[21], len(values))
        if values:
            assert integer_risk(values) == tuple(map(int, r[11:13]))
    assert d.winner.key in eligible and d.finalists == len(eligible)
    def rank(i):
        return int(legal[i][14]), int(legal[i][10])
    assert rank(d.winner.key) == max(map(rank, eligible))
    stats.update(ordinary_attempt=sum(i in seen for i in ordinary),
                 ordinary_support=sum(i in accepted for i in ordinary),
                 ordinary_adjudicated=sum(i in eligible for i in ordinary),
                 ordinary_stage4=sum(int(legal[i][7]) >= 4 for i in ordinary),
                 ordinary_screen=sum(i not in accepted for i in ordinary),
                 ordinary_untried=sum(i not in seen for i in ordinary),
                 missing_prefix=sum(i not in accepted and i < z.prefix for i in ordinary),
                 missing_wide=sum(i not in accepted and i >= z.prefix for i in ordinary),
                 u_adjudicated=sum(i in eligible for i in optional), u_support=sum(i in accepted for i in optional),
                 unspent=b-paid, support=sum(len(r) for r in vals.values()))
    assert stats["ordinary_support"] + stats["ordinary_screen"] == len(ordinary)
    z.tried = {legal[i][18] for i in seen}
    z.accepted = {legal[i][18] for i in accepted}
    z.eligible = {legal[i][18] for i in eligible}
    z.stats = stats
    return stats


def check_arm(data):
    sums = Counter()
    for k, z in data.items():
        try:
            if not hasattr(z, "stats"):
                check(z)
            sums.update(z.stats)
        except Exception:
            print("failed", k, z.brief[14:22], flush=True)
            raise
    return sums


if __name__ == "__main__":
    controls, arms = collect(Path(sys.argv[1]))
    for b, options in arms.items():
        for i, arm in enumerate(options):
            print(b, i, dict(check_arm(arm)))
