"""Recover conservative intervals from recorded complete panels without changing play."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import json
import subprocess
import sys
from check144 import tail, trunc

INT_LO = -(1 << 31)
INT_HI = (1 << 31) - 1


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def read(detail, receipts, *, selection_only=False):
    entries = {r["key"]: r for r in csv.DictReader(receipts.open(encoding="utf8"), delimiter="\t")}
    groups, key = {}, None
    for row in csv.reader(detail.open(encoding="utf8"), delimiter="\t"):
        if not row:
            continue
        if row[0] == "I":
            key = row[1]
            assert key in entries and key not in groups
            groups[key] = []
        groups[key].append(row)
    if selection_only:
        entries = {k: dict(entries[k], applied="unknown") for k in groups}
    assert groups.keys() == entries.keys()
    return entries, groups


def evaluate(program, groups, entries):
    totals, samples, finals, spans = Counter(), [], [], Counter()
    for key, lines in groups.items():
        t, = [r for r in lines if r[0] == "T"]
        match = entries[key]
        assert int(match["nodes"]) <= 96 and match["nodes"] == t[2]
        if t[3] != "staged_shared_panel_ply4":
            totals["other_modes"] += 1
            continue
        totals["decisions"] += 1
        totals["applied"] += match["applied"] == "1"
        assert match["choice"] == t[6] and match["draws"] == t[4]
        records = {int(r[1]): r for r in lines if r[0] == "R"}
        pending = {}
        accepted = defaultdict(list)
        for r in lines:
            if r[0] == "E" and int(r[1]) in (3, 4):
                stage, i, draw = map(int, r[1:4])
                assert i not in pending and stage in (3, 4)
                pending[i] = stage, draw, int(r[8]), bool(int(r[9]))
            elif r[0] == "P":
                stage, draw, count, ok = map(int, r[1:])
                assert pending and all(val[:2] == (stage, draw) for val in pending.values())
                if ok:
                    assert len(pending) == count and all(v[-1] for v in pending.values())
                    accepted[stage].append({i: v[2] for i, v in pending.items()})
                else:
                    totals["rejected_panels"] += 1
                pending.clear()
        assert not pending and len(accepted[4]) == int(t[4])
        for stage, batches in accepted.items():
            assert all(set(x) == set(batches[0]) for x in batches)
            totals[f"ply{stage}_completed"] += len(batches)
            totals[f"ply{stage}_values"] += sum(map(len, batches))
            n = len(batches)
            ids = sorted(batches[0])
            for i in ids:
                data = [x[i] for x in batches]
                rec = records[i]
                avg, q = trunc(sum(data), n), trunc(tail(data), n)
                # Only the highest completed stage has a retained mean in the trace.
                if int(rec[8]) + 1 == stage:
                    assert (avg, q) == tuple(map(int, rec[11:13]))
                    totals["retained_means"] += 1
                elif stage == 3:
                    totals["superseded_means"] += 1
                else:
                    raise ValueError("missing final score")
            if stage != 4:
                continue
            spans[n] += 1
            assert len(ids) == int(t[5]) and int(t[6]) in ids
            assert int(records[int(t[6])][14]) == max(int(records[i][14]) for i in ids)
            for hidden in range(1, n + 1):
                refs = []
                for i in ids:
                    values = [x[i] for x in batches]
                    prefix = values[:-hidden]
                    rec = records[i]
                    mean, worst, fee, actual = map(int, rec[11:15])
                    refs.append((i, mean, worst, fee, actual, len(samples)))
                    for mode in (0, 2):
                        sample = (mode, n, mean if mode else 0, 0, *prefix, *([INT_LO] * hidden),
                                  *prefix, *([INT_HI] * hidden))
                        samples.append(" ".join(map(str, sample)))
                finals.append((hidden, n, int(t[6]), refs))
    encoded = ("\n".join(samples) + "\n").encode()
    run = subprocess.run([program], input=encoded, capture_output=True, check=True)
    output = [tuple(map(int, line.split()[:5])) for line in run.stdout.splitlines()]
    assert len(output) == len(samples)
    counts = defaultdict(Counter)
    for hidden, n, winner, refs in finals:
        for variant in (0, 1):
            label = "mean" if variant else "box"
            intervals = {}
            for i, mean, worst, fee, score, offset in refs:
                a, b, c, d, exact = output[offset + variant]
                assert a <= mean <= c and b <= worst <= d
                if variant:
                    assert a == mean == c
                # All convex tail weights. The fee is observed, actual information
                # credit remains unknown within the adapter's proven 0..18 range.
                lower = min(a, b) - fee
                upper = max(c, d) + 18 - fee
                assert lower <= score <= upper
                intervals[i] = (lower, upper, b == d, exact, d - b)
            ruled = {i for i, v in intervals.items() if v[1] < max(w[0] for j, w in intervals.items() if j != i)}
            assert winner not in ruled and all(int(score) < max(v[4] for v in refs)
                                               for i, _, _, _, score, _ in refs if i in ruled)
            for key in ("all_suffixes", "last_only" if hidden == 1 else "several"):
                dst = counts[label + "/" + key]
                dst["panels"] += 1
                dst["candidates"] += len(refs)
                dst["exact_tail_value"] += sum(v[2] for v in intervals.values())
                dst["certified_lower"] += sum(v[3] for v in intervals.values())
                dst["discarded"] += len(ruled)
                dst["sole_survivor"] += len(ruled) == len(refs) - 1
                dst["max_tail_width"] = max(dst["max_tail_width"], max(v[4] for v in intervals.values()))
    return dict(totals=totals, panels_by_completed_support=spans, masks=counts)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("validation requires assertions")
    exe, inputs, decisions = map(Path, sys.argv[1:4])
    if sys.argv[4:] not in ([], ["--selection-only"]):
        raise ValueError("unexpected argument")
    rec, raw = read(inputs, decisions, selection_only=bool(sys.argv[4:]))
    result = evaluate(exe, raw, rec)
    if sys.argv[4:]:
        result["totals"]["applied"] = None
    print(json.dumps(dict(input_sha256=digest(inputs), outcomes_sha256=digest(decisions), **result),
                     indent=1, sort_keys=True))
