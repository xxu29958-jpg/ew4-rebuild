"""Reconcile paired panels, observed commands and continuation receipts for #127."""
import argparse
import csv
import hashlib
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
budget = runpy.run_path(str(HERE / "verify-budget125.py"))
check = budget["check"]


def read(name, sha):
    path = HERE / ("opportunity126" + name + ".tsv")
    text = path.read_text(encoding="ascii")
    check(hashlib.sha256(text.encode("ascii")).hexdigest() == sha, path.name)
    return list(csv.DictReader(text.splitlines(), delimiter="\t"))


def total(rows, column):
    return sum(int(r[column]) for r in rows)


def paired(events):
    read("", "7b4031a0e627e33a5fc8fbeac014dcc44beeb9913ec7319690f2c844eadd423a")
    groups = read("-groups", "4022ad8a548a1f4873ccb4151f3082428c4c70483e869e7286e7aba2b7fde64d")
    old, new = [budget["load_table"](HERE / path) for path in ("budget125.tsv", "opportunity126.tsv")]
    check(old.keys() == new.keys() and len(new) == 11165, "coverage")
    with budget["SOURCES"].open(encoding="ascii") as stream:
        manifest = {r["case"]: r["sha256"] for r in csv.DictReader(stream, delimiter="\t")}
    frozen = budget["render"](old, manifest)
    check(hashlib.sha256(frozen).hexdigest() == budget["DIGEST"], "parent")
    if events:
        check(budget["convert"](events, manifest) == new, "new event trace")
    for tag, raw in (("base", old), ("C", new)):
        for line in (r for r in groups if r["version"] == tag):
            name, width = line["case"], int(line["ordinary"])
            keys = [key for key in raw if key[0] == name and key[1].bit_count() == width]
            rows = [raw[key] for key in keys]
            pairs = [(raw[k, m, 10], raw[k, m, 11]) for k, m, side in keys if m and side == 10]
            common = [(old[k, m, 10], old[k, m, 11], raw[k, m, 10], raw[k, m, 11])
                      for k, m, side in keys if m and side == 10
                      and old[k, m, 11].winner != 8 and raw[k, m, 11].winner != 8]
            observed = dict(
                entries=len(keys), paid=sum(r.paid for r in rows),
                complete=sum(r.completed4 for r in rows),
                compared=sum(r.completed4 * r.final_size for r in rows),
                rejected=sum(r.discarded for r in rows),
                stage2_lost=sum(bool(x.stage2_ids & ~y.stage2_ids) for x, y in pairs),
                stage3_lost=sum(bool(x.stage3_ids & ~y.stage3_ids) for x, y in pairs),
                no_four=sum(width == 8 and not b.completed4 for a, b in pairs),
                shorter=sum(a.completed4 > b.completed4 for a, b in pairs),
                uwin=sum(b.winner == 8 for a, b in pairs),
                other=sum(b.winner != 8 and a.winner != b.winner for a, b in pairs),
                both_lose=len(common),
                gone=sum(a.winner != b.winner and x.winner == y.winner for a, b, x, y in common),
                new=sum(a.winner == b.winner and x.winner != y.winner for a, b, x, y in common),
                remaining=sum(a.winner != b.winner and x.winner != y.winner for a, b, x, y in common),
                got_more=sum(raw[k].completed4 > old[k].completed4 for k in keys),
                got_less=sum(raw[k].completed4 < old[k].completed4 for k in keys),
                lost_after=sum(bool(old[k].stage3_ids & ~raw[k].stage3_ids) for k in keys),
                changed_choice=sum(raw[k].winner != old[k].winner for k in keys))
            check(all(int(line[k]) == x for k, x in observed.items()), (tag, name, width))
    for tag in ("base", "A", "B", "C"):
        subset = [r for r in groups if r["version"] == tag]
        check(len(subset) == 33 and total(subset, "entries") == 11165, "missing groups")
        sample = [r for r in subset if r["ordinary"] == "8"]
        print(tag, "all nodes", total(subset, "paid"), "width 8 draws", total(sample, "complete"),
              "rejected nodes", total(sample, "rejected"), "no fourth", total(sample, "no_four"),
              "other switches", total(sample, "other"))


def results():
    runs = read("-native", "3c716258c93f07bf0612222ca15ac0f144e3131fe63c603b06bb7a43d5f6c10b")
    windows = read("-windows", "0adc5cde146623eeee29cc69731c89c9fc14f2540dec0ff5b2ba3a66f65da538")
    for row in runs:
        for key in ("inputs", "commands", "states", "random"):
            check(row["old_" + key] == row["new_" + key], "natural " + key)
        for p in ("old_", "new_"):
            check(int(row[p + "max"]) <= 96 and int(row[p + "nodes"]) ==
                  sum(int(row[p + x]) for x in ("screen", "deepen", "final")), "stage charges")
    enabled = [r for r in runs if r["group"] != "off"]
    check((total(enabled, "inputs"), total(enabled, "applied")) == (390, 382), "natural coverage")
    for row in windows:
        check(int(row["orders"]) == sum(int(row[k]) for k in ("moves", "cards", "hits")), "orders")
        for key in ("action", "order", "state"):
            check(row["base_" + key + "_sha256"] == row["C_" + key + "_sha256"], key)
        for tag in ("base_", "C_"):
            check(int(row[tag + "paid"]) == sum(int(row[tag + k]) for k in
                  ("screen", "ucb", "deep", "final", "rejected")), "continuation charges")
    check((len(windows), total(windows, "reviews"), total(windows, "orders")) == (6, 179, 1106), "windows")
    print("native", total(enabled, "inputs"), "nodes", total(enabled, "old_nodes"), total(enabled, "new_nodes"),
          "draws", total(enabled, "old_draws"), total(enabled, "new_draws"))
    print("overlapping intervals", len(windows), "orders", total(windows, "orders"),
          "draws", total(windows, "base_draws"), total(windows, "C_draws"),
          "rejected costs", total(windows, "base_rejected"), total(windows, "C_rejected"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", nargs="+", type=Path, help="optional updated observer output")
    paired(parser.parse_args().events)
    results()
