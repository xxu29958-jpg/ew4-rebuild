"""No 1805 game files. Match each original proposal by its authenticated plan, never by its rank."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import json
import runpy
import sys

if not __debug__:
    raise RuntimeError("enable checks")
here = Path(__file__).resolve().parent
report = Path(sys.argv[1]) if len(sys.argv) > 1 else here
sys.path[:0] = [str(here), str(report), str(report.parents[1] / "tools")]
from strategy_lab.batches import Batch, Charge, PanelRun, compare_reuse
from strategy_lab.competition import Decision, Entry


def panel(context, keys, inputs, arm, finish):
    _, metrics, roots, costs, panels = arm
    paid, s, middle, final, count, winner = metrics
    assert paid == s + middle + final
    entries = tuple(Entry(keys[i], stage, visits, bill, i == winner, bool(probe))
                    for i, stage, visits, bill, *_, probe in roots)
    assert set(keys) == set(inputs) == {t[0] for t in roots}
    charges = tuple(Charge(p, keys[i], d, before, after, cap, cached, value, complete,
                           None if source is None else keys[source])
                    for p, i, d, before, after, cap, cached, value, complete, source in costs)
    batches = tuple(Batch(*values) for values in panels)
    decision = Decision(tuple(context), 96, (s, middle, final), sum(e.stage == 3 for e in entries), count, entries)
    return PanelRun(decision, charges, batches, {keys[i]: v for i, v in inputs.items()}, finish)


def verify():
    history = runpy.run_path(str(report / "verify-requests194.py"))
    raw = history["load"]()
    inputs = history["equivalence"](raw)
    bindings = json.loads((here / "bindings196.json").read_bytes())
    assert bindings["source"] == sha256((report / "requests194.json").read_bytes()).hexdigest()
    snapshots = {j: (context, dict(keys)) for j, context, keys in bindings["rows"]}
    assert len(snapshots) == len(bindings["rows"]) == 79
    orders = json.loads((report / "commitments195.json").read_bytes())["local"]
    for r in orders:
        assert snapshots[r["id"]][1][r["slot"]] == r["identity"]
    paths = json.loads((report / "admission185.json").read_bytes())["rows"]
    released = {r[0] for r in json.loads((report / "release186.json").read_bytes())["stored"]}
    totals, misses, shorter, limits = Counter(), {}, [], Counter()
    partial = []
    for j, tag, turn, seat, metrics, lost, n, arms in raw["rows"]:
        if not arms:
            continue
        context, keys = snapshots.pop(j)
        assert context[0].startswith(paths[j][0])
        assert len(set(keys.values())) == len(keys) and all(len(bytes.fromhex(k)) == 32 for k in keys.values())
        finish = paths[j][0] in released
        runs = []
        for i, arm in enumerate(arms):
            release = i != 0 or finish
            # Reconstruction here also checks per-root risk and the recorded winner.
            history["check"](j, arm, inputs[j], release)
            runs.append(panel(context, keys, inputs[j], arm, release))
        old, probe, current = runs
        bad = compare_reuse(old, probe)
        if not bad.preserved:
            assert not bad.changed_choice and "eligible" in bad.differences and bad.saved is None
            misses[j] = bad.differences
        if bad.rounds[0] > bad.rounds[1]:
            shorter.append(j)
        good = compare_reuse(old, current)
        assert good.preserved and not good.changed_choice and good.saved >= 0
        limits[good.final_limits] += 1
        assert good.final_limits[0] <= good.final_limits[1] == 96
        # Reuse archived completed panels only. No control row needed the release.
        cap, actual = good.final_limits
        assert not lost and old.charges[-1].after <= cap
        if cap < actual:
            assert old.charges[-1].after < cap
            for trial in (probe, current):
                if trial.charges[-1].after >= cap:
                    assert not trial.batches[-1].complete and not trial.charges[-1].complete
                    assert trial.charges[-1].before < cap
                    partial.append((j, trial.charges[-1].after - cap))
        assert good.accepted[0] == n and good.prefix_cost[0] == good.spent[0]
        totals.update(cases=1, offers=len(keys), saved=good.saved, lower=good.saved > 0,
                      deeper=good.rounds[1] > good.rounds[0], added=good.accepted[1] - n,
                      spent_after_prefix=good.spent[1] - good.prefix_cost[1],
                      excluded=good.excluded[1] - good.excluded[0])
    assert not snapshots
    assert partial == [(79, 2), (79, 2), (259, 2), (259, 2)]
    assert totals == Counter(cases=79, offers=830, saved=728, lower=69, deeper=35,
                             added=586, spent_after_prefix=1071, excluded=42)
    assert sorted(misses) == [34, 69, 112, 126, 148, 208, 284, 345, 393, 424, 425]
    assert sorted(shorter) == [69, 284, 424]
    print("unguarded", sorted(misses), "shorter", shorter)
    print("recorded final limits", sorted(limits.items()))
    print("guarded", dict(totals))


if __name__ == "__main__":
    verify()
