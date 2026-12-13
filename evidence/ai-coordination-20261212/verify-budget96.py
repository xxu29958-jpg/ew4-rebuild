"""Check the paired receipt locally. Reads only TSV files, never starts a game."""
from collections import Counter
import csv
from pathlib import Path

HERE = Path(__file__).resolve().parent


def table(name):
    with (HERE / f"budget96-{name}.tsv").open(encoding="utf8", newline="") as src:
        return list(csv.DictReader(src, delimiter="\t"))


pairs = table("panel")
assert len({r["case"] for r in pairs}) == len(pairs) == 2304
for version in ["before", "after"]:
    def field(row, key):
        return int(row[f"{version}_{key}"])

    for row in pairs:
        assert field(row, "matched_replay") == 1
        assert 0 < field(row, "nodes_G") <= 96 and 0 < field(row, "nodes_GU") <= 96
    print(version, "wins", sum(field(row, "u_won") for row in pairs))
    common = [x for x in pairs if x["after_u_won"] == x["before_u_won"] == "0"]
    print("common losses", len(common), {k: sum(field(x, k) for x in common) for k in
          ("visits_changed", "lost_visit", "stage_loss", "directives_changed", "orders_changed")})
print("changed U wins", sum(x["after_u_won"] != x["before_u_won"] for x in pairs))
for row in table("permutations"):
    assert int(row["max_nodes"]) <= 96
    if row["variant"] == "production":
        assert all(row[k] == "0" for k in ("allocation_or_score", "first_deep_loss", "winner"))
abc = table("abc")
for key in {(r["case"], r["branch"], r["U"]) for r in abc}:
    group = [r for r in abc if (r["case"], r["branch"], r["U"]) == key]
    assert sum(int(r["nodes"]) for r in group) == sum(int(group[0][k]) for k in ("screen", "contender", "final")) <= 96
    assert sum(int(r["winner"]) for r in group) == 1
real = table("real")
locked = table("decisions")
assert {r["source"] for r in locked} == {r["source"] for r in table("frozen-inputs")}
assert {r["source"] for r in real} == {r["source"] + "_" + r["seat"] for r in locked}
assert len(real) == len(locked) == 380
for row in real:
    for version in ("before", "after"):
        assert int(row["nodes_" + version]) <= 96
        assert row["settled_" + version] == ("-1" if row["command_" + version] == "-" else "1")
print("real decisions", len(real), "seats", len({r["seat"] for r in real}))
for label in ["different_plan", "different_orders", "different_command"]:
    print(label, sum(int(x[label]) for x in real))
windows = table("windows")
assert len(windows) == 256
print("window settlements", Counter((r["branch"], r["accepted"]) for r in windows if r["accepted"]))
for row in windows:
    if row["status"] == "5":
        assert row["accepted"] == "1"


assert Counter(r["fixture"] for r in pairs) == {"-": 2286, "A-order": 8, "B-visit": 8, "C-panel": 2}
assert all(int(r["finalists11"]) >= int(r["finalists10"]) for r in pairs)
print("losses with fewer common draws", sum(
    int(r["common_draws11"]) < int(r["common_draws10"]) for r in common))
for version in ["before", "after"]:
    values = sorted(float(r["us_" + version]) / 1000 for r in real)
    print(version, "tree ms P50/P95/max", (values[189] + values[190]) / 2, values[360], values[-1])
