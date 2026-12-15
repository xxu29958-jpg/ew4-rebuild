"""One measured HP loss per row. No gameplay, planning feedback, or parameter export."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
from statistics import fmean
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "tools")]
import compare141 as prior  # noqa: E402
from calibrate_combat_model import TASK  # noqa: E402
from combat_calibration_models import DEFAULT_REGIONS, KEY, parse_harvest  # noqa: E402
from strategy_lab import calibration, partial_pooling as pp, statistics as stat  # noqa: E402
from strategy_lab.deployment import binary32  # noqa: E402


def observation(r):
    y = r["friendly_attrition_frac"]
    return pp.Observation(r["seed"], tuple(r[k] for k in KEY), tuple(r["features"]),
                          prior.regime(r) != "other", y if y >= 0 else None)


def paired(rows, before, after, target):
    return stat.paired_group_mse(((r["seed"], tuple(r[k] for k in KEY), r[target], a, z)
                                  for r, a, z in zip(rows, before, after, strict=True) if r[target] >= 0),
                                 bootstrap_seed=240310)


def outcomes(rows, p):
    def rmse(key, survival=False):
        errors = [(r[key] - (1. - y if survival else y)) ** 2
                  for r, y in zip(rows, p, strict=True) if r[key] >= 0]
        return math.sqrt(fmean(errors)) if errors else None

    return dict(loss=rmse("friendly_attrition_frac"), survival=rmse("withdrawal_survival_frac", True))


def evaluate(train, tune, test, reference=None):
    x, v, hold = ([observation(r) for r in part] for part in (train, tune, test))
    fits = pp.fit(x, v)
    loss = {mode: fit.holdout(hold) for mode, fit in fits.items()}
    groups = [sorted(set(r.group for r in part)) for part in (x, v, hold)]
    result = dict(groups=[len(p) for p in groups], rows=list(map(len, (x, v, hold))),
                  eligible=[sum(r.member and r.outcome is not None for r in t) for t in (x, v, hold)])
    result["validation"] = {name: dict(penalty=m.penalty, curve=m.validation) for name, m in fits.items()}
    result["scores"] = {mode: outcomes(test, p) for mode, p in loss.items()}
    if reference is None:
        return result
    control = {name: [r[33] for r in data] for name, data in reference.items()}
    original = {name: [r[39] for r in data] for name, data in reference.items()}
    survival = {k: [1. - y for y in p] for k, p in loss.items()}
    result["whole_loss"] = {mode: paired(test, control["refit"], p, "friendly_attrition_frac")
                            for mode, p in loss.items()}
    result["member_loss"] = {mode: paired([r for r, case in zip(test, hold) if case.member],
                                          [a for a, case in zip(control["refit"], hold) if case.member],
                                          [z for z, case in zip(p, hold) if case.member],
                                          "friendly_attrition_frac") for mode, p in loss.items()}
    result["whole_by_region"] = {}
    for d in DEFAULT_REGIONS:
        ii = [i for i, r in enumerate(test) if r["region_group"] == d]
        result["whole_by_region"][d] = {m: outcomes([test[i] for i in ii], [p[i] for i in ii])
                                         for m, p in loss.items()}

    regimes = {}
    for regime in ("all", "defense", "withdraw", "regroup", "restore_supply"):
        ids = [i for i, r in enumerate(test) if r["withdrawal_survival_frac"] >= 0
               and (regime == "all" or prior.regime(r) == regime)]
        eligible = [test[i] for i in ids]
        stats = {}
        for mode, p in {**survival, "refit_complement": [1. - y for y in control["refit"]]}.items():
            after = [p[i] for i in ids]
            summary = {}
            for label, ref in original.items():
                before = [ref[i] for i in ids]
                score = paired(eligible, before, after, "withdrawal_survival_frac")
                changed = sum(prior.strength(r["own_str_t0"], a) != prior.strength(r["own_str_t0"], binary32(z))
                              for r, a, z in zip(eligible, before, after, strict=True))
                summary[label] = dict(paired=score, changed_projection=changed)
            stats[mode] = summary
        regimes[regime] = stats
    result["survival"] = regimes
    return result


def run(data, parts, prior_results, responses):
    rows = parse_harvest(data)
    before = prior_results["aggregate"]
    prior.require(prior.digest(data) == before["input"], "unexpected source")
    for r in rows:
        prior.validate(r)
    sets = [set(parts[k]) for k in ("train", "val", "test")]
    prior.require(sum(map(len, sets)) == len(set.union(*sets)) and
                  set.union(*sets) == {r["seed"] for r in rows}, "invalid split")
    tr, va, te = [[r for r in rows if r["seed"] in s] for s in sets]
    selected = {i for i, r in enumerate(rows) if r["seed"] in sets[2]}
    compiled = {}
    for name, expected in (("incumbent", "reference"), ("refit", "candidate")):
        payload = responses[name]
        prior.require(prior.digest(payload) == before[expected], "unexpected response identity")
        compiled[name] = prior.response(payload, selected, len(rows))
    prior.require(prior.compare(list(zip(te, compiled["incumbent"], compiled["refit"], strict=True)),
                                prior.HEADS[2]) == before["heads"]["friendly_attrition"],
                  "previous primary cannot be reproduced")
    standard = evaluate(tr, va, te, compiled)
    unseen = {}
    for name, folds in calibration.crossed_splits(TASK, tr, va, te, domain="region_group",
                                                  levels=DEFAULT_REGIONS).items():
        case = evaluate(*folds)
        reported = prior_results["crossed"][name]
        prior.require(case["rows"] == [reported[part]["rows"] for part in ("train", "validation", "test")],
                      "different domain support")
        case["scores"]["empirical_bayes"] = dict(loss=reported["scores"]["friendly_attrition"]["rmse"],
                                                 survival=reported["scores"]["withdrawal_survival"]["rmse"])
        unseen[name] = case
    return dict(source=before["input"], support=Counter(prior.regime(r) for r in te),
                holdout=standard, crossed=unseen)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("input", "parts", "incumbent", "refit", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    result = run(args.input.read_bytes(), json.loads(args.parts.read_bytes()),
                 json.loads((HERE / "error141.json").read_bytes()),
                 dict(incumbent=args.incumbent.read_bytes(), refit=args.refit.read_bytes()))
    encoded = json.dumps(result, sort_keys=True, indent=1, allow_nan=False)
    with args.output.open("x", encoding="utf8", newline="\n") as out:
        out.write(encoded + "\n")
