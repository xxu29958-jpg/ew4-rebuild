"""Check the original binary inputs and C++ outputs of model71, without restoring outcomes or fitting."""
import hashlib
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path.cwd() / "tools"))
import calibrate_combat_model as c
from strategy_lab.deployment import Exported, binary32


def get(path, digest):
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != digest:
        raise ValueError(f"different archive: {path.name}")
    return raw


def load_heads(data):
    if data["schema_version"] != 1 or tuple(data["feature_names"]) != c.FEATURE_NAMES:
        raise ValueError("incompatible feature schema")
    models = {}
    for name, item in data["heads"].items():
        values = dict(item, iterations=0, feature_indices=list(range(c.FEATURE_COUNT)))
        kind = values.pop("type")
        if kind == "laplace_logistic":
            models[name] = c.LaplaceLogisticModel(**values, val_log_loss_pre_temp=0, val_ece_pre_temp=0,
                                                 val_log_loss_post_temp=0)
        elif kind == "empirical_bayes_ridge":
            models[name] = c.EmpiricalBayesRidgeModel(**values)
        else:
            raise ValueError("wrong model kind")
    return models


def check(features, output, parameters):
    x = get(features, "671602ad02c3a6bfdad8dc6d67c3cb4195fde10a4fb8fcd1d034e2d0237cce16")
    native = get(output, "3ae2326dff5e03583cefe41544e8635870ef042b2dc6a6c56329321f5f2dc93f")
    spec = json.loads(get(parameters, "a89d4871d11a26c572b763f042f4390ea37a6b81454d4925854362c32671ce37"))
    norm = spec["feature_mean"], spec["feature_std"]
    models = load_heads(spec)
    deployed = Exported(c.TASK, models, norm)
    if deployed.absent:
        raise ValueError("missing predictor")
    clipped = missing = 0
    drift = [0] * 43
    for i, (raw, observed) in enumerate(zip(struct.iter_unpack("<26f", x),
                                              struct.iter_unpack("<43f", native), strict=True)):
        design, caps, absent = deployed.project(raw, allow_missing=True)
        pred = deployed.predict(raw, allow_missing=True)
        row = list(design)
        for name, _, _ in c.BINARY_HEADS:
            h = pred[name]
            row.extend([h.mean, h.logit_std, h.epistemic_std])
        for name, _, _ in c.CONTINUOUS_HEADS:
            h = pred[name]
            row.extend([h.mean, h.epistemic_std, h.total_std])
        u = .5 * (row[29] + row[32]) + .75 * .5 * (row[34] + row[37])
        row.append(binary32(min(1., max(0., u))))
        for j, (expected, got) in enumerate(zip(row, observed, strict=True)):
            drift[j] += struct.pack("<f", expected) != struct.pack("<f", got)
        if i < 20199:
            clipped += bool(caps)
            missing += bool(absent)
        else:
            err = None
            if not absent:
                z = c.build_design_matrix([dict(features=raw)], *norm, range(26))
                estimates = [models[h].predict_proba(z)[0] for h, _, _ in c.BINARY_HEADS]
                estimates += [models[h].predict(z)[0][0] for h, _, _ in c.CONTINUOUS_HEADS]
                err = max(abs(a - b) for a, b in zip(estimates, observed[27:42:3], strict=True))
            print(raw[0], len(caps), len(absent), err)
    print("rows", i + 1, "archive clipped/missing", clipped, missing, "differences", drift)
    if any(drift) or i + 1 != 20207 or clipped or missing:
        raise ValueError("review discrepancy")


if __name__ == "__main__":
    check(*map(Path, sys.argv[1:]))
