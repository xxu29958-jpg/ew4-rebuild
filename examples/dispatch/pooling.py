"""Compare delay sharing on the same trips, split by pre-departure congestion."""
import argparse
import json
import math
from pathlib import Path
from statistics import fmean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fit  # noqa: E402
from strategy_lab import partial_pooling as pp, statistics as stat  # noqa: E402


def trips(rows):
    traffic = fit.FEATURES.index("jam_permille")
    return [pp.Observation(r["seed"], (r["side"], r["job"]), tuple(r["features"]),
                           r["features"][traffic] >= 500, r["delay"]) for r in rows]


def report(data):
    parts = {k: trips(v) for k, v in fit.prepare(data).items()}
    models = pp.fit(parts["train"], parts["tune"])
    result = dict(events_sha256=fit.digest(data),
                  tuning={mode: dict(curve=fit_.validation, choice=fit_.penalty)
                          for mode, fit_ in models.items()})
    for name in ("held", "unseen"):
        rows = parts[name]
        forecasts = {mode: m.holdout(rows) for mode, m in models.items()}
        scores = {}
        for mode, values in forecasts.items():
            def paired(member):
                return stat.paired_group_mse(
                    ((r.group, r.key, r.outcome, a, z)
                     for r, a, z in zip(rows, forecasts["independent"], values, strict=True)
                     if r.member == member), bootstrap_seed=500)

            rmse = math.sqrt(fmean((r.outcome - p)**2 for r, p in zip(rows, values, strict=True)))
            scores[mode] = dict(higher=paired(True), lower=paired(False), all_rmse=rmse)
        result[name] = scores
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    info = report((fit.HERE / "events.tsv").read_bytes().replace(b"\r\n", b"\n"))
    if args.report:
        fit.output(args.report, json.dumps(info, indent=2, sort_keys=True, allow_nan=False) + "\n")
    for split in ("held", "unseen"):
        for method, scores in info[split].items():
            m = scores["higher"]
            print(split, method, "higher", m["rows"], m["groups"], m.get("alternative"), "all", scores["all_rmse"])
