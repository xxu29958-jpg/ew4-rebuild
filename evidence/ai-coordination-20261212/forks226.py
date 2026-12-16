"""Capture each distinct closer opening already available, once, until the original handover boundary.
Use with the 06f202a offline branch executable. Never simulate any player action.
"""

from pathlib import Path
import sys
import csv
import subprocess
import hashlib
import json

if not __debug__:
    raise RuntimeError("run without -O")
here = Path(__file__).resolve().parent


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def dump(x):
    return json.dumps(x, separators=(",", ":"), sort_keys=True).encode()


def trials():
    for line in (here / "waits226.jsonl").read_text("utf8").splitlines():
        (c, t), k, cut, e, a = json.loads(line)
        if not a:
            continue
        (case,) = a["CASE"]
        battle, seat, src, uid, target = case[:5]
        closer = {r[0] for r in a["LIVE"] if r[1] < case[9]}
        choices = set()
        for j, kind, dest, attack, legal, *_ in a.get("R", []):
            if dest in closer and legal:
                assert kind in (2, 3)
                choices.add((j, dest, attack))
        if "W" not in a:
            for tag, *r in e:
                if tag == "STRAT" and int(r[1]) in closer:
                    choices.add((-1, int(r[1]), int(r[2])))
        assert choices
        for j, dest, attack in sorted(choices):
            yield [c, t, k, cut, j, src, dest, attack, seat, target, uid, battle]


def capture():
    evidence, q, archive, assets = map(Path, sys.argv[1:])
    exe = q / "branches/branch.exe"
    end = q / "ends"
    end.mkdir(exist_ok=True)
    runs = {
        int(d["cycle"]): d
        for d in csv.DictReader(
            (evidence / "release220-runs.tsv").read_text("utf8").splitlines(), delimiter="\t"
        )
    }
    out = []
    for spec in trials():
        c, t, k, cut, j, src, dest, attack, seat, target, uid, battle = spec
        path = q / "raw" / f"{c}_{k}-{t - k + 1}.ew4save"
        original = archive / f"actual-{c}.ew4save"
        assert sha(path) == cut and sha(original) == runs[c]["output_sha"]
        base = end / f"{c}-{t}-{j}"
        final, tab, log, stamp = [
            base.with_suffix("." + suffix) for suffix in ("ew4save", "tsv", "log", "ok")
        ]
        params = [exe, assets, path, final, original, *map(str, spec[4:10])]

        def identity():
            return [spec, *map(sha, [exe, original, final, tab, log])]

        if not stamp.exists():
            assert not any(x.exists() for x in (final, tab, log))
            trial = subprocess.run(params, capture_output=True, timeout=120)
            if trial.returncode:
                print(spec, trial.stderr.decode("utf8")[-520:], flush=True)
                trial.check_returncode()
            assert sha(path) == cut and sha(original) == runs[c]["output_sha"]
            tab.open("xb").write(trial.stdout)
            log.open("xb").write(trial.stderr)
            stamp.open("xb").write(dump(identity()))
        assert stamp.read_bytes() == dump(identity())
        print(c, t, j, tab.stat().st_size, flush=True)
        out.append([spec, final, tab, log])
    return out


def readv(path):
    return list(csv.DictReader(path.read_text("utf8").splitlines(), delimiter="\t"))


def parse(item):
    spec, final, tab, log = item
    c, t, k, cut, j, src, dest, attack, seat, target, uid, battle = spec
    observed = [v.split("\t") for v in log.read_text("utf8").splitlines()]
    states = {}
    summary = {}
    for ver in [4, 3]:
        key = str(ver)
        states[ver] = {
            int(v[4]): [int(v[2]), int(v[3]), int(v[5])] for v in observed if v[0:2] == ["ENDUNIT", key]
        }
        (summary[ver],) = [list(map(int, v[2:])) for v in observed if v[0:2] == ["CLOSE", key]]
    b = readv(tab)
    prior = readv(Path(sys.argv[3]) / f"actual-{c}.tsv")[t - 1 :]
    (end,) = [v for v in observed if v[0] == "END"]
    assert end[1] == "round_boundary" and int(end[2]) == len(b)
    assert end[3] == end[4] and end[5] == "0" and not any(x["accepted"] == "0" for x in b)
    assert all(x["uid_match"] == "1" for x in b if x["command"] == "1" and x["accepted"] == "1")
    for i, x in enumerate(b):
        if x["accepted"] == "1":
            assert (
                i > 0
                and b[i - 1]["accepted"] == "-1"
                and all(x[key] == b[i - 1][key] for key in ("seat", "unit", "src", "dst", "command"))
            )
    assert prior[0]["mode"] == "6" and int(prior[0]["unit"]) == uid and b[0]["oep"] == prior[0]["oep"]
    assert b[0]["same_rng"] == "1" and all(
        b[0][k] == prior[0][k]
        for k in (
            "battle",
            "strategy",
            "platform",
            "seat",
            "src",
            "anchor",
            "target",
            "unit",
            "sector",
            "mission",
            "planner",
        )
    )
    changes = [
        [d, states[4].get(d), states[3].get(d)]
        for d in sorted(states[3].keys() | states[4].keys())
        if states[4].get(d) != states[3].get(d)
    ]
    return dict(
        option=spec,
        log=sha(log),
        steps=sha(tab),
        output=sha(final),
        ticks=len(b),
        cost=[[int(x["tick"]), int(x["seat"]), int(x["nodes"])] for x in b if int(x["reviews"])],
        actions=[action(x) for x in b if x["accepted"] == "1"],
        units=changes,
        reference=summary[4],
        alternative=summary[3],
    )


keys = "tick seat unit src dst command card opp_id opp_country self_loss other_loss splash cities ports site water".split()


def action(x):
    return [int(x[k]) for k in keys]


def save():
    data = [parse(item) for item in capture()]
    dest = Path(sys.argv[2]) / "public" / "settle226.jsonl"
    body = b"".join(dump(r) + b"\n" for r in data)
    if dest.exists():
        assert dest.read_bytes() == body
    else:
        dest.open("xb").write(body)
    print("settle", len(data), len(body), sha(dest), sum(len(v["cost"]) for v in data))


if __name__ == "__main__":
    save()
