"""Reconcile full-charge, no-tail and protected tails with the portable ledger.
No game, save, random generator or engine necessary.
"""

from collections import Counter, defaultdict
from pathlib import Path
import sys
import json
import hashlib

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.batches import Charge, Batch, PanelRun, compare_reuse
from strategy_lab.competition import Entry, Decision


def expand(base, treatment):
    if treatment is None:
        return base
    rows, _, events, panels = base
    changes, n, extra, ends = treatment
    index = {r[0]: r for r in rows}
    assert len(index) == len(rows)
    seen = set()
    for i, paid, visits, score, winner in changes:
        r = index[i]
        assert i not in seen
        seen.add(i)
        index[i] = [i, r[1], paid, visits, r[4], r[5], score, winner]
    return [list(index.values()), n, events + extra, panels + ends]


def ledger(case, raw, extension, *, resolves_at_limit=False):
    roots, n, events, panels = raw
    paid = Counter()
    entries = []
    for i, kind, cost, visits, stage, depth, _, chosen in roots:
        assert kind in ("U", "P", "W") and stage in (1, 2, 3) and depth == (1, 3, 4)[stage - 1]
        assert chosen in (0, 1)
        entries.append(Entry(i, stage, visits, cost, bool(chosen), kind == "U"))
    proof = {e.key: e.key for e in entries}
    trials = []
    counts = {}
    for ph, i, k, before, r, cap, prior, val, ok, alias, hits in events:
        assert ok in (0, 1) and alias >= -1
        paid[ph] += r - before
        trials.append(
            Charge(ph, i, k, before, r, cap, prior, val, bool(ok), alias if alias >= 0 else None, hits)
        )
        if hits:
            counts[i, k] = hits
        # Reconstruct the equivalences reported by the adapter.
        # A numeric ledger cannot certify domain equality on its own.
        if alias >= 0:
            a, b = proof[i], proof[alias]
            for root in proof:
                if proof[root] == a:
                    proof[root] = b
    assert all(p[-1] in (0, 1) for p in panels)
    batches = tuple(Batch(p, d, k, bool(g)) for p, d, k, g in panels)
    dem = Decision(
        case, 96, tuple(paid[x] for x in (0, 3, 4)), sum(e.stage == 3 for e in entries), n, tuple(entries)
    )
    run = PanelRun(dem, tuple(trials), batches, proof, True, counts, extension, resolves_at_limit)
    support = run.support()
    assert support.depth == 4 and support.draws[1] == n
    totals = {r[0]: r[6] for r in roots if r[0] in support.eligible}
    assert totals[dem.winner.key] == max(totals.values())
    return run, support


def verify(row):
    case = (row["group"], row["index"], row["info"])
    a = row["base"]
    b = expand(a, row["full"])
    c = expand(a, row["split"])
    old, x = ledger(case, a, False)
    full, y = ledger(case, b, False)
    split, z = ledger(case, c, True)
    gain = compare_reuse(old, split)
    same = compare_reuse(full, split)
    assert gain.preserved and gain.saved == 0 and same.preserved
    n, m = gain.rounds
    assert n <= m <= 64 and b[1] == c[1] and b[3] == c[3] and not same.changed_choice
    assert y.values == z.values
    for left, right in zip(b[0], c[0], strict=True):
        assert left[:2] + left[4:] == right[:2] + right[4:]
    for left, right in zip(a[0], c[0], strict=True):
        assert left[3] <= right[3]
    chosen = split.decision.winner.key
    ties = sum(r[6] == next(s[6] for s in c[0] if s[0] == chosen) for r in c[0] if r[0] in z.eligible)
    before, now = gain.spent
    high = sum(full.decision.spent)
    assert before <= now <= high <= 96
    if row["counts"] is not None:
        assert {i: count for i, *count in row["counts"]} == {i: [len(v)] * 3 for i, v in z.values.items()}
    offset = len(a[2])
    after = b[2][offset:]
    extra = c[2][offset:]
    width = sum(ev[0] == 4 and ev[2] == 0 and ev[9] == -1 for ev in a[2])
    tries = row["tries"]
    if not tries:
        assert b == c == a
        kind = row["control"]
        assert (
            (kind == "horizon" and n == 64)
            or (kind == "empty" and 96 - before <= width)
            or (kind == "aborted" and a[3][-1][-1] == 0)
            or (kind == "constant_control" and n == 2)
        )
    else:
        assert row["control"] == "attempt" and row["counts"] is not None
        assert len(tries) == len(c[3]) - len(a[3])
        assert len(tries) == m - n + int(c[3][-1][-1] == 0)
    for d, (draw, k, gate, prev, limit) in enumerate(tries, start=n):
        assert (d, width, x.limit, 96) == (draw, k, gate, limit)
        assert all(next(e[3] for e in steps if e[2] == d) == prev for steps in [after, extra])
        assert gate - prev < 9 * k and limit - prev >= k + 1
    assert all(e[0] == 4 and e[2] >= n for e in after + extra)

    def completed(steps):
        return [e[:5] + e[6:] for e in steps if e[2] < m]

    assert completed(extra) == completed(after)
    good = sum(e[4] - e[3] for e in extra if e[2] < m)
    fail = now - before - good
    assert fail == z.incomplete_cost - x.incomplete_cost
    assert high - before - good == y.incomplete_cost - x.incomplete_cost
    return Counter(
        cases=1,
        replayed=int(row["counts"] is not None),
        attempted=bool(tries),
        started=len(tries),
        more=n < m,
        old=n,
        new=m,
        changed=gain.changed_choice,
        changed_to_tie=gain.changed_choice and ties > 1,
        spent0=before,
        spent1=now,
        spent_full=high,
        good=good,
        waste=fail,
        protected=high - now,
        paid_failure=fail > 0,
        feasible=len(a[0]),
        old_events=len(a[2]),
    )


def load(path):
    data = path.read_bytes()
    by_group = defaultdict(Counter)
    ids = set()
    for line in data.splitlines():
        record = json.loads(line)
        key = (record["group"], record["index"])
        assert key not in ids
        ids.add(key)
        by_group[key[0]].update(verify(record))
    return hashlib.sha256(data).hexdigest(), {k: dict(v) for k, v in by_group.items()}


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    digest, rows = load(here / "draws223.jsonl")
    print(json.dumps(dict(sha256=digest, groups=rows), sort_keys=True))
