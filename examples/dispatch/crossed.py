"""Score each familiar network as unseen, keeping complete matches separate."""
from pathlib import Path
import argparse
import json
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fit  # noqa: E402
from strategy_lab.calibration import crossed_holdout  # noqa: E402


def results(data):
    parts = fit.prepare(data)
    folds = crossed_holdout(fit.TASK, parts["train"], parts["tune"], parts["held"],
                            domain="network", levels=("canal", "hub", "ridge"))
    fit.require(sum(v["test"]["rows"] for v in folds.values()) == len(parts["held"]),
                "incomplete held-out trips")
    return dict(events_sha256=fit.digest(data), excluded="delta", networks=folds)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", type=Path, default=fit.HERE / "events.tsv")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    report = results(args.events.read_bytes().replace(b"\r\n", b"\n"))
    if args.report:
        fit.output(args.report, json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n")
    for name, v in report["networks"].items():
        print(name, *[v[part]["groups"] for part in ("train", "validation", "test")],
              v["test"]["rows"], v["test"]["heads"]["deadline"]["positives"],
              v.get("scores", {}).get("deadline", {}).get("brier"),
              v.get("scores", {}).get("delay", {}).get("rmse"))


if __name__ == "__main__":
    main()
