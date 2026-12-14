"""Recompute observed opportunity and resource use, without game assets or private seeds."""
from collections import Counter
import csv
from hashlib import sha256
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from strategy_lab.panels import Bounds, Panel, Prefix, compare_prefixes


def check(ok, why):
    if not ok:
        raise ValueError(why)


def dataset(path):
    check(sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest() ==
          "9c5aeb8c83e23c373405dcb7a34b21c51f43ffcd1498dcc1d9ea079ae8f5774b", "changed archive")
    models = {}
    with (HERE / "portfolio84-inputs.tsv").open(encoding="utf-8") as f:
        cases = {r["case"] for r in csv.DictReader(f, delimiter="\t")}
    with path.open(encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            gate, arm, cap, start, skip, failed, draws, spent = (
                int(r[k]) for k in ("gate", "arm", "limit", "start", "offset", "failed", "draws", "nodes"))
            key = (r["case"], arm, gate)
            check(key not in models and r["case"] in cases, "case identity")
            check(gate in (1, 9, 13) and arm in (10, 11) and cap == {10: 95, 11: 96}[arm], "mode or reservation")
            check(all(re.fullmatch("[a-f0-9]{64}", r[k]) for k in ("stream", "outcome")), "fingerprint")
            order = tuple(r["order"].split(","))
            width = len(order)
            check(2 <= width <= 4 and skip == 1 and r["winner"] in order, "scope")
            contract = Panel(r["case"], r["stream"], order, 96, 64-skip,
                             width+1 if gate == 1 else width*gate, "probe")
            charges = () if r["bills"] == "-" else tuple(tuple(map(int, row.split(",")))
                                                       for row in r["bills"].split("/"))
            log = Prefix(contract, start, charges, r["stop"], failed)
            check(log.balance == cap-spent and spent <= cap and draws == len(charges)+skip, "billing")
            check(log.stop != "failed" or failed and not log.balance, "partial attempt")
            models[key] = log, r["winner"], r["outcome"], spent, draws
    check(len(cases) == 11 and len(models) == 66, "incomplete")
    return models, sorted(cases)


def audit(path):
    models, cases = dataset(path)
    totals = Counter()
    buckets = Counter()
    for case in cases:
        ctrl, side = (models[case, arm, 9][0] for arm in (10, 11))
        check(ctrl.panel.stream == side.panel.stream, "different stream")
        if ctrl.panel.order != side.panel.order:
            buckets["different contenders"] += 1
            try:
                compare_prefixes(ctrl, side)
            except ValueError:
                pass
            else:
                raise ValueError("accepted a changed set")
        else:
            bounds = compare_prefixes(ctrl, side)
            if ctrl.available == side.available:
                check(bounds == Bounds(0, (0, 0), (0, 0)), "balanced control")
                buckets["same opening"] += 1
            else:
                check((ctrl.available, side.available, ctrl.charges, side.failed_spent) ==
                      (35, 31, ((17, 17),), 31), "observed suffix changed")
                check(bounds == Bounds(1, (0, 0), (1, 1)), "gap")
                buckets["paid loss"] += 1
        for arm in (10, 11):
            base, selected, result, _, _ = models[case, arm, 9]
            for gate in (9, 1, 13):
                log, chosen, digest, spent, n = models[case, arm, gate]
                check(log.available == base.available and log.panel.order == base.panel.order
                      and log.panel.stream == base.panel.stream, "premature divergence")
                check(chosen == selected, "choice differs")
                shared = min(len(log.charges), len(base.charges))
                check(log.charges[:shared] == base.charges[:shared], "unmatched costs")
                if gate == 1:
                    check(digest == result and log.charges == base.charges, "low gate result differs")
                totals[gate, "spent"] += spent
                totals[gate, "draws"] += n
                totals[gate, "failures"] += int(log.stop == "failed")
                totals[gate, "partial"] += log.failed_spent
    check(buckets == {"different contenders": 2, "same opening": 8, "paid loss": 1}, "strata")
    for gate, want in ((9, (1984, 39, 5)), (1, (2098, 39, 19)), (13, (1848, 37, 1))):
        observed = tuple(totals[gate, k] for k in ("spent", "draws", "failures"))
        check(observed == want, "totals")
        print("gate", gate, "spent, draws, incomplete", *observed, "incomplete cost", totals[gate, "partial"])
    print("paired controls", dict(buckets))


if __name__ == "__main__":
    audit(HERE / "headroom94.tsv")
