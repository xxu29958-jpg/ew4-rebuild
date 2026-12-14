"""Exercise real save continuity, intervention pairing and rejection paths."""
import argparse
from dataclasses import replace
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from adapter import DEFAULT, Request, decode, identity, inspect, require, run  # noqa: E402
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


def check(exe, folder, model):
    build = identity(exe, model)
    r = Request("canal", 4215, 0)
    full, resume, alternative = (folder / s for s in ("whole", "tail", "control"))
    raw = run(exe, [r], audit=full)
    [row] = decode(raw, [r], build)
    logs, on = inspect(full, row)
    checkpoint = full / "turn5.relay"
    data = run(exe, [r], audit=resume, resume=checkpoint)
    [resumed] = decode(data, [r], build, offset=5)
    require(resumed["final"] == row["final"], "end identity")
    require((full / "final.relay").read_bytes() == (resume / "final.relay").read_bytes(), "journal mismatch")
    counts = {}
    for name, fields in KEYS.items():
        both = logs[name] if name in logs else replay.read_tsv(full / f"{name}.tsv")
        tail = [v for v in both if int(v["turn"]) >= 5]
        restored = replay.read_tsv(resume / f"{name}.tsv")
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
