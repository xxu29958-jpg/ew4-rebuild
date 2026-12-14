"""Check reported scores and relate them to a specific offline Relay archive."""
import argparse
from collections import Counter, defaultdict
import csv
from hashlib import sha256
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
IDENTITY = "e536d54e6a420dc5180878c67e35ce5a7e73d329b5d03573fb7ff0eab6dc2b1e"


def require(cond):
    if not cond:
        raise ValueError("incorrect shipment evidence")


def digest(path):
    return sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def table(path):
    with path.open(encoding="ascii", newline="") as file:
        return list(csv.DictReader(file, delimiter="\t", strict=True))


def verify(rows, stats):
    require(len(rows) == stats["n"])
    for label, key in (("on_time", "punctual"), ("paid", "paid"), ("tied", "tied")):
        require(stats[label] == sum(int(r[key]) for r in rows))
    for metric, value in stats.items():
        if metric.endswith("_brier"):
            prediction = metric.removesuffix("_brier")
            target = "paid"
            if prediction in ("model", "panel", "exact"):
                prediction += "_p"
                target = "punctual"
            error = math.fsum((float(r[prediction]) - int(r[target]))**2 for r in rows) / len(rows)
            require(abs(value - error) <= 5.01e-9)
        if metric.endswith("_rmse_days"):
            name = metric.removesuffix("_rmse_days") + "_days"
            error = math.sqrt(math.fsum((float(r[name]) - int(r["delay"]))**2 for r in rows) / len(rows))
            require(abs(value - error) <= 5.01e-9)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, help="optionally verify saved traces against the source journals")
    args = parser.parse_args()
    orders = ROOT / "scenarios124-orders.tsv"
    stats = json.loads((ROOT / "scenarios124-report.json").read_bytes())
    bindings = table(ROOT / "scenarios124-records.tsv")
    require(digest(orders) == IDENTITY == stats["ledger"])
    rows = table(orders)
    require(len(rows) == 853 and len({(r["view"], r["van"], r["job"]) for r in rows}) == 661)
    races = defaultdict(list)
    totals = Counter()
    for r in rows:
        totals[r["archive"]] += 1
        races[r["archive"], r["job"]].append(r)
        require(int(r["paid"]) <= int(r["punctual"]) and 0 <= int(r["delay"]) <= 3)
        require((int(r["turn"]) % 2 == 0) == (r["panel_paid"] == r["exact_paid"] == "-"))
        require((r["contest"] == "0") == (r["separate_sites"] == "-"))
        for k in ("panel_p", "panel_paid"):
            if r[k] != "-":
                x = float(r[k]) * 96
                require(x.is_integer() and 0 <= x <= 96)
    for pair in races.values():
        require(1 <= len(pair) <= 2 and sum(int(r["contest"]) for r in pair) == len(pair)-1)
        require(sum(int(r["paid"]) for r in pair) == max(int(r["punctual"]) for r in pair))
        if len(pair) == 2:
            require(pair[0]["side"] != pair[1]["side"] and pair[0]["tied"] == pair[1]["tied"])
            if pair[0]["tied"] == "1":
                require(pair[1]["paid"] == "0")
    require(len(bindings) == len(totals) == 37 and sum(int(x["decisions"]) for x in bindings) == 592)
    require({x["archive"]: int(x["trips"]) for x in bindings} == totals)
    verify(rows, stats["all"])
    for key in ("trained", "second", "contest"):
        verify([r for r in rows if r[key] == "1"], stats[key])
    for model in {r["model"] for r in rows}:
        verify([r for r in rows if r["model"] == model], stats[model])
    disputed = [r for r in rows if r["contest"] == "1"]
    sensitive = [r for r in disputed if abs(float(r["exact_paid"])-float(r["separate_sites"])) > 1e-12]
    require(len(disputed) == 60 and len(sensitive) == stats["contest"]["sensitive"] == 7)
    require(len({(r["view"], r["van"], r["job"]) for r in sensitive}) == 4)
    if args.kit:
        for b in bindings:
            name = b["archive"]
            require(name.isascii() and all(c.isalnum() or c == "-" for c in name))
            directory = args.kit / ("demo" if name == "demo" else "refit/logs/" + name)
            require(all(digest(directory / file) == b[tag] for tag, file in
                        (("journal", "final.relay"), ("receipts", "receipts.tsv"), ("actions", "actions.tsv"))))
            require(digest(args.kit / "scenarios" / (name + ".tsv")) == b["trace"])
        require(digest(args.kit / "scenarios/ledger.tsv") == IDENTITY)
        subprocess.run([sys.executable, "-I", "-S", "-B", ROOT.parents[1] / "examples/dispatch/scenarios.py",
                        "--inspect", args.kit / "scenarios", "--kit", args.kit], check=True, timeout=60,
                       stdout=subprocess.DEVNULL)
    print("37 journals, 853 forecasts, 60 second bids, 7 shared-site differences, 4 distinct.")


if __name__ == "__main__":
    main()
