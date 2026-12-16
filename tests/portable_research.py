"""Exercise the portable research library without a game evaluator or game data."""
from hashlib import sha256
import json
import math
from pathlib import Path
import sys
import tempfile
import warnings

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab import alpha_rank as rank
from strategy_lab import diversity as qd
from strategy_lab import optimization as opt
from strategy_lab import statistics as stats
from strategy_lab.artifacts import atomic_json


def require(ok):
    if not ok:
        raise AssertionError("research invariant failed")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise RuntimeError("invalid experiment accepted")


def study(root, mode):
    space = qd.Space(4, 1, 20, ((4, 10, 4, 2), (12, 2, 1, 1)))
    # Nine children per generation leave a pending Gaussian value at the checkpoint.
    settings = dict(n_init=7, batch_size=9, sigma_iso=2.0, sigma_line=0.3,
                    seed=19, experiment="allocation.v1")
    def archive():
        return qd.MapElitesArchive(mode=mode, grid_bins=4, cvt_k=8,
                                   cvt_centroids=qd.build_cvt_centroids_3d(8, 1, 60, 2)
                                   if mode == "cvt3d" else None)

    proposals = {}

    def evaluate(g, eid):
        proposals[eid] = tuple(g)
        # Competing ways to allocate finite hours to four service lines.
        value = sum(min(x, cap) for x, cap in zip(g, (3, 9, 8, 5))) - max(0, sum(g) - 27)
        return [g[0] / 20, g[1] / 20, g[2] / 20], value, {"eid": eid}

    golden = archive()
    qd.run_map_elites(evaluate, golden, space, n_generations=3, **settings)
    original = proposals.copy()
    proposals.clear()
    ckpt = root / (mode + ".json")
    other = archive()
    qd.run_map_elites(evaluate, other, space, n_generations=1, max_workers=3,
                      checkpoint_path=ckpt, **settings)
    loaded = json.loads(ckpt.read_text())
    require(loaded["resume"]["rng"][2] is not None)
    # JSON object order must not become a hidden dependency of parent sampling.
    ckpt.write_text(json.dumps(loaded, sort_keys=True))
    resumed = qd.MapElitesArchive.load(ckpt)
    require(resumed.total_evaluations == 16 and resumed.experiment == settings["experiment"])
    for invalid in ({"seed": 20}, {"experiment": "allocation.v2"}):
        reject(lambda: qd.run_map_elites(evaluate, resumed, space, **(settings | invalid)))
    reject(lambda: qd.run_map_elites(evaluate, resumed, qd.Space(3, 1, 20), **settings))
    reject(lambda: qd.run_map_elites(lambda g, i: ([0., 0., 0.], float("nan"), {}), resumed, space, **settings))
    require(resumed.to_dict() == other.to_dict())
    qd.run_map_elites(evaluate, resumed, space, n_generations=2, max_workers=2, **settings)
    require(len(proposals) == 34 and proposals == original)
    require(resumed.total_evaluations == 34 and resumed.to_dict() == golden.to_dict())
    require(list(resumed.cells) == list(golden.cells))
    loaded["total_evaluations"] += 1
    ckpt.write_text(json.dumps(loaded))
    reject(lambda: qd.MapElitesArchive.load(ckpt))
    old = root / "old.json"
    atomic_json(old, other.to_dict())
    digest = sha256(old.read_bytes()).digest()
    reject(lambda: atomic_json(old, {"oops": float("inf")}))
    require(sha256(old.read_bytes()).digest() == digest)
    with warnings.catch_warnings(record=True) as log:
        warnings.simplefilter("always")
        legacy = qd.MapElitesArchive.load(old)
        require(legacy.to_dict() == other.to_dict())
        qd.run_map_elites(evaluate, legacy, space, n_generations=1, **settings)
        require(len(log) == 1 and "Legacy archive" in str(log[0].message))
    return golden


def pool_changes():
    from dataclasses import replace
    from strategy_lab.competition import ScoredPool, crossed_values

    a = ScoredPool(("one view", 96), ("stay", "late", "hold"), "stay")
    b = replace(a, keys=("late", "first"), chosen="first")
    rows = [("stay", 30, 30), ("hold", 30, 41), ("late", 20, 25), ("first", 50, 27)]
    c = crossed_values(a, b, reversed(rows))
    require(c.maxima == ((30, 41), (50, 27)) and c.winners[0][0] == ("stay", "hold"))
    require((c.revaluation, c.support_change, c.interaction, c.selected_change) == (11, -14, -34, -3))
    v = crossed_values(replace(a, chosen="late"), replace(b, chosen="late"), rows)
    require(v.regrets == (10, 2) and v.selected_change == 5)
    # With only one axis known even the sign of the other can change.
    reject(lambda: crossed_values(a, b, rows[:-1]))
    reject(lambda: crossed_values(a, b, rows + [rows[0]]))
    reject(lambda: crossed_values(a, b, rows + [("other", 1, 2)]))
    reject(lambda: crossed_values(a, b, rows[:-1] + [("first", False, 1)]))
    reject(lambda: crossed_values(a, b, rows[:-1] + [("first", 1, None)]))
    reject(lambda: crossed_values(a, replace(b, scope=("one view", 97)), rows))
    reject(lambda: crossed_values(a, replace(b, chosen="gone"), rows))
    reject(lambda: crossed_values(a, replace(b, keys=("first", "first")), rows))
    d = crossed_values(a, b, [(k, -2**80, -2**80) for k, _, _ in rows])
    require(d.selected_change == 0 and d.winners[1][0] == b.keys)


def comparisons():
    from dataclasses import replace
    from strategy_lab.competition import Decision, DrawContrast, Entry, compare_versions

    x, y = Entry("x", 3, 2, 4, True), Entry("y", 2, 1, 2, False)
    z = Entry("z", 1, 1, 1, False, True)
    a = Decision((1, 2), 8, (2, 4), 1, 2, (x, y))
    b = replace(a, spent=(3, 4), entries=(x, y, z))
    c = replace(a, shared_draws=3)
    t = compare_versions(a, b, c, b)
    require(t.common_loss and t.matched_loss and t.draws.transition == "introduced")
    require(t.draws.change == (1, 0) and t.draws.new_deficit == "relative_only")
    u = compare_versions(a, b, a, replace(b, shared_draws=1))
    require(u.draws.new_deficit == "absolute_loss")
    require(DrawContrast(1, 0, 3, 3).transition == "removed")
    require(DrawContrast(1, 0, 3, 1).transition == "remains")
    require(DrawContrast(1, 2, 0, 0).transition == "neither")
    require(not compare_versions(a, a, c, c).common_loss)
    require(not compare_versions(a, b, c, replace(b, entries=(x, y, replace(z, key="w")))).common_loss)
    v = compare_versions(a, b, c, replace(b, entries=(x, z, y)))
    require(v.common_loss and not v.matched_loss)
    w = replace(b, entries=(replace(x, selected=False), y, replace(z, selected=True)))
    require(not compare_versions(a, b, c, w).common_loss)
    reject(lambda: compare_versions(a, b, c, replace(b, case=(2, 1))))
    reject(lambda: compare_versions(a, b, replace(c, budget=9), replace(b, budget=9)))
    reject(lambda: compare_versions(a, replace(a, entries=(x, replace(y, optional=True))), c, b))
    reject(lambda: DrawContrast(2, -1, 1, 2))
    reject(lambda: DrawContrast(2, False, 1, 2))


def paths():
    from dataclasses import replace
    from strategy_lab.competition import Decision, Entry
    from strategy_lab.visits import Visit, compare_visits, ledger

    first = Visit("x", 0, 2, 10, 5, 15, True, 4, False, (1, 0, 1), (1, 1, 1), (3, 7, -1))
    clear = Visit("y", 1, 5, 10, 6, 6, True, 1, False, (0, 0, 0), (0, 0, 0), (0, 0, 0))
    second = replace(first, before=6, after=9, draw=2, value=16)
    events = (first, clear, second)
    x, y = Entry("x", 3, 2, 7, True), Entry("y", 2, 1, 2, False)
    control = Decision("state", 10, (2, 0, 7), 2, 0, (x, y))
    missing = Visit("z", 1, 7, 8, 8, 30, False, 1, True, (0, 0, 0), (0, 0, 0), (0, 0, 0))
    partial = Visit("x", 2, 8, 10, 10, 18, True, 3, True, (1, 0, 0), (1, 1, 0), (1, 7, 0))
    alt = (replace(first, before=3, after=6), replace(clear, before=6, after=7), missing, partial)
    treatment = replace(control, spent=(3, 0, 7), entries=(replace(x, cost=6), y, Entry("z", 1, 0, 2, False, True)))
    from strategy_lab.visits import first_fork

    def fork(rows=alt, d=treatment):
        return first_fork(control, iter(events), d, iter(rows))

    split = fork()
    require((split.reason, split.common, split.before, split.after) == ("path", 2, second, partial))
    require((split.prior_paid, split.ordinary_paid, split.optional_paid) == (6, 6, 2))
    require(fork((replace(alt[0], draw=3), *alt[1:])).reason == "draw")
    require(fork((replace(alt[0], value=0), *alt[1:])).reason == "value")
    require(fork(events, control).reason == "same")
    sooner = (replace(alt[1], before=3, after=4), replace(alt[0], before=4, after=7), *alt[2:])
    require(fork(sooner).reason == "allocation")
    ended = replace(treatment, spent=(3, 0, 5), entries=(replace(x, visits=1, cost=4), *treatment.entries[1:]))
    require(fork(alt[:-1], ended).reason == "stop" and fork(alt[:-1], ended).optional_paid == 2)
    reject(lambda: fork(alt, replace(treatment, case="unpaired")))
    counts = compare_visits(control, events, treatment, alt)
    require(counts["matched"] == counts["valid"] == 3 and counts["new_cut"] == 1)
    require(counts["changed_return"] == counts["changed_reply_key"] == 1)
    require(counts["shallower"] == counts["shallower_at_same_stage_and_visits"] == 1)
    reject(lambda: ledger(control, events[:-1]))
    reject(lambda: ledger(control, events[:2] + (replace(second, draw=0),)))
    reject(lambda: ledger(control, events[:2] + (replace(second, limit=11),)))
    reject(lambda: ledger(control, (clear, first, second)))
    reject(lambda: ledger(control, (replace(first, root="y"), clear, second)))
    reject(lambda: ledger(replace(control, finalists=1), events))
    reject(lambda: compare_visits(control, events, replace(treatment, case=2), alt))
    reject(lambda: compare_visits(control, events, replace(treatment, entries=treatment.entries[::-1]), alt))
    reject(lambda: replace(first, accepted=False))
    reject(lambda: replace(first, depth=3))
    reject(lambda: replace(first, spent=(1, 1, 1)))
    reject(lambda: replace(first, choices=(1, 0, 1)))
    reject(lambda: replace(clear, keys=(0, 0, 7)))
    reject(lambda: replace(first, reply_cut=True))
    reject(lambda: replace(first, draw=True))

    from strategy_lab.visits import check_tree_reuse

    # Identical draw number and compatible local effect, distinct payoffs.
    peer = replace(first, root="y", before=5, after=8, value=6)
    old = Decision("same", 9, (2, 0, 6), 2, 0,
                   (Entry("x", 3, 1, 4, True, True), Entry("y", 3, 1, 4, False)))
    source = replace(first, limit=9)
    peer = replace(peer, limit=9)
    twin = replace(peer, after=7, spent=(0, 0, 1), reused_steps=1, limit=8)
    add = replace(clear, before=7, after=8, limit=9, extension=True)
    opened = replace(old, entries=(old.entries[0], replace(old.entries[1], visits=2)))
    unchanged = (source, peer)
    longer = (source, twin, add)
    report = check_tree_reuse(old, unchanged, opened, longer)
    require(report["prior"] == 2 and report["saved"] == report["votes"] == 1)
    reject(lambda: check_tree_reuse(old, unchanged, opened, (source, replace(twin, value=15), add)))
    reject(lambda: check_tree_reuse(old, unchanged, opened, (source, replace(twin, reused_steps=2), add)))
    reject(lambda: ledger(opened, (replace(source, draw=3), twin, add)))
    reject(lambda: ledger(opened, (replace(source, limit=5, reply_cut=True), twin, add)))
    reject(lambda: ledger(opened, (source, twin, replace(add, reused_steps=1))))
    reject(lambda: check_tree_reuse(old, unchanged, opened, (source, twin, replace(add, extension=False))))
    reject(lambda: check_tree_reuse(old, unchanged, replace(opened, case="another"), longer))
    reject(lambda: replace(peer, reused_steps=True))
    reject(lambda: replace(peer, reused_steps=-1))
    # Spending an unpaired final credit is a separate declaration.
    final = replace(old, spent=(2, 0, 7), entries=(old.entries[0], replace(old.entries[1], visits=2, cost=5)))
    one = (source, peer, replace(add, before=8, after=9))
    reject(lambda: check_tree_reuse(old, unchanged, final, one))
    require(check_tree_reuse(old, unchanged, final, one, last_opening=True)["votes"] == 1)
    reject(lambda: replace(partial, spent=(0, 0)))
    reject(lambda: replace(missing, spent=(0, 0, 1)))

    # One extra visit can be supported at the exact cap, or pending at
    # any selector. Neither profile may disappear from the paid ledger.
    paid = replace(first, composed_leaves=3)
    extra = replace(second, after=10, spent=(1, 0, 2), extension=True)
    settled = replace(control, spent=(2, 0, 8), entries=(replace(x, cost=8), y))
    require(len(ledger(settled, (paid, clear, extra))) == 3)
    waiting = replace(settled, entries=(replace(x, cost=8, visits=1), y))
    pending = replace(extra, accepted=False, pending_layer=4)
    held = replace(pending, depth=3, pending_layer=3, spent=(1, 2, 0), choices=(1, 1, 0), keys=(3, 7, 0))
    early = replace(held, reply_cut=True, pending_layer=2, spent=(3, 0, 0))
    for end in (pending, held, early):
        require(len(ledger(waiting, (paid, clear, end))) == 3)
        reject(lambda: replace(end, accepted=True))
        reject(lambda: replace(end, extension=False))
        reject(lambda: replace(end, limit=11))
        reject(lambda: ledger(settled, (paid, clear, end)))
        reject(lambda: ledger(waiting, (first, clear, end)))
    reject(lambda: replace(pending, pending_layer=3))
    reject(lambda: replace(extra, pending_layer=True))
    reject(lambda: replace(clear, composed_leaves=1))
    reject(lambda: replace(paid, composed_leaves=-1))
    reject(lambda: replace(early, pending_layer=3))
    reject(lambda: replace(held, composed_leaves=1))
    reject(lambda: ledger(settled, (replace(paid, composed_leaves=2), clear, extra)))

    from strategy_lab.visits import CommonOpening, OpeningColumn, opening_columns
    proof = CommonOpening(control.case, frozenset(("x", "y")))
    reject(lambda: opening_columns(control, events, proof))
    reject(lambda: opening_columns(treatment, alt, proof))
    short = replace(control, entries=(replace(x, stage=2), y))
    resolved = (replace(clear, root="x", draw=0, before=2, after=5, spent=(2, 0, 0)), clear,
                replace(clear, root="x", draw=1, before=6, after=9, spent=(2, 0, 0)))
    # Both did the work for draw 1. The common evidence has just two columns.
    group = opening_columns(short, resolved, proof)
    require(group == (OpeningColumn(0, 6, ("x",)), OpeningColumn(1, 6, ("y", "x"))))
    changed = resolved[:2] + (replace(resolved[-1], value=5),)
    reject(lambda: opening_columns(short, changed, proof))
    hit = resolved[:2] + (replace(resolved[-1], limit=9),)
    reject(lambda: opening_columns(short, hit, proof))
    reject(lambda: opening_columns(short, resolved, replace(proof, case="another view")))
    reject(lambda: opening_columns(short, resolved, replace(proof, members=frozenset(("x",)))))
    reject(lambda: opening_columns(short, resolved, replace(proof, members=frozenset(("x", "z")))))
    reject(lambda: opening_columns(short, resolved, None))


def slices():
    from strategy_lab.slices import minimax_gap, simulate
    require([minimax_gap(n, 96) for n in range(1, 9)] == [0, 24, 28, 29, 30, 30, 31, 31])
    for n in range(1, 9):
        require(minimax_gap(n, 3 * n) == 2 * n - 2)
        for b in range(3 * n, 97):
            for policy in ("paid", "certified"):
                sample = simulate((b + 1,) + (1,) * (n - 1), b, policy=policy)
                require(sample.water_level == b + 1 - n and sample.finished == n - 1)
                require(sample.gap == minimax_gap(n, b) and sum(sample.paid) <= b)
    require(simulate([20, 1], 20, policy="equal").gap == 9)
    require(simulate([20, 1], 20).gap == 5)
    require(simulate([1, 3], 12).water_level == 12)
    require(simulate([4, 4], 9).finished == 2 and simulate([4, 4, 1], 9).finished == 1)
    demand = (32, 7, 4, 12, 42, 50, 44, 11)
    left = simulate(demand, 55)
    right = simulate(demand, 55, policy="certified")
    require(left.caps == (30, 6, 4, 3, 3, 3, 3, 3))
    require(right.caps == (30, 6, 3, 3, 3, 3, 3, 4) and left.finished == right.finished + 1)
    for n, b in [(1, True), (True, 3), (1, 3.0), (0, 3), (9, 96), (8, 23), (1, 97)]:
        reject(lambda: minimax_gap(n, b))
    for work in [(), (0,), (True,), (14,), (4.0,)]:
        reject(lambda: simulate(work, 12))
    reject(lambda: simulate((1,), 3, policy="unknown"))


def reuse():
    from strategy_lab.replay import audit_reuse, ReuseAudit

    # Equal distance, rank and immediate strength can mask a different next budget.
    offers = [("left", (3, -19, 60), (-1, 3, 4)), ("right", (3, -19, 60), (8, 0, 6)),
              ("alternative", (3, -19, 60), (8, 0, 6)), ("pending", (3, -19, 60), None)]
    observations = [("start", *offer) for offer in offers]
    observations.append(("other", *offers[0]))
    require(audit_reuse(observations) == ReuseAudit(5, 2, 1, 2, 3, ((0, 1),)))
    # Equal next budget is insufficient for reusing the complete settlement.
    pair = [("s", 0, (3, -22), (8, 0, 6)), ("s", 1, (3, -22), (-1, 1, 6))]
    require(audit_reuse(pair).conflicts == 1)
    require(audit_reuse((s, i, k, v[-1]) for s, i, k, v in pair).matches == 1)
    rows = [("x", i, (), v) for i, v in enumerate((None, None, 0, False, -0., 0., 0))]
    require(audit_reuse(rows) == ReuseAudit(7, 1, 1, 9, 11, ((2, 3),)))
    reject(lambda: audit_reuse([]))
    reject(lambda: audit_reuse(pair + pair))
    for invalid in (math.inf, (math.nan,), None, [], {}):
        reject(lambda: audit_reuse([("s", 1, invalid, 0)]))
        reject(lambda: audit_reuse([("s", 1, 0, (invalid,))]))


def main():
    reuse()
    slices()
    comparisons()
    pool_changes()
    paths()
    with tempfile.TemporaryDirectory() as d:
        a = study(Path(d), "grid2d")
        study(Path(d), "cvt3d")
    targets = (("left", (0.2, 0.5), ((0, 0.5), (0, 1))), ("right", (0.8, 0.5), ((0.5, 1), (0, 1))))
    result = qd.extract_quadrant_archetypes(a, targets)
    require(len(result["archetypes"]) == 2 and result["meets_separation_gate"])
    payoffs = [[0, -1, 1], [1, 0, -1], [-1, 1, 0]]
    pi = rank.alpha_rank_singlepop(payoffs, 2.0)["pi"]
    require(all(abs(p - 1 / 3) < 1e-10 for p in pi))
    band = opt.interval_loss([("delay", "store2", 7., (2., 5.))], {"delay": 3.})
    require(band["total_loss"] == 12.)
    reject(lambda: opt.interval_loss([("delay", "store2", math.nan, (2., 5.))], {"delay": 3.}))
    loss = opt.SimpleCMAES([0.2, 0.6], 0.1, [(0, 1)] * 2, seed=21)
    require(loss.optimize(lambda g: (g[0] - g[1]) ** 2, generations=10)[1] < 0.005)
    pairs = [(1, 0, 2., 1.), (1, 1, 3., 2.), (2, 0, 2., 7.)]
    paired = stats.paired_differences(pairs, 81)
    require(paired["groups"] == 2 and paired["paired_delta"]["mean"] == 1 and paired["ci95"] == [-1., 5.])
    require(stats.paired_differences(pairs[:2], 81)["ci95"] is None)
    reject(lambda: stats.paired_differences(pairs + pairs, 81))
    # A long run and a short run have identical influence on the primary comparison.
    sample = [(4, "a", 1., 0., 1.), (4, "b", 0., 1., 0.), (3, "a", 0., 0., 2.)]
    result = stats.paired_group_mse(sample, 818)
    require(result["rows"] == 3 and result["groups"] == 2)
    require(result["reference"] == .5 and result["alternative"] == 2.)
    require(result["paired_delta"]["mean"] == 1.5 and result["ci95"] == [-1., 4.])
    require(result["sign_p_two_sided"] == 1. and result["improved"] == result["degraded"] == 1)
    require(stats.paired_group_mse(sample[:1], 818)["ci95"] is None)
    require(stats.paired_group_mse([], 818)["skipped"])
    require(stats.exact_sign_test_p(600, 600)[0] == 1.)
    reject(lambda: stats.paired_group_mse(sample + sample[:1], 818))
    reject(lambda: stats.paired_group_mse([(1, "a", 1., math.nan, 0.)], 818))
    print("OK: independent four-variable search, two archives, exact resume, rank and paired statistics")


if __name__ == "__main__":
    main()
