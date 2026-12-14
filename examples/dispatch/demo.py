"""Run and inspect one local Relay match, or recheck a published report without simulation."""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from adapter import ROOT, NETWORKS, Request, decode, identity, inspect, require, run
from strategy_lab import artifacts, replay
from verify_archive import saved

RECORDS = ROOT / "evidence/ai-coordination-20261212"
FIELDS = ("actions", "roots", "jobs", "receipts", "routes", "charges", "panels")
OUTPUTS = [s + ".tsv" for s in FIELDS] + ["results.tsv", "turn5.relay", "final.relay", "review.html"]


def geography(network):
    for block in NETWORKS.read_text(encoding="utf8").strip().split("\n\n"):
        first, top, bottom, *rows = block.splitlines()
        _, name, lhs, rhs, count = first.split()
        if name == network:
            numbers = list(map(int, (top + " " + bottom).split()))
            points = list(zip(numbers[::2], numbers[1::2]))
            links = [list(map(int, row.split())) for row in rows]
            require(len(points) == 10 and len(links) == int(count), "geography")
            return dict(points=points, links=links, depots=[int(lhs), int(rhs)])
    raise ValueError("unknown network")


def details(folder, row):
    logs, _ = inspect(folder, row)
    logs["panels"] = replay.read_tsv(folder / "panels.tsv")
    geom = geography(row["network"])
    for stream in logs.values():
        require(all(0 <= int(x["turn"]) < len(logs["actions"]) for x in stream), "wrong turn")
    points = defaultdict(list)
    for r in logs["routes"]:
        key = tuple(int(r[k]) for k in ("turn", "side", "van", "job"))
        xy = tuple(float(r[k]) for k in ("x", "y"))
        require(int(r["index"]) == len(points[key]) and all(math.isfinite(v) for v in xy), "route samples")
        points[key].append(xy)
    trips = {(int(r["side"]), int(r["job"])): r for r in logs["receipts"]}
    require(len(trips) == len(logs["receipts"]) == row["receipts"], "duplicate receipt")
    for i, action in enumerate(logs["actions"]):
        candidates = [r for r in logs["roots"] if int(r["turn"]) == i]
        require([int(r["offer"]) for r in candidates] == list(range(len(candidates))), "candidate order")
        winner = int(action["winner"])
        require(0 <= winner < len(candidates) and candidates[winner]["won"] == "1", "winner")
        used = 0
        for van, job in enumerate(map(int, action["loads"].split(","))):
            if job < 0:
                continue
            side = int(action["side"])
            r = trips.pop((side, job))
            require(int(r["van"]) == van and r["start"] == action["day"] and int(r["turn"]) >= i, "trip")
            travel = points.pop((i, side, van, job))
            require(travel[0] == geom["points"][int(r["from"])] and
                    travel[-1] == geom["points"][int(r["to"])], "wrong route")
            require((int(r["day"]) > int(r["due"])) == (r["outcome"] == "1"), "arrival class")
            require(r["outcome"] in ("0", "1", "2") and (r["outcome"] == "0") == (int(r["revenue"]) > 0),
                    "wrong outcome")
            require(int(r["cost"]) >= 0, "negative cost")
            used += int(r["cost"])
        require(used == int(action["bill"]), "invoice differs")
    require(not trips and not points, "unmatched delivery")
    for k, team in enumerate(("left", "right")):
        entries = [r for r in logs["receipts"] if int(r["side"]) == k]
        require(sum(int(r["cost"]) for r in entries) == row[team + "_cost"], "team cost")
        require(sum(int(r["revenue"]) for r in entries) == row[team + "_revenue"], "team income")
        for value, key in enumerate(("served", "late", "beaten")):
            require(sum(int(r["outcome"]) == value for r in entries) == row[team + "_" + key], "team result")
    return geom, logs


def render(folder, request, build, profiles):
    [summary] = decode((folder / "results.tsv").read_bytes(), [request], build)
    geom, logs = details(folder, summary)
    # Keep large identifiers exact in browsers. Use no external scripts, fonts or network calls.
    summary = {k: str(v) if type(v) is int and v >= 2**53 else v for k, v in summary.items()}
    archive = json.loads(saved(RECORDS, "results.json"))
    selected = json.loads(saved(RECORDS, "selection.json"))
    require(archive["selection_sha256"] == selected["selection_sha256"], "wrong study")
    original = selected["plan"]["build"]
    fit = json.loads(saved(RECORDS, "fit.json"))
    data = dict(summary=summary, profiles=profiles, network=geom,
                logs={k: logs[k] for k in FIELDS if k != "charges"},
                matrix=archive["league"]["mean_payoff"], checks=archive["comparisons"], totals=archive["totals"],
                groups=archive["groups"], matches=archive["matches"],
                same=all(build[k] == original[k] for k in ("network", "model", "source", "rules", "budget")),
                metrics=fit["metrics"], splits=fit["splits"])
    template = (HERE / "review.html.in").read_text(encoding="utf8")
    literal = json.dumps(data, allow_nan=False, separators=(",", ":"), ensure_ascii=True).replace("<", "\\u003c")
    require(template.count("@RELAY_DATA@") == 1, "invalid viewer")
    return template.replace("@RELAY_DATA@", literal).encode("utf8")


def digest(folder):
    return {name: artifacts.file_sha256(folder / name) for name in OUTPUTS}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--exe", type=Path)
    mode.add_argument("--check", action="store_true")
    policies = json.loads(saved(RECORDS, "results.json"))["policies"]
    p.add_argument("--network", default="canal", choices=("canal", "ridge", "hub", "delta"))
    p.add_argument("--seed", type=int, default=4215)
    p.add_argument("--first", type=int, choices=(0, 1), default=0)
    p.add_argument("--left", choices=policies, default="trained")
    p.add_argument("--right", choices=policies, default="fixed")
    args = p.parse_args()
    folder = args.folder
    manifest = folder / "manifest.json"
    if args.check:
        doc = json.loads(manifest.read_bytes())
        require(digest(folder) == doc["sha256"], "changed audit files")
        config, build = doc["config"], doc["build"]
    else:
        config = [args.network, args.seed, args.first, args.left, args.right]
        build = identity(args.exe)
    network, seed, first, left, right = config
    request = Request(network, seed, first, tuple(policies[left]), tuple(policies[right]))
    if not args.check:
        raw = run(args.exe, [request], audit=folder)
        (folder / "results.tsv").write_bytes(raw)
    html = render(folder, request, build, [left, right])
    page = folder / "review.html"
    if args.check:
        require(page.read_bytes() == html, "report differs")
        print("audit verified without simulation")
    else:
        page.write_bytes(html)
        artifacts.atomic_json(manifest, dict(config=config, build=build, sha256=digest(folder)))
    print(page)


if __name__ == "__main__":
    main()
