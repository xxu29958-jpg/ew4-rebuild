"""Model comparisons with separate fitting, validation and holdout evaluation."""
from __future__ import annotations

from dataclasses import dataclass
import math
import random
from typing import Mapping, Sequence

from . import bayesian as b


# (reported name, target column, baseline prediction column). Missing labels use -1.
Head = tuple[str, str, str]


@dataclass(frozen=True)
class Task:
    features: tuple[str, ...]
    binary: tuple[Head, ...]
    fractions: tuple[Head, ...]
    designs: Mapping[str, Sequence[int] | None]  # None reads the adapter's baseline predictions
    deploy: str
    group: str

    def __post_init__(self):
        if not self.features or len(set(self.features)) != len(self.features):
            raise ValueError("empty or ambiguous feature schema")
        names = [h[0] for h in self.binary + self.fractions]
        if not names or len(set(names)) != len(names):
            raise ValueError("empty or ambiguous prediction schema")
        if tuple(self.designs.get(self.deploy) or ()) != tuple(range(len(self.features))):
            raise ValueError("deployment model must cover the ordered feature schema")
        for cols in self.designs.values():
            if cols is not None and (len(cols) != len(set(cols)) or
                                     any(j < 0 or j >= len(self.features) for j in cols)):
                raise ValueError("duplicate or out-of-range feature index")

    def check(self, rows):
        for r in rows:
            if len(r["features"]) != len(self.features) or not all(map(math.isfinite, r["features"])):
                raise ValueError("invalid features")
            if r[self.group] is None:
                raise ValueError("missing independent group")
            for _, key, _ in self.binary:
                if r[key] not in (-1, 0, 1):
                    raise ValueError("invalid binary label")
            for _, key, _ in self.fractions:
                if r[key] != -1 and not 0.0 <= r[key] <= 1.0:
                    raise ValueError("invalid fractional label")


def _separate(task, *parts):
    seen = set()
    for rows in parts:
        groups = {r[task.group] for r in rows}
        if groups & seen:
            raise ValueError("shared group across splits")
        seen |= groups


def fit(task, train, validation, lambda_grid=b.DEFAULT_LAMBDA_GRID,
        temp_ece_threshold=0.02, min_rows_per_head=10):
    """Return all fitted designs and the train-only transform. No holdout argument."""
    if not lambda_grid or not all(math.isfinite(v) and v > 0 for v in lambda_grid):
        raise ValueError("invalid regularization grid")
    if min_rows_per_head < 1 or not math.isfinite(temp_ece_threshold):
        raise ValueError("invalid fit threshold")
    task.check(train)
    task.check(validation)
    _separate(task, train, validation)
    means, stds = b.fit_standardizer(train)
    models = {name: {} for name in task.designs}
    for head in task.binary + task.fractions:
        name, target, _ = head
        binary = head in task.binary
        tr = [r for r in train if r[target] >= 0]
        va = [r for r in validation if r[target] >= 0]
        y = [int(r[target]) if binary else float(r[target]) for r in tr]
        if len(y) < min_rows_per_head or (binary and len(set(y)) < 2):
            continue
        for design, columns in task.designs.items():
            if columns is None:
                models[design][name] = None
                continue
            z = b.build_design_matrix(tr, means, stds, columns)
            if binary:
                z_val = b.build_design_matrix(va, means, stds, columns)
                model = b.fit_laplace_logistic_tuned(
                    z, y, z_val, [int(r[target]) for r in va], columns, lambda_grid, temp_ece_threshold)
            else:
                model = b.fit_empirical_bayes_ridge(z, y, columns)
            models[design][name] = model
    return models, (means, stds)


def _metrics(binary, y, predictions, deviations):
    if not y:
        return {"n": 0, "skipped": True}
    if binary:
        return b.evaluate_binary_metrics(y, predictions)
    return b.evaluate_continuous_metrics(y, predictions, deviations or None)


def evaluate(task, models, norm, test, *, out_of_fold=None):
    """Score a fixed fit. Folds pool predictions, never averages of fold scores."""
    task.check(test)
    metrics = {name: {} for name in task.designs}
    for head in task.binary + task.fractions:
        name, target, baseline = head
        binary = head in task.binary
        rows = [r for r in test if r[target] >= 0]
        y = [int(r[target]) if binary else float(r[target]) for r in rows]
        for design, columns in task.designs.items():
            if not y or name not in models[design]:
                if out_of_fold is None:
                    metrics[design][name] = {"n": len(y), "skipped": True}
                continue
            mdl = models[design][name]
            deviations = []
            if columns is None:
                p = [float(r[baseline]) for r in rows]
                if not all(map(math.isfinite, p)):
                    raise ValueError("invalid baseline predictions")
                p = [max(0.0, min(1.0, value)) for value in p]
            else:
                z = b.build_design_matrix(rows, *norm, columns)
                if binary:
                    p = mdl.predict_proba(z)
                else:
                    p, deviations = mdl.predict(z, clip_unit=True)
            m = _metrics(binary, y, p, deviations)
            if out_of_fold is not None:
                truth, pred, sd = out_of_fold[design, name]
                truth.extend(y)
                pred.extend(p)
                sd.extend(deviations)
            elif mdl is not None:
                fields = (("l2_lambda", "temperature", "grad_inf_norm", "iterations") if binary else
                          ("alpha", "beta", "noise_variance", "gamma_effective", "log_evidence", "iterations"))
                m.update({field: getattr(mdl, field) for field in fields})
            metrics[design][name] = m
    return metrics


def crossed_splits(task, train, validation, test, *, domain, levels):
    """Partition by an *already specified* independent split and held-out domains.

    Hold the test groups out of every fit and every choice. Remove the held-out
    level from training and validation as well. Empty folds stay visible. No
    domain may be selected or dropped using the labels in the test split.
    """
    labels = tuple(levels)
    if not labels or len(labels) != len(set(labels)) or None in labels:
        raise ValueError("expected distinct, nonempty domain levels")
    parts = (tuple(train), tuple(validation), tuple(test))
    for rows in parts:
        if any(r.get(task.group) is None or r.get(domain) not in labels for r in rows):
            raise ValueError("missing group or undeclared domain")
    _separate(task, *parts)
    return {
        d: tuple(tuple(r for r in rows if (r[domain] == d) == (i == 2))
                 for i, rows in enumerate(parts))
        for d in labels
    }


def label_support(task, *parts):
    """Count eligible outcomes, distinct groups and positive events per head."""
    results = []
    for part in parts:
        rows = tuple(part)
        task.check(rows)
        heads = {}
        for head in task.binary + task.fractions:
            name, key, _ = head
            sample = [r for r in rows if r[key] >= 0]
            counts = dict(rows=len(sample), groups=len({r[task.group] for r in sample}))
            if head in task.binary:
                counts.update(positives=sum(int(r[key]) for r in sample))
            heads[name] = counts
        results.append(dict(rows=len(rows), groups=len({r[task.group] for r in rows}), heads=heads))
    return results


def holdout(task, train, validation, test, **options):
    if not train or not test:
        raise ValueError("empty training or holdout split")
    _separate(task, train, validation, test)
    models, norm = fit(task, train, validation, **options)
    return evaluate(task, models, norm, test), models[task.deploy], norm


def crossed_holdout(task, train, validation, test, *, domain, levels, **options):
    """Score only the intended full design on unseen groups in each unseen domain."""
    from dataclasses import replace

    folds = crossed_splits(task, train, validation, test, domain=domain, levels=levels)
    restricted = replace(task, designs={task.deploy: task.designs[task.deploy]})
    result = {}
    for level, (tr, va, te) in folds.items():
        counts = label_support(task, tr, va, te)
        summary = dict(zip(("train", "validation", "test"), counts))
        if not tr or not va or not te:
            summary["skipped"] = "empty training, validation or test partition"
        else:
            scores, _, _ = holdout(restricted, tr, va, te, **options)
            summary["scores"] = scores[task.deploy]
            summary["no_validation_labels"] = [
                name for name, support in summary["validation"]["heads"].items() if not support["rows"]
            ]
        result[level] = summary
    return result


def leave_domain_out(task, rows, *, domain, priority=(), split_seed, **options):
    """Hold out one domain and tune on groups in the others. This tests domain transfer.
    Groups may occur in several domains. Use holdout() for independent group validation.
    """
    present = sorted({r[domain] for r in rows})
    order = [d for d in dict.fromkeys(priority) if d in present]
    order.extend(d for d in present if d not in order)
    heads = task.binary + task.fractions
    oof = {(model, h[0]): ([], [], []) for h in heads for model in task.designs}
    folds = {}
    for d in order:
        test = [r for r in rows if r[domain] == d]
        other = [r for r in rows if r[domain] != d]
        if not test or not other:
            continue
        groups = sorted({r[task.group] for r in other})
        random.Random(split_seed(d)).shuffle(groups)
        n = max(1, int(round(0.20 * len(groups)))) if len(groups) >= 2 else 0
        validation_groups = set(groups[:n])
        train = [r for r in other if r[task.group] not in validation_groups]
        validation = [r for r in other if r[task.group] in validation_groups]
        models, norm = fit(task, train, validation, **options)
        metrics = evaluate(task, models, norm, test, out_of_fold=oof)
        folds[d] = {"n_rows": len(test), "metrics": metrics}
    aggregate = {model: {h[0]: _metrics(h in task.binary, *oof[model, h[0]]) for h in heads}
                 for model in task.designs}
    return order, aggregate, folds
