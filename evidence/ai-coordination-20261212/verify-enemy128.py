"""Recompute #129's debit, attrition and sample counts using the public event projections."""
import argparse
import csv
import hashlib
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
parent = runpy.run_path(str(HERE / "verify-counter127.py"))
budget = parent["budget"]
check = budget["check"]
total = parent["total"]
HASHES = {
    "checks": "68ddd8aa1d670ef02608799f8a55d6b3bb24b971299d0cbf0a54d12794b20bb5",
    "delta": "9d31041ba3ec80feca0270b154a9bb9faebb1c6c265a108b18bab0e08c1b8a67",
    "handover": "b39da14ebfa2d2dce64ba41de7354ea690f06582fd6ba1ae740c89ce9fae76f0",
    "moves": "0605a8a4487c0ab78e7bf512d3a4ece42db7bdbb9cc1cecd42aec76d30ec2b1d",
}


def read(name):
    t = (HERE / ("enemy128-" + name + ".tsv")).read_text(encoding="ascii")
    check(hashlib.sha256(t.encode("ascii")).hexdigest() == HASHES[name], name)
    return list(csv.DictReader(t.splitlines(), delimiter="\t"))


def portfolio(events=None):
    old = parent["portfolio"]()
    read("delta")
    delta = budget["load_table"](HERE / "enemy128-delta.tsv")
    new = old | delta
    check(len(delta) == 998 and len(new) == 11165, "coverage")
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
    return new


def ledger():
    raw = read("moves")
    for arm, expected in (("prior", (388, 95, 35, 388, 163)), ("enhanced", (342, 0, 0, 0, 0))):
        moves = [{k: int(v) for k, v in r.items() if k != "arm"} for r in raw if r["arm"] == arm]
        wrong = excluded = changed = net = 0
        for i, r in enumerate(moves):
            check(i == r["index"] and r["used"] in (0, 1), r)
            dx = r["src"] - r["src_after"]
            check(dx == r["dst_after"] - r["dst"] == r["region"] - r["region_after"] == r["transfer"] > 0, r)
            wrong += r["recorded"] >= 0 and r["recorded"] != r["used"]
            excluded += r["recorded"] == -2
            diff = []
            for key, sign in (("src", -1), ("dst", 1)):
                before = r[key + "_ref"] - r[key]
                after = r[key + "_ref_after"] - r[key + "_after"]
                if arm == "enhanced":
                    check(before == after and r[key + "_ref_after"] == r[key + "_ref"] + dx * sign, r)
                diff.append(max(0, after) - max(0, before))
            changed += any(diff)
            net += sum(diff) != 0
        counts = len(moves), wrong, excluded, changed, net
        check(counts == expected, counts)
        print(arm, "transfers, wrong, excluded, loss changed, net changed", counts)


def cases():
    checked = read("checks")
    windows = read("handover")
    for k in ("source", "control", "unchanged", "off"):
        a, b = [r for r in checked if r["group"] == k]
        check(a["input_cmd_rng_sha256"] == b["input_cmd_rng_sha256"], k)
    for i in range(1, 5):
        a, b = [r for r in windows if int(r["window"]) == i]
        for k in ("orders", "command_rng_sha256", "directive_targets_sha256"):
            check(a[k] == b[k], (k, i))
        check((a["state_sha256"] != b["state_sha256"]) == (i == 1), i)
    for arm in ("prior", "enhanced"):
        rows = [r for r in checked if r["arm"] == arm and r["group"] != "off"]
        print(arm, "inputs, nodes, draws, issued", total(rows, "inputs", "paid", "draws", "orders"))
        runs = [r for r in windows if r["arm"] == arm]
        print(arm, "reviews, orders, nodes, draws, attacks, two-way",
              total(runs, "reviews", "orders", "paid", "draws", "attacks", "two_way_pairs"))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--events", nargs="+", type=Path)
    ledger()
    cases()
    portfolio(p.parse_args().events)
