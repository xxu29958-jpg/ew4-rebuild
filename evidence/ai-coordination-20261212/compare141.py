"""Compare the actual float32 responses of two model71 probes on one held natural table."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab import bayesian as b, statistics as stat  # noqa: E402
from combat_calibration_models import BINARY_HEADS, CONTINUOUS_HEADS, KEY, parse_harvest  # noqa: E402

# 27 standardized columns, then the five 3-column heads and combined uncertainty.
HEADS = BINARY_HEADS + CONTINUOUS_HEADS
ROW = struct.Struct("<43f")
RAW = struct.Struct("<26f")
MEAN = {name: 27 + i * 3 for i, (name, _, _) in enumerate(HEADS)}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def regime(row):
    """Only information available when the prediction was made."""
    action = row["action_type"]
    if action == "defend" and row["own_str_t0"] < row["enemy_str_t0"]:
        return "defense"
    if action in {"withdraw", "regroup", "restore_supply"}:
        return action
    return "other"


def validate(r):
    require(r["is_counterfactual"] == 0 and r["horizon"] == 3 and r.get("terminal") == 0
            and r["observed_until"] == r["round"] + 3, "unsupported endpoint or origin")
    loss, survival = r["friendly_attrition_frac"], r["withdrawal_survival_frac"]
    eligible = regime(r) != "other" and loss >= 0
    require((survival >= 0) == eligible, "survival mask differs from decision-time definition")
    if eligible:
        require(abs((loss + survival) - 1.) <= 1.01e-6, "inconsistent HP fractions")


def response(data, selected, size):
    require(len(data) == size * ROW.size, "unexpected prediction length")
    holdout = []
    for i, out in enumerate(ROW.iter_unpack(data)):
        require(all(map(math.isfinite, out)) and out[0] == 1., "invalid design or prediction")
        require(all(0 <= out[j] <= 1 and out[j+1] >= 0 and out[j+2] >= 0
                    for j in MEAN.values()), "invalid head")
        if i in selected:
            holdout.append(out)
    return holdout


def strength(own, probability):
    # Pre-action projection only. The actual planner simulates a later reaction.
    return math.floor(own * max(.2, min(.95, probability)) + .5)


def complement(triples):
    selected = [(r, a, b0) for r, a, b0 in triples if r["withdrawal_survival_frac"] >= 0]
    if not selected:
        return dict(n=0, skipped=True)
    change = 0
    new = []
    old = []
    for r, a, b0 in selected:
        count = r["own_str_t0"]
        change += strength(count, a[39]) != strength(count, b0[39])
        for values, p in ((old, a), (new, b0)):
            values.append((abs(p[33] + p[39] - 1), strength(count, p[39]) != strength(count, 1.-p[33])))

    def stats(values):
        return dict(residual=stat.summary([t[0] for t in values]), above_05=sum(t[0] > .05 for t in values),
                    different_if_complement=sum(t[1] for t in values))

    return dict(n=len(selected), groups=len({r["seed"] for r, _, _ in selected}),
                changed_strength=change, reference=stats(old), candidate=stats(new))


def metrics(y, values, index, binary):
    pred = [v[index] for v in values]
    if binary:
        return b.evaluate_binary_metrics(y, pred)
    sd = [v[index + 2] for v in values]
    result = b.evaluate_continuous_metrics(y, pred, sd)
    result["width90"] = 2. * b.Z_90_TWO_SIDED * result["mean_pred_std"]
    result["boundary"] = sum(v in (0., 1.) for v in pred)
    return result


def compare(triples, head):
    name, key, _ = head
    sel = [(r, a, z) for r, a, z in triples if r[key] >= 0]
    if not sel:
        return dict(n=0, skipped=True)
    rows, old, new = zip(*sel)
    binary = head in BINARY_HEADS
    y = [r[key] for r in rows]
    j = MEAN[name]
    paired = stat.paired_group_mse(((r["seed"], tuple(r[k] for k in KEY), r[key], a[j], z[j])
                                    for r, a, z in sel), bootstrap_seed=240310)
    return dict(n=len(sel), positives=sum(y) if binary else None, paired=paired,
                reference=metrics(y, old, j, binary), candidate=metrics(y, new, j, binary))


def compare_all(triples):
    return {h[0]: compare(triples, h) for h in HEADS}


def report(rows, raw, old, new, parts):
    require(set(parts) == {"train", "val", "test"} and all(parts.values()), "missing partition")
    groups = [g for sub in parts.values() for g in sub]
    require(len(set(groups)) == len(groups) and set(groups) == {r["seed"] for r in rows},
            "incomplete or overlapping groups")
    for r in rows:
        validate(r)
    require(b"".join(RAW.pack(*r["features"]) for r in rows) == raw, "features or order differ")
    held = set(parts["test"])
    selected = {i for i, r in enumerate(rows) if r["seed"] in held}
    test = [r for r in rows if r["seed"] in held]
    triples = list(zip(test, response(old, selected, len(rows)), response(new, selected, len(rows)), strict=True))
    by_region = {d: compare_all([t for t in triples if t[0]["region_group"] == d])
                 for d in sorted({r["region_group"] for r in rows})}
    by_regime = {}
    for domain in ("defense", "withdraw", "regroup", "restore_supply"):
        sub = [t for t in triples if regime(t[0]) == domain]
        by_regime[domain] = dict(survival=compare(sub, HEADS[-1]), complement=complement(sub))
    return dict(features=digest(raw), reference=digest(old), candidate=digest(new),
                groups=len(held), rows=len(test), missions=Counter(r["action_type"] for r in test),
                regimes=by_regime, complement=complement(triples), heads=compare_all(triples),
                regions_known_at_fit=by_region)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("input", "features", "reference", "candidate", "parts", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    files = parser.parse_args()
    data = files.input.read_bytes()
    result = report(parse_harvest(data), files.features.read_bytes(), files.reference.read_bytes(),
                    files.candidate.read_bytes(), json.loads(files.parts.read_bytes()))
    result["input"] = digest(data)
    text = json.dumps(result, indent=2, sort_keys=True, allow_nan=False) + "\n"
    with files.output.open("x", encoding="utf8", newline="\n") as out:
        out.write(text)


if __name__ == "__main__":
    main()
