"""Capture only the 17 already identified reserve waits, or reuse stamped captures.
Pass the public evidence directory, scratch, archive of release 220 and asset directory.
Never run against the live game directory. Both executables must already be built.
"""

if not __debug__:
    raise RuntimeError("assertions required")
import csv
import sys
from collections import defaultdict, Counter
from pathlib import Path

folder = Path(sys.argv[1])


def read(name):
    return list(csv.DictReader((folder / name).read_text("utf8").splitlines(), delimiter="\t"))


raw = read("release206-steps.tsv")
reserved = {
    (d["cycle"], d["seat"], i): d
    for d in read("release206-directives.tsv")
    for i in d["reserves"].split(",")
    if i != "-"
}


def slot(d):
    return d["cycle"], d["seat"], d["unit"]


active = {slot(d) for d in raw if d["accepted"] == "1" and int(d["unit"])}
wait = [d for d in raw if d["mode"] == "6" and slot(d) in reserved and slot(d) not in active]
close = [d for d in wait if int(d["closer"])]


def before(d):
    return max(
        (
            v
            for v in raw
            if d["cycle"] == v["cycle"] and int(v["tick"]) <= int(d["tick"]) and int(v["reviews"])
        ),
        key=lambda v: int(v["tick"]),
    )


import json
import hashlib
import subprocess

q, archive, assets = map(Path, sys.argv[2:5])


def sha(b):
    return hashlib.sha256(b).hexdigest()


def canon(v):
    return json.dumps(v, separators=(",", ":")).encode()


waitgroups = defaultdict(list)
for d in wait:
    waitgroups[(int(d["cycle"]), int(before(d)["tick"]))].append(int(d["tick"]))


def combine(folder, exe, wanted=waitgroups, actual=True, first_only=False):
    origin = {}
    for e in read("release220-runs.tsv"):
        c = int(e["cycle"])
        saved = (archive / f"actual-{c}.tsv").read_bytes()
        assert sha(saved) == e["raw_steps_sha"]
        origin[c] = list(csv.DictReader(saved.decode().splitlines(), delimiter="\t"))
    seen = {}
    diffs = Counter()
    for (c, k), ticks in wanted.items():
        first, last = min(ticks) - k + 1, max(ticks) - k + 1
        r = folder / f"{c}_{k}"
        state = archive / f"cycle{c}step{k}.ew4save"
        params = [exe, assets, state, r, str(first), str(last)]
        out, log, stamp = [r.with_suffix("." + end) for end in ("tsv", "log", "ok")]
        if not out.exists():
            assert not log.exists() and not stamp.exists()
            trial = subprocess.run(params, capture_output=True, timeout=50)
            if trial.returncode:
                print(trial.stderr.decode("utf8")[-442:])
                trial.check_returncode()
            out.open("xb").write(trial.stdout)
            log.open("xb").write(trial.stderr)
            stamp.open("x").write(" ".join([sha(v.read_bytes()) for v in (exe, state, out, log)]))
        assert stamp.read_text().split() == [sha(v.read_bytes()) for v in (exe, state, out, log)]
        measured = list(csv.DictReader(out.read_text("utf8").splitlines(), delimiter="\t"))
        assert len(measured) == last
        events = defaultdict(list)
        for ln in log.read_text("utf8").splitlines():
            fields = ln.split("\t")
            if fields[0] == "v226":
                n = int(fields[1]) + k - 1
                assert n in ticks
                events[n].append(fields[2:])
        (source_review,) = [
            s for s in read("release220-reviews.tsv") if (int(s["cycle"]), int(s["tick"])) == (c, k)
        ]
        assert next(v for v in log.read_text("utf8").splitlines() if v.startswith("INPUT")).split("\t")[
            2:4
        ] == [source_review["battle_round"], source_review["seat"]]
        for j, item in enumerate(measured, k):
            baseline = origin[c][j - 1]
            assert int(baseline["tick"]) == j and int(item["tick"]) == j - k + 1
            assert (
                baseline["round"] == str(c)
                and item["round"] == source_review["battle_round"]
                and item["seat"] == source_review["seat"]
            )
            fields = [x for x in baseline if x != "round" and x != "tick" and baseline[x] != item[x]]
            if fields and actual:
                raise AssertionError((c, k, j, [(x, baseline[x][:10], item[x][:10]) for x in fields]))
            diffs.update(fields)
        for t in ticks:
            key = (c, t)
            file = folder / f"{c}_{k}-{t - k + 1}.ew4save"
            assert file.is_file() and events[t] and key not in seen
            f = defaultdict(list)
            for v in events[t]:
                f[v[0]].append(v[1:])
            seen[key] = dict(
                k=k, source=sha(state.read_bytes()), cut=sha(file.read_bytes()), events=events[t], packet=f
            )
        if first_only:
            break
    if diffs:
        print("diff", diffs)
    return seen


seen = combine(q / "raw", q / "observed/track.exe")


def packet(d):
    return seen[int(d["cycle"]), int(d["tick"])]["packet"]


def extra(selected, tag, exe):
    tasks = []
    root = q / "raw"
    for d in selected:
        c, i = int(d["cycle"]), int(d["tick"])
        v = seen[c, i]
        k = v["k"]
        file = root / f"{c}_{k}-{i - k + 1}.ew4save"
        assert sha(file.read_bytes()) == v["cut"]
        tasks.append(
            " ".join([str(c) + "-" + str(i), d["seat"], d["src"], d["target"], d["unit"], str(file)]) + "\n"
        )
    data = "".join(tasks).encode()
    save = q / "probe" / f"{tag}.out"
    sig = save.with_suffix(".ok")
    if not save.exists():
        assert not sig.exists()
        run = subprocess.run([exe, assets], input=data, capture_output=True, timeout=56)
        if run.returncode:
            print(run.stderr.decode("utf8")[-248:], run.stdout.decode("utf8")[-338:])
            run.check_returncode()
        save.open("xb").write(run.stdout)
        sig.open("x").write(" ".join(map(sha, (exe.read_bytes(), data, run.stdout))))
    assert sig.read_text().split() == list(map(sha, (exe.read_bytes(), data, save.read_bytes())))
    allrows = {}
    for line in save.read_text("utf8").splitlines():
        cmd, *fields = line.split("\t")
        if cmd == "CASE":
            key = tuple(map(int, fields.pop(0).split("-")))
            assert key not in allrows
            allrows[key] = defaultdict(list)
        allrows[key][cmd].append(fields if cmd == "END" else list(map(int, fields)))
    return allrows


alternatives = extra(close, "balance", q / "driver/counter.exe")


def counter(d):
    return alternatives[int(d["cycle"]), int(d["tick"])]


def normalized(measured, c, k):
    records = []
    for tick, x in enumerate(measured, k):
        d = {"cycle": str(c), **x}
        d["tick"] = str(tick)
        d["rng"] = sha(",".join(d.pop(n) for n in ["battle", "strategy", "platform"]).encode())
        records.append(d)
    return sha(canon(records))


record = []
for (c, k), ticks in waitgroups.items():
    stem = q / "raw" / f"{c}_{k}"
    measured = list(csv.DictReader(stem.with_suffix(".tsv").read_text("utf8").splitlines(), delimiter="\t"))
    record.append([c, k, len(measured), seen[c, ticks[0]]["source"], normalized(measured, c, k)])
cases = [
    [list(idx), r["k"], r["cut"], r["events"], dict(alternatives.get(idx, {}))] for idx, r in seen.items()
]
for name, entries in [("starts226", record), ("waits226", cases)]:
    body = b"".join(canon(row) + b"\n" for row in entries)
    print(name, len(entries), len(body), sha(body))
    dest = q / "public" / (name + ".jsonl")
    if dest.exists():
        assert dest.read_bytes() == body
    else:
        dest.open("xb").write(body)
