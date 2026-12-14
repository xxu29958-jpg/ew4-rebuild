"""Independent check of the exported Bayesian heads, separate from the fitted objective.

The training split uses the original double-precision design. This module
reconstructs the float literals and serving transform in bayesian.hpp for
comparison to a compiled consumer. It does not feed a decision or tune a fit.
"""
from __future__ import annotations

from dataclasses import dataclass, replace
import hashlib
import math
import struct

from . import bayesian as b
from .cpp_export import check_head, fmt_f32, predictor_header


def binary32(value):
    try:
        return struct.unpack("<f", struct.pack("<f", value))[0]
    except (OverflowError, struct.error) as exc:
        raise ValueError("out of range for float32") from exc


def literal(value):
    """Use the same decimal precision and underflow policy as code generation."""
    return binary32(float(fmt_f32(value)[:-1]))


def _rounded(head, width, binary):
    check_head(head, width + 1, binary=binary)
    scalars = ("temperature", "l2_lambda") if binary else ("noise_variance", "alpha", "beta")
    return replace(head, weights=list(map(literal, head.weights)),
                   cholesky_lower_packed=list(map(literal, head.cholesky_lower_packed)),
                   **{k: literal(getattr(head, k)) for k in scalars})


@dataclass(frozen=True)
class Estimate:
    mean: float
    epistemic_std: float
    logit_std: float | None = None
    total_std: float | None = None


def _estimate(head, z):
    if isinstance(head, b.LaplaceLogisticModel):
        p, scaled, variance = head.moments(z)
        sd = math.sqrt(variance)
        inv = 1.0 / max(1e-4, head.temperature)
        mode = b.sigmoid(scaled)
        slope = max(0.02, p * (1 - p))
        uncertainty = min(0.5, max(abs(mode - p), slope * min(3.0, sd * inv)))
        return Estimate(binary32(p), binary32(uncertainty), logit_std=binary32(sd))
    mean, variance, total = head.moments(z)
    return Estimate(binary32(mean), binary32(math.sqrt(variance)), total_std=binary32(total))


class Exported:
    """Reference values for a full ordered design. Report absent heads explicitly."""

    def __init__(self, task, heads, norm):
        self.features = task.features
        means, stds = norm
        n = len(self.features)
        if len(means) != n or len(stds) != n or any(s <= 0 for s in stds):
            raise ValueError("wrong fitted transform")
        self.means = tuple(map(literal, means))
        self.stds = tuple(map(literal, stds))
        self.small = tuple(i for i, s in enumerate(self.stds) if s <= binary32(1e-6))
        binary = {h[0] for h in task.binary}
        allowed = binary | {h[0] for h in task.fractions}
        if set(heads) - allowed:
            raise ValueError("unknown deployment head")
        self.heads = {name: _rounded(m, n, name in binary) for name, m in heads.items()
                      if m is not None and m.fitted}
        self.absent = sorted(allowed - self.heads.keys())

    def project(self, values, *, allow_missing=False):
        if len(values) != len(self.features):
            raise ValueError("wrong raw feature width")
        z, clipped, missing = [1.0], [], []
        for i, value in enumerate(values):
            raw = binary32(value)
            if not math.isfinite(raw):
                if not allow_missing:
                    raise ValueError("adapter does not allow missing features")
                missing.append(i)
                raw = self.means[i]
            sd = 1.0 if i in self.small else self.stds[i]
            t = (raw - self.means[i]) / sd
            if abs(t) > 12:
                clipped.append(i)
            z.append(binary32(min(12.0, max(-12.0, t))))
        return z, clipped, missing

    def predict(self, features, *, allow_missing=False):
        z, _, _ = self.project(features, allow_missing=allow_missing)
        return {name: _estimate(head, z) for name, head in self.heads.items()}


def read_predictor(task, header: bytes, *, sha256, schema, namespace):
    """Read this library's frozen predictor as data, without compiling or refitting.

    Pin the normalized header digest independently. The returned training ID
    is a claim of that artifact, not evidence about the underlying data.
    Only serving parameters are present. Training statistics are unavailable.
    """
    source = header.replace(b"\r\n", b"\n")
    if hashlib.sha256(source).hexdigest() != sha256:
        raise ValueError("unexpected predictor digest")
    text = source.decode("ascii")

    def field(prefix):
        _, marker, rest = text.partition(prefix + " = ")
        value, end, _ = rest.partition(";")
        if not marker or not end:
            raise ValueError("missing predictor field")
        return value

    def vector(name):
        data = field("model." + name)
        return [float(x.strip().removesuffix("f")) for x in data[2:-2].split(",")]

    def scalar(name):
        return float(field("model." + name).removesuffix("f"))

    training = field("inline constexpr std::string_view training_sha256")[1:-1]
    norm = vector("means"), vector("stds")
    heads = {}
    for binary, fields in ((True, task.binary), (False, task.fractions)):
        for key, _, _ in fields:
            args = dict(weights=vector(key + ".weights"), feature_indices=list(range(len(task.features))),
                        cholesky_lower_packed=vector(key + ".cholesky_lower_packed"), iterations=-1, train_n=-1)
            if binary:
                heads[key] = b.LaplaceLogisticModel(
                    **args, temperature=scalar(key + ".temperature"), l2_lambda=scalar(key + ".l2_lambda"),
                    grad_inf_norm=math.nan, val_log_loss_pre_temp=math.nan, val_ece_pre_temp=math.nan,
                    val_log_loss_post_temp=math.nan)
            else:
                heads[key] = b.EmpiricalBayesRidgeModel(
                    **args, alpha=scalar(key + ".alpha"), beta=scalar(key + ".beta"),
                    noise_variance=scalar(key + ".noise_variance"), gamma_effective=math.nan,
                    log_evidence=math.nan)
    # Reject anything outside the actual emitted grammar, including ignored
    # prefixes/suffixes, changed transforms, extra heads or reordered features.
    expected = predictor_header(task, norm, heads, schema=schema, namespace=namespace, training_sha256=training)
    if expected != text:
        raise ValueError("noncanonical predictor or task mismatch")
    return training, Exported(task, heads, norm)


def check_holdout(task, models, norm, rows):
    """Compare frozen research and serving predictions only on rows with a label."""
    task.check(rows)
    exported = Exported(task, models, norm)
    clipped = [0] * len(task.features)
    projected = []
    for row in rows:
        z, indices, _ = exported.project(row["features"])
        for i in indices:
            clipped[i] += 1
        projected.append(z)
    raw = b.build_design_matrix(rows, *norm, range(len(task.features)))
    scores = {}
    for name, target, _ in task.binary + task.fractions:
        if name not in exported.heads:
            continue
        indices = [i for i, r in enumerate(rows) if r[target] >= 0]
        if not indices:
            scores[name] = dict(n=0, skipped=True)
            continue
        old = models[name]
        actual = [_estimate(exported.heads[name], projected[i]) for i in indices]
        truth = [rows[i][target] for i in indices]
        design = [raw[i] for i in indices]
        mean = [v.mean for v in actual]
        if isinstance(old, b.LaplaceLogisticModel):
            ref = old.predict_proba(design)
            metrics = b.evaluate_binary_metrics(truth, mean)
        else:
            ref, _ = old.predict(design)
            metrics = b.evaluate_continuous_metrics(truth, mean, [v.total_std for v in actual])
        errors = [abs(a - b0) for a, b0 in zip(ref, mean, strict=True)]
        if not all(map(math.isfinite, errors)):
            raise ValueError("nonfinite prediction difference")
        scores[name] = dict(metrics=metrics, max_shift=max(errors), mean_shift=sum(errors) / len(errors))
    return dict(rows=len(rows), clipped=dict(zip(task.features, clipped)),
                unit_scales=[task.features[i] for i in exported.small], absent=exported.absent, scores=scores)
