"""Fit the relay predictor. Uses only the documented trip log and strategy_lab."""
from __future__ import annotations

import argparse
import csv
import hashlib
import io
import json
import math
from collections import Counter
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from strategy_lab import calibration  # noqa: E402
from strategy_lab.bayesian import build_design_matrix  # noqa: E402
from strategy_lab.cpp_export import predictor_header  # noqa: E402

SCHEMA = "relay.1.departure"
FEATURES = ("slack", "minutes", "load", "jam_permille", "route_stops", "entropy_milli")
TASK = calibration.Task(
    FEATURES, (("deadline", "on_time", "default_deadline"),), (("delay", "delay", "default_delay"),),
    {"fixed": None, "distance": (0, 1, 2), "sensor": tuple(range(len(FEATURES)))}, "sensor", "seed")
FIELDS = ("network", "map_key", "seed", "side", "van", "job", *FEATURES, "on_time", "extra_shifts", "result", "final")
PARTS = ("train", "tune", "held", "unseen")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def canonical(obj):
    return json.dumps(obj, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def prepare(data):
    """Delta is a never-trained network. Split other complete matches by seed."""
    reader = csv.DictReader(io.StringIO(data.decode("utf8")), delimiter="\t")
    require(tuple(reader.fieldnames or ()) == FIELDS, "wrong event schema or feature order")
    identities, maps, seen, matches = {}, {}, set(), {}
    for item in reader:
        require(None not in item and None not in item.values(), "missing or extra field")
        net = item.pop("network")
        require(net and net.isascii() and net.isidentifier(), "invalid network name")
        d = {k: int(v) for k, v in item.items()}
        seed, key, last = (d[k] for k in ("seed", "map_key", "final"))
        require(min(seed, key, last) >= 0 and max(seed, key, last) < (1 << 64), "bad identity")
        require(maps.setdefault(net, key) == key and identities.setdefault(key, net) == net, "map mismatch")
        match = matches.setdefault(seed, (net, last, []))
        require(match[:2] == (net, last), "same seed spans different matches")
        trip = seed, d["side"], d["job"]
        require(trip not in seen, "duplicate dispatch")
        seen.add(trip)
        require(d["side"] in (0, 1) and 0 <= d["van"] < 3 and 0 <= d["job"] < 40, "bad trip key")
        slack, minutes, load, risk, stops, entropy = x = [d[k] for k in FEATURES]
        require(0 <= slack <= 3 and 0 <= minutes <= 16 and 1 <= load <= d["van"] + 1
                and 0 <= risk <= 1000 and 1 <= stops <= 10 and 0 <= entropy <= 1000, "feature domain")
        y, delay, outcome = (d[k] for k in ("on_time", "extra_shifts", "result"))
        require(0 <= delay <= 3 and y == int(delay <= slack), "inconsistent label")
        require(outcome in (0, 1, 2) and bool(y) == (outcome != 1), "inconsistent receipt")
        # Predeclared heuristic, also the fallback for the C++ adapter.
        match[2].append(dict(seed=seed, network=net, side=d["side"], van=d["van"], job=d["job"],
                             features=x, on_time=y, delay=delay / 3, default_deadline=(.35, .7, .9, 1.)[slack],
                             default_delay=1/3, result=outcome, map_key=key, final=last))
    require("delta" in maps and len(maps) >= 2, "missing domain holdout")
    parts = {name: [] for name in PARTS}
    for name in sorted(maps):
        seeds = sorted(k for k, m in matches.items() if m[0] == name)
        n = len(seeds)
        require(n >= 8, "too few independent matches")
        for i, seed in enumerate(seeds):
            part = "unseen" if name == "delta" else "train" if i < 5*n//8 else "tune" if i < 13*n//16 else "held"
            parts[part].extend(matches[seed][2])
    groups = [{r["seed"] for r in rows} for rows in parts.values()]
    require(all(groups) and sum(map(len, groups)) == len(set.union(*groups)), "group overlap")
    return parts


def fit(train, tune):
    models, norm = calibration.fit(TASK, train, tune)
    identity = digest(canonical([SCHEMA, FEATURES, train, tune]))
    source = predictor_header(TASK, norm, models[TASK.deploy], schema=SCHEMA,
                              training_sha256=identity, namespace="relay_fit")
    return source, identity, models, norm


def compare(exe, rows, models, norm, identity):
    design = build_design_matrix(rows, *norm, range(len(FEATURES)))
    p = models["deadline"].predict_proba(design)
    mu, sd = models["delay"].predict(design)
    data = "".join(" ".join(map(str, r["features"])) + "\n" for r in rows)
    out = subprocess.run([exe], input=data, text=True, capture_output=True, check=True).stdout.splitlines()
    require(out and out[0] == f"{SCHEMA} {identity}", "wrong deployed model")
    predictions = [tuple(map(float, line.split())) for line in out[1:]]
    require(len(predictions) == len(rows) and all(len(r) == 3 for r in predictions), "prediction count")
    errors = [abs(v - w) for a, b in zip(zip(p, mu, sd), predictions) for v, w in zip(a, b)]
    require(all(math.isfinite(e) and e < 2e-6 for e in errors), "deployed model prediction mismatch")
    return {"rows": len(rows), "max_abs": max(errors)}


def results(data, predictor=None):
    parts = prepare(data)
    source, identity, models, norm = fit(parts["train"], parts["tune"])
    metrics = {name: calibration.evaluate(TASK, models, norm, parts[name]) for name in ("held", "unseen")}
    summary = dict(schema=SCHEMA, features=FEATURES, events_sha256=digest(data), fit_sha256=identity,
                   header_sha256=digest(source.encode()), metrics=metrics,
                   splits={key: dict(rows=len(rows), seeds=sorted({r["seed"] for r in rows}),
                                     networks=sorted({r["network"] for r in rows}),
                                     results=dict(Counter(r["result"] for r in rows)))
                           for key, rows in parts.items()})
    if predictor:
        summary["parity"] = compare(predictor, parts["held"] + parts["unseen"], models[TASK.deploy], norm, identity)
    return source, summary


def output(path, text):
    if path.exists():
        require(path.read_text(encoding="utf8") == text, f"existing output differs: {path.name}")
    else:
        with path.open("x", encoding="utf8", newline="\n") as f:
            f.write(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", type=Path, default=HERE / "events.tsv")
    parser.add_argument("--emit", type=Path)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--predictor", type=Path)
    parser.add_argument("--check-header", type=Path)
    args = parser.parse_args()
    data = args.events.read_bytes().replace(b"\r\n", b"\n")
    model, report = results(data, args.predictor)
    if args.check_header:
        require(args.check_header.read_text(encoding="utf8") == model, "unreproduced model header")
    if args.emit:
        output(args.emit, model)
    if args.report:
        output(args.report, json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n")
    print("fit", report["fit_sha256"], report.get("parity", ""))
    for key in ("held", "unseen"):
        for design, scores in report["metrics"][key].items():
            print(key, design, scores["deadline"]["n"], "brier", round(scores["deadline"]["brier"], 6),
                  "delay_rmse", round(scores["delay"]["rmse"], 6))


if __name__ == "__main__":
    main()
