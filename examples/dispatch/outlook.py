"""Predict days 4-8 using only public commitments from days 1-3. No match is run."""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path
import subprocess
import sys
from tempfile import NamedTemporaryFile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fit  # noqa: E402
from fit import require  # noqa: E402
from strategy_lab import calibration  # noqa: E402
from strategy_lab.artifacts import fingerprint  # noqa: E402
from strategy_lab.cpp_export import predictor_header  # noqa: E402
from strategy_lab.deployment import Exported, binary32  # noqa: E402
from strategy_lab.statistics import paired_differences  # noqa: E402

ARCHIVE = "73a8225ecbbf35acb06f5f97afe03c95a3cc78887c22013eeead58c33504acad"
SCHEMA = "relay.1.day3"
FIELDS = ("log_ratio", "log_scale", "diversity", "other_diversity", "frequency", "other_frequency", "overlap")
TASK = calibration.Task(FIELDS, (("lead", "ahead", "base_lead"),), (("service", "share", "base_service"),),
                        {"constant": None, "outlook": tuple(range(len(FIELDS)))}, "outlook", "seed")


def extract(events):
    # Job ID belongs to a public batch. End-of-game receipts are in arrival
    # order and may describe much earlier starts. Do not slice by row number.
    matches = defaultdict(list)
    for r in events:
        matches[r["seed"]].append(r)
    rows = []
    for key, trips in sorted(matches.items()):
        orders = [set(), set()]
        loads = [[0] * 3, [0] * 3]
        future = [[], []]
        slots, sizes, loaded = set(), {}, defaultdict(int)
        for r in trips:
            side, van, job = r["side"], r["van"], r["job"]
            slot = (side, van, job // 5)
            require(slot not in slots, "two departures by one van on one day")
            slots.add(slot)
            load = r["features"][2]
            require(sizes.setdefault(job, load) == load, "inconsistent public load")
            loaded[side, job // 5] += load
            require(loaded[side, job // 5] <= 5, "infeasible daily load")
            if job < 15:
                loads[side][van] += load
                orders[side].add(job)
            else:
                future[side].append(int(r["result"] == 0))
        for side in (0, 1):
            other = 1 - side
            public = (*loads[side], len(orders[side]), *loads[other], len(orders[other]),
                      len(orders[side] & orders[other]))
            successes = sum(future[side])
            rows.append(dict(seed=key, side=side, public=public, ahead=int(successes > sum(future[other])),
                             share=successes / len(future[side]) if future[side] else -1))
    return rows


def reference(values):
    # Independent algebra, including the empty set and unused channels.
    def diversity(v):
        total = sum(v)
        return ((math.log(total) - sum(x*math.log(x) for x in v if x) / total) / math.log(3)
                if total else 0.)
    a, b = values[:3], values[4:7]
    n, m, shared = values[3], values[7], values[8]
    return (math.log1p(sum(a)) - math.log1p(sum(b)), math.log((sum(a) + sum(b) + 2) / 6),
            diversity(a), diversity(b), n/9, m/9, shared / max(1, n + m - shared))


def native(exe, rows, header):
    payload = "".join(" ".join(map(str, row["public"])) + "\n" for row in rows)
    result = subprocess.run([exe], input=payload, text=True, capture_output=True, timeout=30, check=True)
    lines = result.stdout.splitlines()
    require(len(lines) == len(rows) + 1 and lines[0].split() == [SCHEMA, *header], "wrong model or count")
    return [list(map(float, line.split())) for line in lines[1:]]


def difference(a, b):
    require(len(a) == len(b) and all(map(math.isfinite, b)), "bad compiled output")
    error = max(abs(x - y) for x, y in zip(a, b))
    require(math.isfinite(error) and error < 2e-6, "compiled discrepancy")
    return error


def train(train_rows, tune):
    # Both adapters use the same Bayesian fitting and export code. No seed,
    # identifier, final digest, receipt, date or sensor enters the design.
    models, norm = calibration.fit(TASK, train_rows, tune)
    identity = fingerprint((SCHEMA, FIELDS, train_rows, tune))
    heads = models[TASK.deploy]
    header = predictor_header(TASK, norm, heads, schema=SCHEMA, training_sha256=identity, namespace="outlook_fit")
    return identity, header, models, norm


def assess(rows, models, norm, serving, predictor, identity):
    actual = native(predictor, rows, [identity])
    errors = []
    for r, values in zip(rows, actual, strict=True):
        prediction = serving.predict(r["features"])
        p, s = prediction["lead"], prediction["service"]
        errors.append(difference((p.mean, p.logit_std, p.epistemic_std, s.mean, s.epistemic_std, s.total_std), values))
    deltas = {}
    for name, key, baseline, index in (("lead", "ahead", "base_lead", 0), ("service", "share", "base_service", 3)):
        paired = [(r["seed"], r["side"], (r[baseline] - r[key])**2, (v[index] - r[key])**2)
                  for r, v in zip(rows, actual, strict=True) if r[key] != -1]
        deltas[name] = paired_differences(paired, 116) if paired else {"groups": 0}
    return dict(max_abs=max(errors), deployed_squared_error_delta=deltas,
                fit_metrics=calibration.evaluate(TASK, models, norm, rows))

def challenge(parts, rows, exe):
    for key, records in parts.items():
        # Change all receipts, remove private inputs and break arrival order
        # after the archive checks, so that valid raw input is still required.
        perturbed = [dict(seed=r["seed"], side=r["side"], job=r["job"], van=r["van"],
                          features=[None, None, r["features"][2]], result=int(r["result"] == 0))
                     for r in reversed(records)]
        before = extract(records)
        after = extract(perturbed)
        require(before == extract(reversed(records)), "arrival order affected target")
        require([r["public"] for r in after] == [r["public"] for r in before], "future leak")
        require(any(a["share"] != b["share"] for a, b in zip(after, before)), "ineffective negative control")
        require([r["seed"] for r in rows[key]] == [r["seed"] for r in after], "seed leak")
    empty = dict(seed=123, side=1, job=2, van=1, features=[None, None, 2], result=1)
    require(all(r["share"] == -1 and not r["ahead"] for r in extract([empty])), "missing label")
    zero = [dict(public=(0,) * 9)]
    require(difference(reference(zero[0]["public"]), native(exe, zero, FIELDS)[0]) < 2e-6, "empty fleets")
    for bad in ("", "1 0 0 0 0 0 0 0 0", "0 0 0 0 0 0 0 0 1", "0 0 0 0 0 0 0 0 0 2"):
        result = subprocess.run([exe], input=bad + "\n", text=True, capture_output=True, timeout=30)
        require(result.returncode == 1 and result.stderr, "bad public counts accepted")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("extractor", type=Path)
    parser.add_argument("--events", type=Path, default=HERE / "events.tsv")
    parser.add_argument("--sha256", default=ARCHIVE, help="LF digest of the complete verified trip archive")
    parser.add_argument("--emit", type=Path, help="Generated CMake build output")
    parser.add_argument("--predictor", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.report and not args.predictor:
        parser.error("--report requires --predictor")
    data = args.events.read_bytes().replace(b"\r\n", b"\n")
    require(fit.digest(data) == args.sha256, "wrong or incomplete receipt archive")
    parts = fit.prepare(data)
    rows = {key: extract(records) for key, records in parts.items()}
    report = dict(schema=SCHEMA, fields=FIELDS, events_sha256=args.sha256, splits={})
    for name, group in rows.items():
        diffs = []
        for r, values in zip(group, native(args.extractor, group, FIELDS), strict=True):
            diffs.append(difference(reference(r["public"]), values))
            r["features"] = list(map(binary32, values))
        report["splits"][name] = dict(seeds=sorted({r["seed"] for r in group}), views=len(group),
                                       missing=sum(r["share"] == -1 for r in group), max_feature_error=max(diffs),
                                       ties=len(group)//2 - sum(r["ahead"] for r in group))
    identity, header, models, norm = train(rows["train"], rows["tune"])
    report.update(fit_sha256=identity, header_sha256=fit.digest(header.encode()))
    if args.emit:
        # CMake owns the generated file. Replace only after a complete fit.
        if args.emit.exists():
            require(not args.emit.is_symlink() and
                    f'namespace outlook_fit {{\ninline constexpr std::string_view schema = "{SCHEMA}";'
                    in args.emit.read_text(encoding="utf8"), "unrelated model output")
        with NamedTemporaryFile(mode="w", encoding="utf8", newline="\n", dir=args.emit.parent,
                                prefix=args.emit.name, delete=False) as stream:
            stream.write(header)
        Path(stream.name).replace(args.emit)
    if args.predictor:
        challenge(parts, rows, args.extractor)
        serving = Exported(TASK, models[TASK.deploy], norm)
        require(not serving.absent, "missing forecast")
        for _, key, base in TASK.binary + TASK.fractions:
            observed = [r[key] for r in rows["train"] if r[key] != -1]
            for group in rows.values():
                for r in group:
                    r[base] = sum(observed) / len(observed)
        report["holdouts"] = {}
        for name in ("held", "unseen"):
            result = assess(rows[name], models, norm, serving, args.predictor, identity)
            report["holdouts"][name] = result
            print(name, "paired", {k: v.get("ci95") for k, v in result["deployed_squared_error_delta"].items()},
                  "max_abs", result["max_abs"])
        if args.report:
            fit.output(args.report, json.dumps(report, indent=2, allow_nan=False, sort_keys=True) + "\n")
    print(SCHEMA, "fit", identity)


if __name__ == "__main__":
    main()
