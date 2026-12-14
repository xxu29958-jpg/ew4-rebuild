"""A different prediction task. Exercise fitted parameters across Python and C++."""
import argparse
from dataclasses import replace
from hashlib import sha256
import json
from pathlib import Path
import random
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.bayesian import build_design_matrix, split_groups
from strategy_lab.calibration import Task, holdout
from strategy_lab.cpp_export import predictor_header
from strategy_lab.deployment import Exported, check_holdout, read_predictor


TASK = Task(("arrival", "service", "slack"), (("on_time", "met", "default_met"),),
            (("busy", "load", "default_load"),), {"median": None, "full": [0, 1, 2]}, "full", "day")


def events():
    # The job that arrived in a given minute joins the queue. Unseen extra work affects its deadline.
    for day in range(21):
        rng = random.Random(day + 71)
        finish = 0
        for minute in range(14):
            arrival = 3 * minute
            service, slack = rng.randint(1, 4), rng.randint(2, 9)
            finish = max(arrival, finish) + service + rng.randint(0, 1)
            yield dict(day=day, features=[arrival, service, slack], met=int(finish <= arrival + slack),
                       load=min(1.0, (finish - arrival) / 10), default_met=0.5, default_load=0.5)


def expect_failure(fn):
    try:
        fn()
    except ValueError:
        return
    raise RuntimeError("expected rejection")


def study():
    data = list(events())
    groups = split_groups((r["day"] for r in data), split_rng_seed=51)
    tr, va, te = ([r for r in data if r["day"] in g] for g in groups)
    metrics, models, norm = holdout(TASK, tr, va, te)
    digest = sha256(json.dumps([tr, va], sort_keys=True).encode()).hexdigest()
    options = dict(schema="queue.v1", training_sha256=digest, namespace="queue_fit")
    source = predictor_header(TASK, norm, models, **options)
    changed = [dict(r, met=1 - r["met"], load=1 - r["load"]) for r in te]
    metrics2, models2, norm2 = holdout(TASK, tr, va, changed)
    if metrics == metrics2 or source != predictor_header(TASK, norm2, models2, **options):
        raise RuntimeError("holdout data leaked into the trained predictor or was not evaluated")
    expect_failure(lambda: holdout(TASK, tr, va, te + tr[:1]))
    expect_failure(lambda: holdout(TASK, tr, va + tr[:1], te))
    expect_failure(lambda: holdout(TASK, tr, va, [dict(te[0], features=[1])]))
    expect_failure(lambda: replace(TASK, designs={"full": [1, 0, 2]}))
    expect_failure(lambda: replace(TASK, features=("arrival", "slack", "slack")))
    expect_failure(lambda: predictor_header(TASK, norm, {}, **options))
    expect_failure(lambda: predictor_header(TASK, ([0, 1, float("nan")], norm[1]), models, **options))
    expect_failure(lambda: split_groups([1, 2, 3], [1], [2], [1, 3], split_rng_seed=0))
    z = build_design_matrix(te, *norm, range(3))
    p = models["on_time"].predict_proba(z)
    mu, sd = models["busy"].predict(z)
    serving = Exported(TASK, models, norm)

    def read(data, pin=None):
        return read_predictor(TASK, data, schema=options["schema"], namespace=options["namespace"],
                              sha256=pin or sha256(data).hexdigest())

    body = source.encode("ascii")
    training, frozen = read(body.replace(b"\n", b"\r\n"), sha256(body).hexdigest())
    if training != digest or any(frozen.predict(r["features"]) != serving.predict(r["features"]) for r in te):
        raise RuntimeError("archived predictor changed")
    expect_failure(lambda: read(body, "0" * 64))
    for bad in (body + b" ", body[:-5], body.replace(b"queue.v1", b"queue.v2"),
                body.replace(b'"service", "slack"', b'"slack", "service"'),
                body.replace(b" = true;", b" = false;", 1), body.replace(b"return model;", b"return {};"),
                body.replace(b"model.busy.weights", b"model.wrong.weights")):
        expect_failure(lambda: read(bad))
    expect_failure(lambda: serving.predict([1, 2]))
    expect_failure(lambda: serving.predict([1, 2, float("nan")]))
    expect_failure(lambda: Exported(TASK, dict(models, busy=models["on_time"]), norm))
    expect_failure(lambda: Exported(TASK, dict(models, extra=models["busy"]), norm))
    expect_failure(lambda: Exported(TASK, dict(models, busy=replace(models["busy"], noise_variance=-1)), norm))
    expect_failure(lambda: Exported(TASK, dict(models, on_time=replace(models["on_time"], temperature=0)), norm))
    expect_failure(lambda: Exported(TASK, models, (norm[0], [1, 2, 0])))
    if Exported(TASK, {"busy": models["busy"]}, norm).absent != ["on_time"]:
        raise RuntimeError("missing deployment not reported")
    narrow = ([1., 2., 3.], [1e-6, 1e-7, 0.5])
    unusual = Exported(TASK, models, narrow)
    if unusual.project([float("nan"), 4, -21], allow_missing=True) != ([1., 0., 2., -12.], [2], [0]):
        raise RuntimeError("invalid scale or missing-data policy")
    report = check_holdout(TASK, models, narrow, [dict(te[0], features=[5, 7, -21])])
    if report["unit_scales"] != ["arrival", "service"] or report["clipped"]["slack"] != 1:
        raise RuntimeError("missing production drift")
    samples = te + [{"features": row} for row in ([1e6, -1e6, 0], [-1e6, 1, 1e6])]
    predictions = []
    for r in samples:
        out = serving.predict(r["features"])
        a, b = out["on_time"], out["busy"]
        predictions.append((a.mean, b.mean, b.total_std, a.logit_std, a.epistemic_std, b.epistemic_std))
    for before, after in zip(zip(p, mu, sd), predictions[:len(te)], strict=True):
        if any(abs(x - y) >= 2e-6 for x, y in zip(before, after[:3], strict=True)):
            raise RuntimeError("unexpected queue holdout drift")
    return source, samples, predictions


def main():
    parser = argparse.ArgumentParser()
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--emit", type=Path)
    action.add_argument("--compare", type=Path)
    args = parser.parse_args()
    source, test, expected = study()
    if args.emit:
        args.emit.write_text(source, encoding="utf8", newline="\n")
        return
    inputs = "".join(" ".join(map(str, r["features"])) + "\n" for r in test)
    out = subprocess.run([args.compare], input=inputs, text=True, capture_output=True, check=True).stdout
    got = [list(map(float, line.split())) for line in out.splitlines()]
    if len(expected) != len(got) or any(len(row) != 6 for row in got):
        raise RuntimeError("missing predictions")
    errors = [abs(x - y) for a, b in zip(expected, got) for x, y in zip(a, b)]
    if not all(e < 2e-6 for e in errors):
        raise RuntimeError("C++ export changed held-out predictions")
    print(f"queue holdout rows={len(test)-2} extremes=2 max float32 error={max(errors):.3g}")


if __name__ == "__main__":
    main()
