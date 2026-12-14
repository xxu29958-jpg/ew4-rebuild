"""Read completed #102 comparisons. No game process, private paths or player saves in the exported tables."""
import csv
from hashlib import sha256
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
ref, release, old, common, current, out = map(Path, sys.argv[1:])


def rows(p, header=True):
    with p.open(encoding="utf8", newline="") as f:
        return list((csv.DictReader if header else csv.reader)(f, delimiter="\t"))


def sha(path):
    return sha256(path.read_bytes()).hexdigest()


def write(name, header, lines):
    cols = header.split()
    with (out / f"vacancy67-{name}.tsv").open("x", encoding="utf8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(cols)
        for line in lines:
            assert len(line) == len(cols) and all(str(k) for k in line), (name, line)
            w.writerow(line)


def pick(row, keys):
    return [row[k] for k in keys.split()]


def fingerprint(record):
    return sha256("\t".join(record).encode()).hexdigest()


def rng(r):
    return fingerprint(pick(r, "battle strategy platform"))


def by(path, tag, tick):
    return [r[2:] for r in rows(path, False) if len(r) >= 2 and r[:2] == [tag, str(tick)]]


assert sha(release / "EGY2.ew4save") == "34fb7f4c49af04b564a0824d5ad098c574b7be4d3c2b54688bb147eca92418f4"
identity = []
for file in ("trace.tsv", "log.tsv", "post.ew4save", "post.ew4save-428.ew4save", "post.ew4save-429.ew4save"):
    assert (old / file).read_bytes() == (common / file).read_bytes()
    identity.append(["movement", file, sha(old / file), sha(common / file)])
for a in sorted(current.glob("prior-off-*")):
    if a.suffix not in {".log", ".tsv", ".ew4save"}:
        continue
    b = current / a.name.replace("prior-off", "after-off")
    assert a.read_bytes() == b.read_bytes()
    identity.append(["disabled", a.name[len("prior-off-"):], sha(a), sha(b)])
assert len(identity) == 16
write("identity", "control item before after", identity)
controls = [x for x in rows(ref / "blocked53-cuts.tsv") if x["config"] == "ON" and x["arm"] == "1"]
checks = []
for a, b, c in zip(controls, rows(current / "control67.tsv"), rows(current / "current67.tsv"), strict=True):
    assert a["id"] == b["key"] == c["key"]
    assert all(a[k] == b[k] == c[k] for k in a if k not in ("id", "config", "arm", "input_sha", "ns"))
    checks.append([a["id"], b["plan_sha"], c["plan_sha"], b["end_sha"], c["end_sha"]])
write("holdout", "id plan0 plan1 end0 end1", checks)

# For 428 and 429 use the actual old checkpoints. The new 419 continuation diverges at 421.
clusters, opts, scores, marks = [], [], [], []
for tick in (421, 428, 429):
    before = old / "log.tsv"
    after = current / f"after-on-{419 if tick == 421 else tick}.log"
    for field in ("CLUSTER", "UNIT", "OPTION", "MOVE"):
        assert by(before, field, tick) == by(after, field, tick)
    for field in by(before, "CLUSTER", tick):
        clusters.append([tick] + field)
    for field in by(before, "OPTION", tick):
        opts.append([tick] + field)
    for unit, site in zip(by(before, "UNIT", tick), by(after, "SITE67", tick), strict=True):
        assert unit[:2] == site[:2]
        marks.append([tick] + unit + site[2:])
    for tag, src in [("base", before), ("fix", after)]:
        for rec in by(src, "SCORE", tick):
            if tick != 428 or rec[0] != "conditional":
                scores.append([tick, tag] + rec)
write("clusters", "tick origin active enemies spent target local weight potential size complete seed", clusters)
write("actors", "tick slot tile unit hp movement options blitz wait value weight threat", marks)
write("options", "tick slot option kind dst attack prior conditional retreat capture live", opts)
write("scores", "tick arm stage ply1 reply third total rank has2 has3 potential order", scores)
risk = rows(old / "risk.tsv", False)
assert not [r for r in risk if r[0] in ("ARRIVE", "BELIEF")]
write("pressure", "tick tile unit distance radius reach category", [r[1:] for r in risk if r[0] == "FOE"])
write("access", "tick dst hit available visible entered", [r[1:] for r in risk if r[0] == "RISK"])
assert [r for r in risk if r[0] == "HIT"] == [["HIT", "429", "16331", "15900", "118", "101", "159", "126"]]
for tick in ("428", "429"):
    assert by(old / "risk.tsv", "ROOT", tick)[0][-4:] == ["0", "0", "91", "1"]

orig = rows(old / "trace.tsv")
assert orig == rows(release / "actual-2.tsv")[418:429]
before419 = rows(old / "log.tsv", False)
after419 = rows(current / "after-on-419.log", False)
for tag in ("REVIEW", "DIRECTIVE"):
    assert [x for x in before419 if x[0] == tag] == [x for x in after419 if x[0] == tag]
windows = []
fields = "tick mode unit src dst command accepted anchor target mission before after assigned oep nodes opp_id self_loss other_loss same_rng"
for start in (419, 428, 429):
    source = release / "EGY2.ew4save" if start == 419 else old / f"post.ew4save-{start}.ew4save"
    base_steps = orig if start == 419 else [orig[start - 419]]
    fixed = current / f"after-on-{start}"
    for tag, seq in [("base", base_steps), ("fix", rows(fixed.with_suffix(".tsv")))]:
        for s in seq:
            windows.append([start, tag, sha(source)] + pick(s, fields) + [rng(s)])
write("windows", f"start arm source_sha {fields} rng", windows)

# Independent player saves. Do not join the updated second handover to the first.
turns, events, visits = [], [], []
event = "tick seat mode unit src dst command card accepted anchor target mission assigned oep opp_id opp_country self_loss other_loss claims cities ports"
for cycle in (1, 2):
    stem = f"actual-{cycle}"
    a = rows(release / (stem + ".tsv"))
    b = rows(current / (stem + ".tsv"))
    offset = next(i for i, (left, right) in enumerate(zip(a, b)) if left != right)
    assert a[offset]["seat"] == b[offset]["seat"] == "7"
    for arm, steps, root in [("base", a, release), ("fix", b, current)]:
        log = rows(root / (stem + ".log"), False)
        reviews = [x for x in log if x[0] == "REVIEW"]
        assert len(reviews) == len({x[2] for x in reviews}) == 32
        battle = {x[2]: x[1] for x in reviews}
        for rev in reviews:
            visits.append([cycle, arm] + rev[1:])
        assert log[-1][:2] == ["END", "round_boundary"] and log[-1][3] == log[-1][4] and log[-1][5] == "0"
        turns.append([cycle, arm, offset + 1, *log[-1][2:8], sha(root / (stem + ".tsv")),
                      sha(root / (stem + ".log")), sha(root / (stem + ".ew4save"))])
        for n, s in enumerate(steps, 1):
            assert int(s["tick"]) == n and s["accepted"] != "0" and int(s["nodes"]) <= 96
            if s["mode"] == "3":
                assert steps[n]["mode"] == "5"
            if s["mode"] == "5":
                keys = "seat unit src dst command card"
                assert n > 1 and steps[n - 2]["mode"] == "3" and pick(steps[n - 2], keys) == pick(s, keys)
                assert s["accepted"] == "1"
            if s["mode"] == "5" or s["seat"] in ("7", "25") or n == offset + 1:
                events.append([cycle, arm, battle[s["seat"]]] + pick(s, event))
write("handover", "cycle arm first_diff ticks issued settled rejected prompts reviews trace log save", turns)
write("reviews", "cycle arm battle seat info nodes options surge winner label score draws", visits)
write("events", f"cycle arm battle {event}", events)
