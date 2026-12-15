"""Reconstruct the full #128 budget table and check the local handover receipts."""
import argparse
import csv
import hashlib
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
budget = runpy.run_path(str(HERE / "verify-budget125.py"))
check = budget["check"]
HASHES = {
    "actions": "670e545178e9d97f3226c8844948c2029f67b130767ccdf94a1075d447c3576c",
    "checks": "6f334d36bc97951cddbcb1c660930067cc69caef6cba9696b2f0d41099e222a1",
    "cuts": "cfc9df7b2630580f58dccdee23ce61486499c3dbc9de96f779485ef6928e5dbf",
    "delta": "2f8056c5dd0d3b5abbca122df383a5bb6901d835383833a8dc5a2de92f750f57",
    "handover": "e18686500642517dea7fab524565fa8b9abc7f4fd70b77553a05a92a324edd95",
}


def read(name):
    path = HERE / ("counter127-" + name + ".tsv")
    data = path.read_text(encoding="ascii")
    check(hashlib.sha256(data.encode("ascii")).hexdigest() == HASHES[name], name)
    return list(csv.DictReader(data.splitlines(), delimiter="\t"))


def total(rows, *fields):
    return tuple(sum(int(r[f]) for r in rows) for f in fields)


def portfolio(events=None):
    parent = HERE / "opportunity126.tsv"
    check(hashlib.sha256(parent.read_text(encoding="ascii").encode("ascii")).hexdigest() ==
          "7b4031a0e627e33a5fc8fbeac014dcc44beeb9913ec7319690f2c844eadd423a", "parent")
    old = budget["load_table"](parent)
    read("delta")
    delta = budget["load_table"](HERE / "counter127-delta.tsv")
    new = old | delta
    check(len(delta) == 1007 and len(new) == len(old) == 11165, "coverage")
    if events:
        with budget["SOURCES"].open(encoding="ascii") as stream:
            manifest = {r["case"]: r["sha256"] for r in csv.DictReader(stream, delimiter="\t")}
        check(budget["convert"](events, manifest) == new, "event replay")
    for k, r in new.items():
        check(r.paid <= 96 and old[k].winner == r.winner, k)
        check(not (old[k].stage3_ids & ~r.stage3_ids), k)
    for n in (7, 8):
        pairs = [(new[k, m, 10], new[k, m, 11]) for k, m, arm in new if arm == 10 and m.bit_count() == n]
        check(len(pairs) == (132 if n == 7 else 5445), n)
        check(all(not (x.stage2_ids & ~y.stage2_ids) for x, y in pairs), "earlier contender")
        print("ordinary", n, "pairs", len(pairs), "stage 3 lost", sum(bool(x.stage3_ids & ~y.stage3_ids) for x, y in pairs),
              "other switches", sum(y.winner != 8 and x.winner != y.winner for x, y in pairs))
        if n == 8:
            check(all(x.completed4 and y.completed4 for x, y in pairs), "fallback")
            print("nodes", sum(x.paid + y.paid for x, y in pairs), "draws",
                  sum(x.completed4 + y.completed4 for x, y in pairs))
    return new


def results():
    runs = read("checks")
    for group in ("quiet", "eligible", "inactive", "empty", "off"):
        a, b = (r for r in runs if r["group"] == group)
        check(a["arm"] == "prior" and b["arm"] == "checked", group)
        check(a["input_cmd_rng_sha256"] == b["input_cmd_rng_sha256"], group)
        check((a["state_sha256"] != b["state_sha256"]) == (group == "empty"), group)
    for arm in ("prior", "checked"):
        group = [r for r in runs if r["arm"] == arm and r["group"] != "off"]
        check(total(group, "inputs", "old_queries", "old_eligible", "old_empty_paid", "old_empty_cut", "commands") ==
              (390, 568, 23, 540, 5, 382), arm)
        print(arm, "nodes, draws, winners, saves changed", total(group, "paid", "draws", "winners_changed", "saves_changed"))
    cuts = read("cuts")
    for step in ("t290", "t319"):
        group = [r for r in cuts if r["step"] == step]
        check(len(group) == 4 and all(r["legal"] == r["ok"] == "1" and r["total"] == "96" for r in group), step)
        for f in ("input_sha256", "rng_sha256"):
            check(len({r[f] for r in group}) == 1, f)
        for f in ("winner", "command", "settled_sha256"):
            check(len({r[f] for r in group}) == (2 if step == "t290" else 1), f)
    handovers = read("handover")
    actions = read("actions")
    for arm in ("base", "screened"):
        rows = [r for r in handovers if r["arm"] == arm]
        print(arm, "reviews, commands, nodes, draws, attacks, two-way pairs",
              total(rows, "reviews", "commands", "paid", "draws", "attacks", "two_way_pairs"))
        for country in ("sia", "vnm", "bur"):
            shots = [r for r in actions if r["arm"] == arm and r["country"] == country and r["command"] == "3"]
            print(country, len(shots), "attacker and defender losses", total(shots, "self_loss", "other_loss"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--events", nargs="+", type=Path, help="optional full updated budget observer output")
    portfolio(parser.parse_args().events)
    results()
