"""Validate #131 source, cost and handover changes without exposing game saves."""
import argparse
import csv
import hashlib
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
parent = runpy.run_path(str(HERE / "verify-selection129.py"))
budget = parent["budget"]
check = budget["check"]
total = parent["total"]
HASHES = {
    "checks": "09ad018460cc7ba13311f423657f816239b0c4e7436b32f1c416dc60731bd69a",
    "delta": "a93a481fba7bc26b330360db1683bb5fb509075927a9fe5013f1fd5c7a8c9010",
    "handover": "fdcbdcab619acbc7af7f31063a617bbc6d37953ba730dbc51c18a364c06c9589",
    "projections": "9d86df1b57acbf7aaaa1d4a7e076380e76dead83aa7a007fb73adc47193c9815",
    "sequence": "a213958da5adc96471ad1a3238b8a7809d8f502e4279a646f94e86b43163b84a",
}


def read(name):
    t = (HERE / ("arrival131-" + name + ".tsv")).read_text(encoding="ascii")
    check(hashlib.sha256(t.encode("ascii")).hexdigest() == HASHES[name], name)
    return list(csv.DictReader(t.splitlines(), delimiter="\t"))


def portfolio(events=None):
    old = parent["portfolio"]()
    read("delta")
    delta = budget["load_table"](HERE / "arrival131-delta.tsv")
    new = old | delta
    check(len(delta) == 1022 and len(new) == 11165, "coverage")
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
    changed = [k for k in eight if old[k].winner != new[k].winner]
    check(len(changed) == 812 and all(k[0] == "r66_2" for k in changed), "one source")
    check(sum(new[k].completed4 - old[k].completed4 for k in eight) == 4340, "rounds")
    check(all(old[k].completed4 <= new[k].completed4 for k in eight), "lost round")
    for width, counts in [(7, (23, 12)), (8, (0, 28))]:
        paired = [(new[k, m, 10], new[k, m, 11]) for k, m, a in new if m.bit_count() == width and a == 10]
        check(all(not (x.stage2_ids & ~y.stage2_ids) for x, y in paired), "lost first visit")
        check((sum(bool(x.stage3_ids & ~y.stage3_ids) for x, y in paired),
               sum(y.winner != 8 and x.winner != y.winner for x, y in paired)) == counts, "paired")
    return new


def cases():
    checked = read("checks")
    windows = read("handover")
    for k, expected in [("checked", 66), ("unaffected", 0), ("off", 0), ("withheld", 8)]:
        a, b = [r for r in checked if r["group"] == k]
        for f in ("inputs", "orders", "input_cmd_rng_sha256"):
            check(a[f] == b[f], (k, f))
        check((a["state_sha256"] != b["state_sha256"]) == (k == "checked"), k)
        check(int(b["changed_trace"]) == expected and
              int(b["changed_choice"]) == int(b["changed_save"]) == int(k == "checked"), k)
    for i in range(1, 5):
        a, b = [r for r in windows if int(r["window"]) == i]
        for k in ("orders", "command_rng_sha256", "directive_targets_sha256", "state_sha256"):
            check((a[k] != b[k]) == (i == 4), (k, i))
    rows = read("projections")
    for group, old, new, positions, local, distant in [
            ("checked", 3236, 3044, 107, 1237, 67), ("withheld", 593, 569, 14, 101, 8)]:
        for arm, count in [("prior", old), ("enhanced", new)]:
            old_arm = int(arm == "prior")
            part = [r for r in rows if r["arm"] == arm and r["group"] == group]
            events = [r for r in part if r["local"] != "-1"]
            aggregate, = [r for r in part if r["local"] == "-1"]
            check(sum(int(r["count"]) for r in events) == count, group)
            check(int(aggregate["affected"]) == positions * old_arm, "positions with a resident")
            residents = [r for r in events if r["on_target"] == "1"]
            check(all(r["eta"] == "1" and r["virtual"] == "0" and
                      r["count"] == r["raised"] == r["trimmed"] for r in residents), "effect")
            check(sum(int(r["count"]) for r in residents) == int(aggregate["count"]), group)
            for region, expected in [("1", local), ("0", distant)]:
                check(sum(int(r["count"]) for r in residents if r["local"] == region) == expected * old_arm,
                      (group, region))
    logs = read("sequence")
    groups = []
    for arm, unit, inflicted, cost, money, replies in [("prior", "1171", 21, 34, 415, 2),
                                                       ("enhanced", "1422", 39, 36, 285, 0)]:
        records = [r for r in logs if r["arm"] == arm]
        own = [r for r in records if r["nation"] == "aus"]
        attack, = [r for r in own if r["command"] == "3"]
        check(attack["unit"] == unit and attack["dst"] == "6806" and attack["opp_id"] == "1" and
              int(attack["other_loss"]) == inflicted and int(attack["self_loss"]) == cost, arm)
        check(sum(int(r["money0"]) - int(r["money1"]) for r in own) == money, arm)
        check(sum(r["nation"] == "hai" for r in records) == replies, arm)
        groups.append([tuple(r[k] for k in ("command", "unit", "src", "dst", "card")) for r in own])
    a, b = groups
    check(a[:8] == b[:8] and a[8] != b[8], "Austrian command switch")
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
