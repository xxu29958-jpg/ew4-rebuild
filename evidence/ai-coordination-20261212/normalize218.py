"""Reconcile the local captures and export no saves or filenames.
Arguments are the 214 root directory, 215 verifier directory, 218 captures,
earlier-release negative controls and one new public jsonl path.
"""

from pathlib import Path
from collections import Counter
import sys
import json

sys.path.insert(0, str(Path(__file__).resolve().parent))
from capture215 import normalized

if not __debug__:
    raise RuntimeError("assertions required")
q, baseline_path, dest, ablation, out = map(Path, sys.argv[1:6])


def parse(p):
    got = {}
    for line in p.read_text("utf8").splitlines():
        name, *a = line.split("\t")
        if name == "BEG":
            k = a[0]
            assert k not in got
            group = got[k] = []
        elif name:
            group.append(line)
    return got


def read(tag):
    lines = iter((q / f"{tag}.txt").read_text("utf8").splitlines())
    inputs = {}
    for line in lines:
        k, h, i, n, _ = line.split(maxsplit=4)
        rest = [next(lines) for _ in range(int(n) if tag == "historical" else 0)]
        inputs[k] = "\n".join([line, *rest, ""])
    old = json.loads((q / f"{tag}.json").read_bytes())
    verified = parse(baseline_path / f"verified-{tag}-focus.raw")
    previous = parse(q / f"pilot/pilot-{tag}.raw")
    assert inputs.keys() == old.keys() == previous.keys()
    charges = {"3": Counter(), "4": Counter()}
    for k, rows in previous.items():
        for line in rows:
            if line.startswith("LOC\t"):
                a = line.split("\t")
                if int(a[-2]) >= 0:
                    charges[a[1]][k] += 1
    early = list(charges["3"])
    controls = [k for k in inputs if k not in early][:6]
    selected = set(early + controls)
    baseline = {k: verified.get(k, old[k]) for k in selected}
    missing = [k for k in selected if charges["4"][k] and k not in verified]
    if missing:
        raise ValueError(("missing later verification", tag, missing[:6]))
    return inputs, baseline, charges


def part(rows, s):
    return [line.split("\t")[1:] for line in rows if line.startswith(s + "\t")]


def get(L):
    (t,) = part(L, "T")
    return t, next(r.split(",")[0] for r in t[12:] if r.endswith(",1"))


def normalize(rows, new=False):
    if not new:
        return normalized(rows, bool(part(rows, "USED")))
    base = []
    checks = 0
    for line in rows:
        if line.startswith("AUDIT\t"):
            checks += 1
        if line.startswith("USED\t"):
            line, returned = line.rsplit("\t", 1)
            assert int(returned) == (checks if line.startswith("USED\t3\t") else 0)
            checks = 0
        base.append(line)
    return normalized(base, True)


records = []
identity = {}
for tag in ["play", "roots", "historical"]:
    inputs, reference, charges = read(tag)
    values = parse(dest / f"{tag}.raw")
    assert reference.keys() == values.keys()
    early = {}
    for f in sorted(ablation.glob(f"{tag}*.raw")):
        rows = parse(f)
        assert not early.keys() & rows.keys()
        early.update(rows)
    assert early.keys() <= reference.keys()
    for k, L in values.items():
        old = reference[k]
        a, w0 = get(old)
        b, w1 = get(L)
        assert a[:6] == b[:6] and a[7] == b[7] and a[11] == b[11]
        def projection(lines):
            return [r[:4] + r[-1:] for r in part(lines, "R")]
        assert projection(L) == projection(old)
        outcome = dict(
            group=tag,
            index=int(k),
            info=identity.setdefault(a[1], len(identity)),
            seat=int(a[2]),
            forecast=charges["3"][k],
            before=normalize(old),
            after=normalize(L, True),
        )
        if k in early:
            bad = early[k]
            assert projection(bad) == projection(L)
            t, who = get(bad)
            assert t[:6] == a[:6]
            (room,) = part(bad, "ROOM")
            outcome.update(released=list(map(int, room)), ablation=normalized(bad, False))
        records.append(outcome)
with out.open("x", encoding="utf8", newline="\n") as f:
    for r in records:
        f.write(json.dumps(r, separators=(",", ":")) + "\n")
print(len(records), len(identity))
