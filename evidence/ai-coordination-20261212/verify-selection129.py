"""Validate #130 cost and opportunity changes without exposing game saves."""
import argparse
import csv
import hashlib
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
parent = runpy.run_path(str(HERE / "verify-enemy128.py"))
budget = parent["budget"]
check = budget["check"]
total = parent["total"]
HASHES = {
    "checks": "33ade6a81257c3b4b721016708b931aef05433eb0986c135c642ca39980e6fdb",
    "delta": "ef0e20bb215b8c093817e3f9b4a981cc44a11a1157ba50f3c988e5b352a039b8",
    "handover": "73bde0a7bc50943ae374ff07fa386ff91c00872cc9bb3304274f7de3b2b01ffc",
}


def read(name):
    t = (HERE / ("selection129-" + name + ".tsv")).read_text(encoding="ascii")
    check(hashlib.sha256(t.encode("ascii")).hexdigest() == HASHES[name], name)
    return list(csv.DictReader(t.splitlines(), delimiter="\t"))


def portfolio(events=None):
    old = parent["portfolio"]()
    read("delta")
    delta = budget["load_table"](HERE / "selection129-delta.tsv")
    new = old | delta
    check(len(delta) == 996 and len(new) == 11165, "coverage")
    if events:
        with budget["SOURCES"].open(encoding="ascii") as f:
            manifest = {r["case"]: r["sha256"] for r in csv.DictReader(f, delimiter="\t")}
        check(budget["convert"](events, manifest) == new, "source events")
    for n in (0, 7, 8):
        keys = [k for k in new if k[1].bit_count() == n]
        a = [new[k] for k in keys]
        check(all(0 <= r.paid <= 96 and (r.completed4 or n == 7) for r in a), "budget or first panel")
        pairs = [(new[k, m, 10], new[k, m, 11]) for k, m, arm in keys if arm == 10]
        print("width", n, "nodes", sum(r.paid for r in a), "draws", sum(r.completed4 for r in a),
              "vs prior: winners changed", sum(new[k].winner != old[k].winner for k in keys),
              "lost finalist", sum(bool(old[k].stage3_ids & ~new[k].stage3_ids) for k in keys),
              "vs optional: stage 3 lost", sum(bool(x.stage3_ids & ~y.stage3_ids) for x, y in pairs),
              "other switches", sum(y.winner != 8 and x.winner != y.winner for x, y in pairs))
    eight = [k for k in new if k[1].bit_count() == 8]
    slower = [k for k in eight if new[k].completed4 < old[k].completed4]
    faster = [k for k in eight if new[k].completed4 > old[k].completed4]
    check(len(slower) == 15 and len(faster) == 235, "lost or recovered rounds")
    check(all((old[k].final_size, new[k].final_size) == (2, 3) and
              not (old[k].stage3_ids & ~new[k].stage3_ids) for k in slower), "panel expansion")
    check(sum(new[k].winner != old[k].winner for k in slower) == 6, "expanded choice")
    return new


def cases():
    checked = read("checks")
    windows = read("handover")
    for k in ("checked", "unaffected", "off", "withheld"):
        a, b = [r for r in checked if r["group"] == k]
        for f in ("inputs", "orders", "input_cmd_rng_sha256", "state_sha256"):
            check(a[f] == b[f], (k, f))
        check(int(b["changed_trace"]) == int(k == "checked"), k)
    for i in range(1, 5):
        a, b = [r for r in windows if int(r["window"]) == i]
        for k in ("orders", "command_rng_sha256", "directive_targets_sha256"):
            check(a[k] == b[k], (k, i))
        check(a["state_sha256"] == b["state_sha256"], i)
    for arm in ("prior", "enhanced"):
        rows = [r for r in checked if r["arm"] == arm and r["group"] in ("checked", "unaffected")]
        print(arm, "inputs, nodes, draws, issued", total(rows, "inputs", "paid", "draws", "orders"))
        runs = [r for r in windows if r["arm"] == arm]
        print(arm, "reviews, orders, nodes, draws, attacks, two-way",
              total(runs, "reviews", "orders", "paid", "draws", "attacks", "two_way_pairs"))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--events", nargs="+", type=Path)
    cases()
    portfolio(p.parse_args().events)
