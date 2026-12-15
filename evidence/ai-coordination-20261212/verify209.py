"""Reverse a single observation on saved tree comparisons and dispatch panels."""
from collections import Counter, defaultdict
from fractions import Fraction as F
import json
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__:
    raise RuntimeError("enable checks")
base = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parent
sys.path[:0] = [str(base), str(base.parents[1] / "tools")]
from strategy_lab.continuation import MissingReturn, Objective
from strategy_lab.batches import integer_risk
from late203 import questions, attach, read
import verify208 as last
from tails189 import score

LO, HI = -(1 << 31), (1 << 31)-1


def ahead(s, target, tie):
    return s > target or s == target and tie


class Audit:
    def __init__(self):
        self.cases = []
        self.expected = []
        self.scored = 0
        self.observations = {}

    def fixed(self, values, w, fee, credit, recorded):
        # Ask the native implementation to check every actual comparator too.
        last_y = values[-1]
        raw = (len(values), *values[:-1], last_y, last_y, w, fee, credit, credit, recorded, 1, last_y)
        self.cases.append(" ".join(map(str, raw)))
        self.expected.append((str(last_y), recorded))
        self.scored += 1

    def find(self, label, values, w, fee, credit, target, tie, actual):
        # Compare unrestricted arithmetic thresholds. Check hard domain limits
        # independently, where available. Every query is offline.
        assert 1 <= len(values)+1 <= 96 and LO <= actual <= HI
        obj = Objective(F(str(w)), credit-fee)
        p = MissingReturn(values)
        first = p.first(LO, HI, obj, target, win_ties=tie)
        raw = (len(values)+1, *values, LO, HI, w, fee, credit, credit, target, int(tie), actual)
        self.cases.append(" ".join(map(str, raw)))
        for y in (LO, HI, actual, first, first-1 if first is not None and first > LO else None):
            if y is None:
                continue
            full = [*values, y]
            assert p.components(y) == integer_risk(full)
            s = score(full, w, fee, credit)
            assert s == obj.apply(*p.components(y))[1]
            assert (first is not None and y >= first) == ahead(s, target, tie)
        result = score([*values, actual], w, fee, credit)
        self.expected.append(("none" if first is None else str(first), result))
        assert label not in self.observations
        self.observations[label] = [values, str(w), fee, credit, target, tie, actual, first, result]
        return first, result

    def native(self, exe):
        with tempfile.TemporaryDirectory() as d:
            data = Path(d) / "cases"
            data.write_text("\n".join(self.cases)+"\n", encoding="ascii")
            result = subprocess.run([exe, str(data)], check=True, capture_output=True, text=True)
        lines = result.stdout.splitlines()
        calls = []
        for row, expect in zip(lines, self.expected, strict=True):
            boundary, actual, count = row.split()
            assert (boundary, int(actual)) == expect
            calls.append(int(count))
        print("native", len(lines)-self.scored, "plus recorded", self.scored, "calls max", max(calls),
              result.stderr.strip())
        # A nominal rational weight and its binary implementation can disagree.
        reference = MissingReturn([-9]).first(-100, 100, Objective(F(3,20)), 0, win_ties=True)
        assert reference == 13
        with tempfile.TemporaryDirectory() as d:
            probe = Path(d) / "near-half"
            probe.write_text("2 -9 -100 100 0.15 0 0 0 0 1 11\n", encoding="ascii")
            out = subprocess.run([exe, str(probe)], check=True, capture_output=True, text=True)
        print("0.15 half case reference", reference, "this build", out.stdout.split()[0])


def additions(audit):
    archive, truth, tracks, _, tasks = questions(base, base)
    attach(archive, truth, tracks, tasks, read(base, "extra203"))
    limits = {}
    for jobs, data in [(archive.pending, read(base, "queries189")), (tasks, read(base, "extra203"))]:
        for (active, j, i, series), (_, rows) in zip(jobs, data, strict=True):
            if active:
                for t, row in zip(series, rows, strict=True):
                    assert row[0] == t
                    assert limits.setdefault((j,i,t), row[-1]) == row[-1]
    counts, flips, movement = Counter(), [], Counter()
    distinct = set()
    for key, _, pending, t, table in read(base, "visits204"):
        if not pending:
            continue
        x, _, path = tracks[tuple(key)]
        assert t[3] == 96 and not t[6]
        k = t[0]
        rank, w, fee, credit, initial = x.weights[k]
        valid = {i: g for i, b, n, h, g, won in table if n}
        winner, = [i for i, *_, won in table if won]
        assert winner == x.select(valid)
        for i, s in valid.items():
            entries = [r[5] for _, r in path[:-1] if r[0] == i]
            _, weight, charge, bonus, _ = x.weights[i]
            audit.fixed(entries, weight, charge, bonus, s)
        other = {i:s for i,s in valid.items() if i != k}
        rival = x.select(other)
        tie = (initial, -rank) > (x.weights[rival][4], -x.weights[rival][0])
        known = [r[5] for _, r in path[:-1] if r[0] == k]
        marker = path[-1][0]
        distinct.add(marker)
        actual = truth[marker][0]
        cap = limits[key[0], k, t[1]]
        assert actual <= cap
        first, result = audit.find("tree-" + "-".join(map(str, key)), known, w, fee, credit,
                                   other[rival], tie, actual)
        assert result == x.value(k, known+[actual])
        final = x.select(other | {k:result})
        assert (final == k) == (first is not None and actual >= first)
        incumbent = k == winner
        fixed = valid[winner]
        outcome = max(other[rival], result)
        movement[incumbent, winner != final, (outcome > fixed)-(outcome < fixed)] += 1
        # A strict increase compares to the OLD scalar optimum. Merely
        # beating the best rival including the ordinary tie order is different.
        improved = MissingReturn(known).first(LO, HI, Objective(F(str(w)), credit-fee), fixed, win_ties=False)
        assert (improved is not None and actual >= improved) == (outcome > fixed)
        if first is None:
            assert improved is None
        elif improved is not None:
            assert first <= improved
        possible = first is not None and first <= cap
        counts[incumbent, possible, final == k] += 1
        if winner != final:
            flips.append((key, k, winner, final, cap, first, actual, valid[k], other[rival], result))
    assert movement == {(True, False, 1):59, (True, False, -1):47, (True, False, 0):8,
                        (False, False, 0):31, (False, True, 1):3, (True, True, -1):2}
    print("value", dict(movement))
    print("added", len(distinct), sorted(counts.items()))
    for row in sorted(flips):
        print("flip", *row)
    assert len(distinct) == 118 and len(flips) == 5
    assert counts == {(False,False,False):8, (False,True,False):23, (False,True,True):3,
                      (True,True,False):2, (True,True,True):114}


def rehearsal(audit):
    roots, _ = last.sources()
    z = last.packet("tails")
    truth = last.answers(roots, z["jobs"])
    for mask in (31, 0):
        counts = Counter()
        for j, g in roots[mask].items():
            if not g["V"]:
                continue
            params = z["params"][str(j)]
            values = defaultdict(list)
            pairs = list(last.visits(g))
            for e, v in pairs[:-1]:
                assert e[8]
                values[v[0]].append(e[7])
            e, (k, *_) = pairs[-1]
            path = tuple(v[1] for _,v in pairs if v[0] == k)
            actual = truth[j, k, path][0]

            def order(i):
                return g["R"][i][9], -params[str(i)][0]

            for i, xs in values.items():
                _, weight, bonus = params[str(i)]
                if i != k:
                    audit.fixed(xs, weight, g["R"][i][12], bonus, g["R"][i][13])
            if e[8] or values[k]:
                _, weight, bonus = params[str(k)]
                audit.fixed(values[k] + ([e[7]] if e[8] else []), weight, g["R"][k][12], bonus, g["R"][k][13])
            others = {i: g["R"][i][13] for i in values if i != k}
            if not others:
                counts["no rival"] += 1
                continue
            rival = max(others, key=lambda i: (others[i], order(i)))
            _, w, credit = params[str(k)]
            tie = order(k) > order(rival)
            first, result = audit.find(f"play-{mask}-{j}", values[k], w, g["R"][k][12],
                                       credit, others[rival], tie, actual)
            wins = first is not None and actual >= first
            changes = (last.win(g) == k) != wins
            assert changes == last.compensate(j, g, truth, z["params"])[-1]
            counts["flips"] += changes
            counts["winner"] += wins
            counts["compared"] += 1
            if changes:
                print("rehearsal", mask, j, k, rival, first, actual, e[7], result)
        assert counts == dict(flips=int(mask == 31), winner=16 if mask else 17, compared=28)
        print("trees", mask, dict(counts))


def delivery(audit):
    # Plans offering the same load to different carriers have the same
    # physical return at every draw but retain separate fees and identities.
    panels = read(base, "panels197")["dispatch"]
    counts = Counter()
    for name, seed, _, _, cost, win, entries in panels:
        assert 0 < cost <= 96
        count, = {len(r[-1]) for r in entries}
        table = {(r[0], r[1]): r for r in entries}
        assert len(entries) == len(table)

        def order(i):
            return table[i][3], -i[0], -i[1]

        def choose(scores):
            return max(scores, key=lambda i: (scores[i], order(i)))

        original = {k: r[4] for k, r in table.items()}
        assert choose(original) == tuple(win)
        for k, r in table.items():
            assert score(r[-1], .25, r[2], 0) == original[k]
            audit.fixed(r[-1], .25, r[2], 0, original[k])
        for load in sorted({i[0] for i in table}):
            members = [i for i in table if i[0] == load]
            other = {i:s for i,s in original.items() if i not in members}
            sample, = {tuple(table[i][-1]) for i in members}
            counts["groups"] += 1
            counts["same"] += len(members) == 2
            counts["one group"] += not other
            for draw in range(count):
                actual = sample[draw]
                known = list(sample[:draw] + sample[draw+1:])

                def joint(y):
                    return other | {i:score(known+[y], .25, table[i][2], 0) for i in members}

                assert joint(actual) == original
                counts["columns"] += 1
                if other:
                    rival = choose(other)
                    firsts = []
                    for i in members:
                        label = f"dispatch-{name}-{seed}-{load}-{i[1]}-{draw}"
                        first, result = audit.find(label, known, .25, table[i][2], 0,
                                                   other[rival], order(i) > order(rival), actual)
                        assert result == original[i]
                        firsts.append(first)
                        counts["plans"] += 1
                    boundary = min((t for t in firsts if t is not None), default=None)
                    for y in (LO, HI, actual, boundary, boundary-1 if boundary is not None and boundary > LO else None):
                        if y is not None:
                            assert (choose(joint(y)) in members) == (boundary is not None and y >= boundary)
                    counts["contested"] += 1
                    counts["in front"] += tuple(win) in members
                if len(members) == 2:
                    # Deliberately wrong independence for a diagnostic.
                    a, b = sorted(members, key=lambda i: (table[i][2], i))
                    assert table[a][2] < table[b][2] and order(a)[0] == order(b)[0]
                    exclusive = {i:s for i,s in original.items() if i != b}
                    rival = choose(exclusive)
                    label = f"frozen-{name}-{seed}-{load}-{b[1]}-{draw}"
                    wrong, _ = audit.find(label, known, .25, table[b][2], 0,
                                          exclusive[rival], order(b) > order(rival), actual)
                    counts["correlated"] += 1
                    if wrong is not None:
                        assert choose(exclusive | {b:joint(wrong)[b]}) == b
                        assert choose(joint(wrong)) != b
                        counts["false entry"] += 1
                        if counts["false entry"] == 1:
                            print("shared", name, seed, a, b, draw, actual, wrong,
                                  original[a], original[b], joint(wrong)[a], joint(wrong)[b])
    assert len(panels) == 127 and counts == {"groups":198, "same":76, "one group":60, "columns":1179,
                                            "correlated":643, "false entry":643, "plans":696,
                                            "contested":616, "in front":302}
    print("dispatch", len(panels), dict(counts))


def nested():
    # Prior support: strategy a=7, same branch b=9, other branch c=8.
    # Equal ranks favor a. Branch already wins, then the strategy changes,
    # then the scalar improves. Keep all three events distinct.
    v = MissingReturn([])
    obj = Objective(F(1, 4))
    a = v.first(0, 12, obj, 9, win_ties=True)
    improved = v.first(0, 12, obj, 9, win_ties=False)
    assert (a, improved) == (9, 10)
    assert all(max(x, 9) > 8 for x in range(13))
    # Shared input: the group beats 29 from the first point but its best
    # member switches twice. Compare all the affected policies together.
    obj = Objective(F(1, 2))
    known = ([0, 100, 100, 100], [20, 20, 20, 200])
    pair = [MissingReturn(row) for row in known]
    assert min(p.first(0, 100, obj, 29, win_ties=False) for p in pair) == 0
    got = [tuple(obj.apply(*p.components(y))[1] for p in pair) for y in (0, 20, 100)]
    assert got == [(30, 28), (34, 38), (50, 46)]


def small():
    import itertools
    count = 0
    for n in range(1, 10):
        for paid in itertools.combinations_with_replacement([-3, 0, 3], n-1):
            p = MissingReturn(paid)
            xs = list(range(-8, 9))
            pre = [integer_risk([*paid, x]) for x in xs]
            for w in (0, 1, F(1, 2), F(3, 4), F(1, 3), F(1, 128), F(127, 128)):
                obj = Objective(w, -1, -4, 3)
                scores = [obj.apply(a, b)[1] for a, b in pre]
                for low, high in [(-8, 8), (-2, 3), (1, 1), (-4, -1), (5, 7)]:
                    for t in range(-5, 5):
                        for tie in (True, False):
                            ref = next((x for x, z in zip(xs, scores, strict=True)
                                        if low <= x <= high and ahead(z, t, tie)), None)
                            assert p.first(low, high, obj, t, win_ties=tie) == ref
                            count += 1
    assert count == 115500
    print("small exhaustive", count)


if __name__ == "__main__":
    small()
    nested()
    audit = Audit()
    additions(audit)
    rehearsal(audit)
    delivery(audit)
    if len(sys.argv) > 2:
        audit.native(sys.argv[2])
    if len(sys.argv) > 3:
        with Path(sys.argv[3]).open("x", encoding="utf8", newline="\n") as f:
            json.dump(audit.observations, f, sort_keys=True, separators=(",", ":"))
            f.write("\n")
