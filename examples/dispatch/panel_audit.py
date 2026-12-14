"""Inspect immutable Relay records and test hypothetical prior charges. Never starts the solver."""
import argparse
from collections import Counter
from dataclasses import asdict
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from adapter import NETWORKS, Request, decode, inspect, require  # noqa: E402
from strategy_lab import panels, replay  # noqa: E402


def read_match(folder, networks=NETWORKS):
    path = folder / "results.tsv"
    [metadata] = replay.read_tsv(path)
    # These are recorded identities, not an external authentication of the build.
    for k in ("source", "model"):
        v = metadata[k]
        require(len(v) == 64 and all(c in "0123456789abcdef" for c in v), "missing build digest")
    request = Request(metadata["network"], int(metadata["seed"]), int(metadata["first"]),
                      *(tuple(map(int, metadata[k].split(","))) for k in ("left", "right")))
    [row] = decode(path.read_bytes(), [request], metadata)
    suffixes = {}
    inspect(folder, row, suffixes=suffixes, networks=networks)
    return row, suffixes


def thresholds(control):
    """One minimum additional upstream charge to block each observed draw, holding its panel fixed."""
    left = control.available
    model = control.panel
    # Only a fully funded gate makes the preceding common prefix unambiguous.
    require(model.gate >= model.max_charge + model.slack(model.max_charge)[1], "not a guaranteed draw")
    for j, costs in enumerate(control.charges):
        debit = left - model.gate + 1
        shifted = panels.Prefix(model, control.available - debit, control.charges[:j], "gate")
        yield debit, shifted, panels.compare_prefixes(control, shifted)
        left -= sum(costs)


def audit(folders, networks=NETWORKS):
    results, seen = [], set()
    totals = Counter()
    for folder in folders:
        row, suffixes = read_match(folder, networks)
        metadata = {k: row[k] for k in ("source", "model", "network", "seed", "first", "left", "right", "map_key")}
        identity = tuple(metadata.values())
        require(identity not in seen, "duplicate input and build")
        seen.add(identity)
        totals.update(matches=1, decisions=row["steps"], staged=len(suffixes), nodes=row["nodes"])
        for turn, control in suffixes.items():
            cases = []
            for debit, shifted, bound in thresholds(control):
                cases.append(dict(debit=debit, retained=len(shifted.charges), **asdict(bound)))
                totals.update(cuts=1, observed_items=control.panel.width,
                              recoverable=int(bound.recoverable[0] > 0),
                              positive_minimum=int(bound.ideal_gap[0] > 0),
                              forced_extra=int(bound.ideal_gap[0] > bound.observed_gap - bound.recoverable[1]),
                              interval=int(bound.ideal_gap[0] != bound.ideal_gap[1]))
            results.append(dict(**metadata, turn=turn, observed=asdict(control), conditional=cases))
    return dict(totals=dict(totals), suffixes=results)


def match_paths(folders):
    paths = []
    for folder in folders:
        if (folder / "results.tsv").is_file():
            paths.append(folder)
        else:
            sub = sorted(p for p in folder.iterdir() if p.is_dir())
            require(sub, "no match directories")
            paths.extend(sub)
    return paths


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", nargs="+", type=Path, help="match directory or parent of match directories")
    parser.add_argument("--json", action="store_true", help="include every observed suffix and hypothetical debit")
    parser.add_argument("--networks", type=Path, default=NETWORKS)
    args = parser.parse_args()
    data = audit(match_paths(args.folders), args.networks)
    if args.json:
        print(json.dumps(data, allow_nan=False, separators=(",", ":")))
    else:
        print("Recorded decisions and conditional cuts. Cuts are not additional matches or measured outcomes.")
        print(json.dumps(data["totals"], indent=2))


if __name__ == "__main__":
    main()
