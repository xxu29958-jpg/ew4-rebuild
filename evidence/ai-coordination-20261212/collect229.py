"""Create a public receipt from local diagnostics. Never export input files."""

from collections import Counter, defaultdict
import csv
import hashlib
import json
from pathlib import Path
from statistics import median
import sys

if not __debug__:
    raise ValueError("checks required")
path, output = map(Path, sys.argv[1:])


def sha(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()


def signature(rows):
    return hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def load(f):
    return list(csv.DictReader(f.read_text("utf8").splitlines(), delimiter="\t"))


def lines(f):
    return [s.split("\t") for s in f.read_text("utf8").splitlines()]


def suite(name):
    obs = path / "observed"
    orig = load(obs / f"pre-{name}.tsv")
    now = load(obs / f"post-{name}.tsv")
    assert orig == now
    prev = lines(obs / f"pre-{name}.log")
    curr = lines(obs / f"post-{name}.log")
    old = defaultdict(dict)
    new = defaultdict(dict)
    land = []
    options = {}
    for key, typ, sector, target, *vals in prev:
        idx = (key, sector, target)
        if typ == "land":
            land.append(idx)
        if typ == "options":
            options[idx] = int(vals[0])
        if typ == "cost":
            cut, early, late = map(int, vals)
            assert cut not in old[idx]
            old[idx][cut] = (early, late)
    assert len(land) == len(set(land))
    for key, typ, sector, target, *vals in curr:
        idx = (key, sector, target)
        assert typ == "cost"
        cut, estimate, view, real = map(int, vals)
        assert cut not in new[idx]
        assert estimate == view
        new[idx][cut] = (estimate, real)
    assert list(new) == land
    changed = Counter()
    for idx, rows in new.items():
        assert list(rows)[0] == -1
        if idx in options:
            assert options[idx] + 1 == len(rows)
        if idx not in old:
            continue
        was = old[idx]
        assert list(was) == list(rows)[: len(was)]
        if was[-1][0] < 0:
            assert list(was) == list(rows)
        for cut, (early, late) in was.items():
            if early != late:
                changed["early"] += 1
            if early != rows[cut][0]:
                changed["affected"] += 1
                if cut == -1:
                    changed["baseline"] += 1
                assert rows[-1][0] == rows[cut][0] == 0
    return dict(
        inputs=len(orig),
        isolated=sum(int(v["isolated"]) for v in now),
        targets=len(new),
        inputs_with_targets=len({i[0] for i in new}),
        nominated=sum(bool(v["link"]) for v in now),
        old_queries=sum(map(len, old.values())),
        conditions=len(curr),
        predicted_connected=sum(e >= 0 for rows in new.values() for e, r in rows.values()),
        different_from_full=sum(e != r for rows in new.values() for e, r in rows.values()),
        discovery_vs_minimum=changed["early"],
        differing_costs=changed["affected"],
        changed_controls=changed["baseline"],
        max_conditions=max(map(len, new.values())),
        multiword=sum(len(x) > 64 for x in new.values()),
        diagnostics_sha=signature([orig, prev, curr]),
    )


def direct():
    home = path / "replay"
    a, b = [load(home / f"{v}.tsv") for v in ("before", "after")]
    for row in a + b:
        row.pop("ns")
    assert a == b
    old, new = [[v for v in lines(home / f"{k}.log") if v[0] != "peak"] for k in ("before", "after")]
    assert old == new
    events = defaultdict(list)
    for k, *entry in old:
        events[k].append(entry)
    counts = Counter(row[1] for row in old)
    assert counts["root"] == sum(int(v["reviews"]) for v in b)
    assert len({r["key"] for r in b}) == len(b)
    assert all(v["built"] == "1" and 0 <= int(v["nodes"]) <= 96 for v in b)
    assert all(v["ok"] == ("1" if v["command"] != "-" else "-1") for v in b)
    assert counts["option"] == sum(int(x[-1]) for x in old if x[1] == "root")
    return dict(
        pairs=len(a),
        submitted=sum(v["ok"] == "1" for v in b),
        nodes=max(int(r["nodes"]) for r in a),
        events=counts,
        decisions_sha=signature(a),
        menu_sha=signature(old),
    ), events


def timings():
    measures = defaultdict(list)
    for i, tag in enumerate(("before", "after", "after", "before")):
        measures[tag].extend(load(path / f"perf/trial{i}.tsv"))
    data = {}
    per_input = []
    for tag, rows in measures.items():
        times = sorted(int(r["ns"]) / 1e6 for r in rows)
        data[tag] = [
            len(times),
            median(times),
            times[int(0.95 * (len(times) - 1))],
            max(int(r["working"]) for r in rows) / 1048576,
        ]
        per_input.append(
            {key: median(int(r["ns"]) for r in rows if r["key"] == key) for key in {r["key"] for r in rows}}
        )
    a, b = per_input
    assert set(a) == set(b)
    ratios = [b[k] / v for k, v in a.items()]
    data["paired"] = [len(a), median(ratios), min(ratios), max(ratios), sum(r > 1.05 for r in ratios)]
    return data


def outcomes(events):
    results = []
    for d in sorted((path / "replay").iterdir()):
        if not d.is_dir() or not (d / "stamp").exists():
            continue
        raw = lines(d / "actual.log")
        m = {int(r[1]): r[2] for r in raw if r[0] == "SEAT"}
        frames = {r[1]: list(map(int, r[2:])) for r in raw if r[0] == "FOCUS"}
        near = defaultdict(list)
        for rec in raw:
            if rec[0] == "NEAR":
                near[rec[1]].append(list(map(int, rec[2:])))
        (last,) = [v for v in raw if v[0] == "END"]
        actions = load(d / "actual.tsv")
        assert (
            last[1] == "round_boundary"
            and int(last[2]) == len(actions)
            and last[3] == last[4]
            and int(last[5]) == 0
        )
        assert all(0 <= int(t["nodes"]) <= 96 and t["accepted"] != "0" for t in actions)
        assert int(last[3]) == sum(t["accepted"] == "1" for t in actions)
        _, home, sector, site, uid, *_ = frames["first"]
        record = events[d.name]
        opts = [r for r in record if r[0] == "option"]
        winners = [r for r in record if r[0] == "root"]
        assert len(winners) <= 1
        win = int(winners[0][2]) if winners else None

        def includes(v):
            return any(a.split(",")[:3] == [str(sector), "3", str(site)] for a in v[17:])

        summary = [int(r[1]) for r in opts if includes(r)]

        def formation(t):
            return next((r for r in near[t] if r[3] == uid), None)

        def target(t):
            return next(r[:6] for r in near[t] if r[0] == site)

        cols = "tick seat unit src dst command card accepted target sector mission before after assigned legal closer opp_id self_loss other_loss claims".split()
        related = [
            list(map(int, [t[f] for f in cols]))
            for t in actions
            if (t["accepted"] == "1" or t["oep"] == "oep_explicit_wait")
            and (
                int(t["opp_id"]) == uid
                or int(t["unit"]) == uid
                or site in [int(t["target"]), int(t["src"]), int(t["dst"])]
            )
        ]
        result = dict(
            home=m[home],
            start=int(actions[0]["round"]),
            sector=sector,
            site=site,
            unit=uid,
            chosen=win,
            alternatives=len(opts),
            with_link=summary,
            ticks=len(actions),
            commands=int(last[3]),
            reviews=int(last[7]),
            peak=max(int(t["nodes"]) for t in actions),
            directives={k: v[5:] for k, v in frames.items()},
            subject={k: formation(k) for k in frames},
            destination={k: target(k) for k in frames},
            related=related,
            sha=sha(d / "end.ew4save"),
            actions_sha=sha(d / "actual.tsv"),
        )
        results.append(result)
    return dict(key=" ".join(cols), records=results)


def experimental():
    def parsed(tag):
        rows = [x.split() for x in (path / f"check/{tag}.txt").read_text("utf8").splitlines() if x.strip()]
        assert len(rows) == 4
        return {
            r[0]: dict(zip(rows[0][1:], [float(v) if "." in v else int(v) for v in r[1:]], strict=True))
            for r in rows[1:3]
        }, rows[3]

    obs, ids = parsed("open")
    blind, other = parsed("bulk")
    assert (
        ids == other
        and ids[1] == sha(path / "public/compare229.cpp")
        and ids[2] == sha(path / "source/src/algorithms/conditional_paths.hpp")
    )
    faults = (path / "check/mutations.txt").read_text("utf8").splitlines()
    assert len(faults) == len(set(faults)) == 10 and all(t.endswith(" rejected") for t in faults)
    return dict(open=obs, withheld=blind, hashes=ids, faults=[v.split()[0] for v in faults])


result, events = direct()
data = dict(
    suites={name: suite(name) for name in ("development", "hold", "prior")},
    root=result,
    studies=experimental(),
    continuations=outcomes(events),
    timings=timings(),
)
with output.open("x", encoding="utf8", newline="\n") as dest:
    json.dump(data, dest, indent=2, ensure_ascii=False)
    dest.write("\n")
print(sha(output))
