"""B1. A missing counterfactual arm reuses outputs only when the underlying input and route match."""
from pathlib import Path
import json
import sys
import csv
sys.path.insert(0, str(Path(__file__).resolve().parent))
from start145 import run, check_control, sha, table


class Decision:
    def __init__(self, row, brief):
        self.meta, self.brief = row, brief
        self.prefix = int(row[6])
        self.route = tuple(map(int, row[7:10]))
        self.candidates, self.events, self.summary = [], [], None
        self.directives = []

    @property
    def pool(self):
        return self.prefix, [(r[1:5], r[18:21]) for r in self.candidates]

    @property
    def chosen(self):
        idx = int(self.brief[19])
        return self.candidates[idx][18] if idx >= 0 else None


def load(q, name, keys, ref, b, v):
    root = q / name
    receipt = json.loads((root / "identity.json").read_text())
    assert receipt["binary"] == sha(q / "build/probe.exe")
    assert receipt["cap"] == b and receipt["variant"] == v and receipt["n"] == len(keys)
    assert receipt["detail"] == sha(root / "detail.tsv") and receipt["brief"] == sha(root / "trace.tsv")
    briefs = table(root / "trace.tsv")[1:]
    assert [r[0] for r in briefs] == keys
    data = {}
    with (root / "detail.tsv").open(encoding="utf-8") as f:
        for row in csv.reader(f, delimiter="\t"):
            if row[0] == "I":
                k = row[1]
                x = briefs[len(data)]
                assert k == x[0] and k not in data and len(row) == 23
                assert list(map(int, row[2:4])) == [b, v]
                assert row[4] == row[5] == str(int(int(x[14]) > 0))
                assert x[:13] == ref[k][:13] and x[23] == ref[k][23]
                assert int(x[14]) <= b and x[22] in ("1", "-1")
                decision = data[k] = Decision(row, x)
            elif row[0] == "T":
                assert decision.summary is None and len(row) == 16
                decision.summary = row
            elif row[0] == "R":
                assert int(row[1]) == len(decision.candidates) and len(row) == 22
                decision.candidates.append(row)
            elif row[0] == "D":
                decision.directives.append(row)
            else:
                assert row[0] in ("E", "P", "V")
                decision.events.append(row)
    assert list(data) == keys
    for z in data.values():
        assert len(z.candidates) == int(z.brief[13])
        assert sum(int(r[5]) for r in z.candidates) == int(z.summary[2]) == int(z.brief[14])
        assert z.summary[6] == z.brief[19] and z.summary[9:12] == z.brief[15:18]
        assert z.summary[4] == z.brief[18]
        if z.candidates:
            assert z.chosen and z.candidates[int(z.summary[6])][3] == "1"
            assert len(set(r[18] for r in z.candidates if r[3] == "1")) == sum(r[3] == "1" for r in z.candidates)
    return data


def collect(q, assets=None):
    inputs, ref = check_control(q)
    controls = load(q, "96", list(ref), ref, 96, 0)
    active = {k: x for k, x in controls.items() if int(x.brief[14]) > 0}
    source = {row[0]: row for row in inputs}
    arms = {96: (active, active, active)}
    for b in (48, 192, 384, 768):
        def select(v, previous, keys):
            name = f"{b}-{v}"
            if not keys:
                return previous
            if not (q / name).exists() and assets:
                run(q, assets, name, q / "build/probe.exe", b, v, [source[k] for k in keys])
            return {**previous, **load(q, name, keys, ref, b, v)}

        live = select(0, {}, list(active))
        fixed = select(1, live, [k for k in active if live[k].pool != active[k].pool])
        routed = select(2, fixed, [k for k in active if fixed[k].route != active[k].route])
        for k in active:
            a, c, d, f = active[k], live[k], fixed[k], routed[k]
            assert a.pool == d.pool == f.pool and a.route == f.route
            assert a.summary[1] == c.summary[1] == d.summary[1] == f.summary[1]
            assert a.meta[15:] == c.meta[15:] == d.meta[15:] == f.meta[15:]
            assert a.summary[7:9] == c.summary[7:9] == d.summary[7:9] == f.summary[7:9]
        print("complete", b, len(live), sum(live[k] is not fixed[k] for k in active),
              sum(fixed[k] is not routed[k] for k in active), flush=True)
        arms[b] = live, fixed, routed
    return controls, arms


if __name__ == "__main__":
    collect(*map(Path, sys.argv[1:]))
