"""Exercise real save continuity, intervention pairing and rejection paths."""
import argparse
import csv
from dataclasses import replace
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from adapter import (DEFAULT, NETWORKS, PANEL_COLUMNS, Request, decode, identity,  # noqa: E402
                     inspect, require, run, source_sha)
from ledger import fields  # noqa: E402
from witness import regional_totals, verify  # noqa: E402
from panel_audit import audit, read_match  # noqa: E402
from strategy_lab import competition, replay  # noqa: E402

KEYS = {
    "actions": ("turn",),
    "roots": ("turn", "offer"),
    "charges": ("turn", "step"),
    "panels": ("turn", "phase", "draw"),
    "jobs": ("turn", "id"),
    "receipts": ("turn", "side", "job"),
    "routes": ("turn", "side", "van", "job", "index"),
}


def refused(fn):
    try:
        fn()
    except (RuntimeError, ValueError):
        return
    raise ValueError("accepted illegal evidence")


def check_schedule(folder):
    """Mutate copies, keeping the observer's original per-root spending totals."""
    row, groups = read_match(folder)
    require(groups, "fixture has no staged turn")
    with tempfile.TemporaryDirectory() as tmp:
        target = Path(tmp)
        for path in folder.glob("*.tsv"):
            (target / path.name).write_bytes(path.read_bytes())
        logs, _ = inspect(target, row)
        results = audit([target])["totals"]
        require(results["cuts"] == sum(len(s.charges) for s in groups.values()) > 0, "missing conditional cut")
        refused(lambda: audit([folder, target]))
        first = min(groups)
        tests = []

        def put(name, key, value, **selector):
            data = logs[name]
            i = next(i for i, r in enumerate(data) if all(r[k] == v for k, v in selector.items()))
            require(data[i][key] != value, "ineffective mutation")
            changed = data.copy()
            changed[i] = dict(data[i], **{key: value})
            tests.append((name, changed))

        put("panels", "size", "1")
        put("panels", "complete", "0", phase="4")
        put("panels", "turn", "99")
        put("charges", "draw", "3")
        put("charges", "cached", "1", phase="0")
        put("charges", "cached", "3", phase="4", draw="1")
        put("charges", "limit", "96", phase="4")
        put("charges", "phase", "3", phase="4")
        put("charges", "complete", "0", phase="4")
        put("charges", "draw", "99", phase="2")
        put("roots", "effective", "99", turn=str(first), stage="3")
        put("roots", "expected", "2147483647", turn=str(first), stage="2")
        put("roots", "tail", "-2147483648", turn=str(first), stage="3")
        put("roots", "offer", "99")
        put("actions", "draws", "63", turn=str(first))
        put("actions", "winner", "-1", turn=str(first))
        put("actions", "mode", "ismcts_ucb", turn=str(first))
        events = logs["receipts"]
        first_event = events[0]
        failure = next(r for r in events if r["outcome"] != "0")

        def change_event(index, key, value):
            altered = events.copy()
            require(str(value) != events[index][key], "unchanged receipt")
            altered[index] = dict(events[index], **{key: str(value)})
            tests.append(("receipts", altered))

        change_event(0, "day", first_event["start"])
        change_event(0, "start", first_event["day"])
        change_event(0, "from", (int(first_event["from"]) + 1) % 10)
        change_event(events.index(failure), "outcome", 0)
        change_event(events.index(failure), "outcome", 3 - int(failure["outcome"]))
        change_event(0, "turn", int(first_event["turn"]) - 1)
        change_event(0, "revenue", int(first_event["revenue"]) + 1)
        pairs = [(i, j) for i, r in enumerate(events) for j, s in enumerate(events[:i])]
        cross = next((i, j) for i, j in pairs if events[i]["side"] != events[j]["side"])
        same = next((i, j) for i, j in pairs if fields(events[i], "side start") == fields(events[j], "side start"))
        for i, j in (cross, same):
            # The grand total still agrees. The second case even preserves
            # the invoice for the individual commitment.
            altered = events.copy()
            for at, delta in ((i, 1), (j, -1)):
                altered[at] = dict(events[at], cost=str(int(events[at]["cost"]) + delta))
            tests.append(("receipts", altered))
        put("routes", "index", "98")
        put("routes", "x", "-1")
        put("jobs", "load", "0")
        refused(lambda: inspect(target, dict(row, map_key=row["map_key"] + 1)))
        refused(lambda: inspect(target, dict(row, left_served=row["left_served"] + 1)))
        refused(lambda: inspect(target, dict(row, day=row["day"] + 1)))
        panels = logs["panels"]
        tests.extend(("panels", bad) for bad in (panels[::-1], panels[1:], panels + panels[-1:], []))
        for name, altered in tests:
            keys = list(logs[name][0])
            file = target / (name + ".tsv")
            with file.open("w", encoding="ascii", newline="") as fp:
                out = csv.DictWriter(fp, fieldnames=keys, delimiter="\t")
                out.writeheader()
                out.writerows(altered)
            outputs = {}
            refused(lambda: inspect(target, row, suffixes=outputs))
            require(not outputs, "partial publication after rejected audit")
            file.write_bytes((folder / file.name).read_bytes())
        empty = target / "none.tsv"
        empty.write_text("\t".join(PANEL_COLUMNS) + "\n", encoding="ascii")
        refused(lambda: replay.read_tsv(empty))
        refused(lambda: replay.read_tsv(empty, allow_empty=True))
        refused(lambda: replay.read_tsv(empty, allow_empty=True, schema=PANEL_COLUMNS[::-1]))
        require(not replay.read_tsv(empty, allow_empty=True, schema=PANEL_COLUMNS), "unexpected records")
        print(len(tests), "schedule and receipt table mutations rejected")


def check_traffic_evidence():
    from traffic import check_traffic

    roads = [[(i + 1) % 10] for i in range(10)]
    one = [1000] + [0] * 9
    # From stop zero the next stop is either zero or one.
    prior = [1.] + [0.] * 9
    point = [0., 1.] + [0.] * 8
    recorded = [0, 1000] + [0] * 8
    unseen = dict(roads=roads, previous=one, mask=1, found=-1, bulletin=0, recovered=0,
                  stored=recorded, today=point, yesterday=prior)
    require(check_traffic(**unseen)["origin_inferred"] == 1, "missing previous traffic")
    reset = dict(unseen, mask=1023 ^ 4, today=[0., 0., 1.] + [0.] * 7,
                 stored=[0, 0, 1000] + [0] * 7, recovered=1, yesterday=[0.] * 10)
    require(check_traffic(**reset)["traffic_recovered"] == 1, "missing uniform reset")
    for updates in (dict(found=1), dict(bulletin=2), dict(mask=1024), dict(recovered=1), dict(stored=one),
                    dict(today=prior), dict(yesterday=point), dict(yesterday=[float("nan")] + [0.] * 9),
                    dict(today=[1e-19, 1.] + [0.] * 8), dict(today=point[:-1])):
        refused(lambda: check_traffic(**dict(unseen, **updates)))
    refused(lambda: check_traffic(**dict(reset, yesterday=prior)))


def check_witness(folder, exe, archived=None):
    check_traffic_evidence()
    row, _ = read_match(folder)
    programs = {row["model"]: exe}

    def check(path, beliefs=False, decisions=False):
        return verify([path], programs, NETWORKS, archived, beliefs=beliefs, decisions=decisions)

    require(check(folder)["totals"]["actions"] == 1, "one checkpoint")
    counts = verify([folder], programs, NETWORKS, archived, regions=True, beliefs=True, decisions=True)["totals"]
    require(counts["actions"] == counts["commands"] == 16 and counts["nodes"] == row["nodes"],
            "decision coverage")
    require(counts["traffic_seen"] + counts["traffic_unseen"] == 16 and counts["job_observations"] == 80,
            "belief audit")
    require(counts["markets"] == 16 and counts["targets"] == 336, "regional checks")
    require(sum(counts[k] for k in ("bookable", "residual_conflict", "shared_vehicle", "single_shortage")) == 336,
            "regional summary")
    sample = b"0\t1\t55\t2\t5\t+" + b"." * 20
    seen = [dict(turn="0", side="1", view="55")]
    require(regional_totals(sample, seen)["single_shortage"] == 20, "regional fixture")
    for invalid in (sample[:-1], sample + b"x", sample.replace(b"55", b"58"), sample.replace(b"5\t+", b"64\t+"),
                    sample + b"\n" + sample):
        refused(lambda: regional_totals(invalid, seen))
    refused(lambda: verify([folder], programs, NETWORKS, "0" * 64))
    refused(lambda: verify([folder], {}, NETWORKS, archived))
    refused(lambda: verify([folder, folder], programs, NETWORKS, archived))
    if archived and archived != source_sha():
        refused(lambda: verify([folder], programs, NETWORKS))
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp) / "two words"
        dest.mkdir()
        for path in folder.iterdir():
            if path.suffix in (".tsv", ".relay"):
                (dest / path.name).write_bytes(path.read_bytes())

        def snapshot():
            return {p.name: p.read_bytes() for p in dest.iterdir()}

        pristine = snapshot()
        for name in ("turn5.relay", "final.relay"):
            raw = pristine[name]
            for altered in (raw[:-1], raw + b" ", b"x" * 8192):
                (dest / name).write_bytes(altered)
                refused(lambda: check(dest))
                (dest / name).write_bytes(raw)
        for name, field in (("jobs.tsv", b"local_jam_permille"), ("receipts.tsv", b"to")):
            lines = pristine[name].splitlines()
            index = lines[0].split(b"\t").index(field)
            cells = lines[1].split(b"\t")
            cells[index] = str(int(cells[index]) + 1).encode("ascii")
            lines[1] = b"\t".join(cells)
            (dest / name).write_bytes(b"\n".join(lines) + b"\n")
            refused(lambda: check(dest, beliefs=True))
            (dest / name).write_bytes(pristine[name])
        # Preserve the stage and total bill. A modified forecast must
        # still disagree with the authoritative checkpoint decision.
        for name, field in (("roots.tsv", b"forecast"), ("actions.tsv", b"traffic")):
            lines = pristine[name].splitlines()
            column = lines[0].split(b"\t").index(field)
            i = next(i for i, line in enumerate(lines) if line.startswith(b"5\t"))
            cells = lines[i].split(b"\t")
            cells[column] = str(int(cells[column]) + 1).encode("ascii")
            lines[i] = b"\t".join(cells)
            (dest / name).write_bytes(b"\n".join(lines) + b"\n")
            refused(lambda: check(dest))
            (dest / name).write_bytes(pristine[name])
        # A forecast outside the checkpoint is invisible to a one-step comparison.
        lines = pristine["roots.tsv"].splitlines()
        col = lines[0].split(b"\t").index(b"forecast")
        for i in (1, len(lines) - 1):
            original = lines[i]
            cells = original.split(b"\t")
            cells[col] = str(int(cells[col]) + 1).encode("ascii")
            lines[i] = b"\t".join(cells)
            (dest / "roots.tsv").write_bytes(b"\n".join(lines) + b"\n")
            check(dest)
            refused(lambda: check(dest, decisions=True))
            lines[i] = original
        (dest / "roots.tsv").write_bytes(pristine["roots.tsv"])
        check(dest, decisions=True)
        require(snapshot() == pristine, "witness wrote into archive")
    print("immutable checkpoint, source, executable, journals, valuation and random stream checked")


def check(exe, folder, model):
    build = identity(exe, model)
    r = Request("canal", 4215, 0)
    full, resume, alternative = (folder / s for s in ("whole", "tail", "control"))
    raw = run(exe, [r], audit=full)
    [row] = decode(raw, [r], build)
    (full / "results.tsv").write_bytes(raw)
    check_schedule(full)
    check_witness(full, exe)
    logs, on = inspect(full, row)
    checkpoint = full / "turn5.relay"
    data = run(exe, [r], audit=resume, resume=checkpoint)
    [resumed] = decode(data, [r], build, offset=5)
    require(resumed["final"] == row["final"], "end identity")
    require((full / "final.relay").read_bytes() == (resume / "final.relay").read_bytes(), "journal mismatch")
    counts = {}
    for name, fields in KEYS.items():
        tail = [v for v in logs[name] if int(v["turn"]) >= 5]
        options = dict(schema=PANEL_COLUMNS, allow_empty=True) if name == "panels" else {}
        restored = replay.read_tsv(resume / f"{name}.tsv", **options)
        if name == "panels" and not tail and not restored:
            counts[name] = 0
            continue
        counts[name] = len(replay.compare_traces(tail, restored, identity=fields))
    control = replace(r, left=(*DEFAULT[:5], 0))
    [other] = decode(run(exe, [control], audit=alternative), [control], build)
    _, off = inspect(alternative, other)
    # Compare only equal inputs. Divergent continuations have no paired decision.
    matched = []
    for a, b in zip(off, on):
        if a.case == b.case and not any(e.optional for e in a.entries):
            delta = competition.compare(a, b)
            require(not delta.added and not delta.removed, "ordinary proposals changed")
            matched.append(delta)
    require(matched, "no paired input")
    refused(lambda: competition.compare(off[0], on[1]))
    refused(lambda: run(exe, [control], audit=folder / "wrong-profile", resume=checkpoint))
    refused(lambda: run(exe, [replace(r, seed=7)], audit=folder / "wrong-seed", resume=checkpoint))
    refused(lambda: run(exe, [replace(r, network="hub")], audit=folder / "wrong-map", resume=checkpoint))
    refused(lambda: run(exe, [r], audit=folder / "ended", resume=full / "final.relay"))
    refused(lambda: run(exe, [r], audit=full))
    refused(lambda: decode(raw, [control], build))
    refused(lambda: decode(raw, [r], dict(build, model="wrong")))
    refused(lambda: decode(raw, [r], dict(build, source="wrong")))
    refused(lambda: decode(raw.splitlines()[0], [r], build))
    rows = logs["actions"]
    for field in ("traffic", "demand", "loads", "nodes", "after"):
        changed = [dict(rows[0], **{field: "wrong"})] + rows[1:]
        refused(lambda: replay.compare_traces(rows, changed, identity=("turn",)))
    refused(lambda: replay.compare_traces(rows, rows[::-1], identity=("turn",)))
    refused(lambda: replay.compare_traces(rows, rows[:-1], identity=("turn",)))
    print("continued", counts, "paired", len(matched), "final", resumed["final"])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("exe", type=Path)
    p.add_argument("model", type=Path)
    args = p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        check(args.exe, Path(tmp), args.model)


if __name__ == "__main__":
    main()
