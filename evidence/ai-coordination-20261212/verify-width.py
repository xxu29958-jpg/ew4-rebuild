"""Offline consistency checks for the archived scheduler comparison."""
import csv
from pathlib import Path


def table(name):
    with Path(__file__).with_name(name + ".tsv").open(encoding="utf-8", newline="") as source:
        return list(csv.DictReader(source, delimiter="\t"))


def verify():
    old, new = table("width-before"), table("width-after")
    assert len(old) == len(new) == len({row["checkpoint"] for row in new}) == 14
    for a, b in zip(old, new):
        for k in ("checkpoint", "checkpoint_sha256", "seat", "ordinary", "rejected", "surge",
                  "clean_mode", "clean_nodes", "clean_winner"):
            assert a[k] == b[k], (a["checkpoint"], k)
        for row in (a, b):
            assert row["diagnostic_cost"] == "0"
            assert row["preparations"] == row["worlds"] == row["rng_equal"] == "1"
            assert all(0 < int(row[k]) <= 96 for k in ("nodes", "clean_nodes", "padded_nodes"))
        assert a["roots_equal"] == "0" and a["padded_mode"].startswith("staged_")
        assert b["roots_equal"] == "1" and b["padded_mode"] == b["clean_mode"] == "ismcts_ucb"
        assert b["clean_nodes"] == b["padded_nodes"] and b["clean_winner"] == b["padded_winner"]
        if b["rejected"] == "0":
            assert (a["mode"], a["nodes"], a["winner"]) == (b["mode"], b["nodes"], b["winner"])
    assert sum(r["padded_winner"] != r["clean_winner"] for r in old) == 2
    natural, = [r for r in new if int(r["rejected"])]
    original = next(r for r in table("pool-national") if r["step"] == "71867")
    assert natural["checkpoint"] == "decision-71867" and natural["checkpoint_sha256"] == original["checkpoint_sha256"]
    assert natural["mode"] == "ismcts_ucb" and natural["surge"] == "1"
    states = {(r["version"], r["checkpoint"]): r["sha256"] for r in table("width-states")}
    for stage in ("first", "handover"):
        assert states["before", stage] == states["after", stage]
    lines = Path(__file__).with_name("width-71867.txt").read_text(encoding="utf-8").splitlines()
    split = lines.index("VERSION after")
    before, after = lines[1:split], lines[split + 1:]
    assert before[0].split()[2] == after[0].split()[2] == original["info_set"]
    for prefix in ("DIR ", "PLAN ", "ACT ", "HANDOVER "):
        left = [line for line in before if line.startswith(prefix)]
        assert left and left == [line for line in after if line.startswith(prefix)]
    print("14 paired pools, 1 naturally rejected root, 2 state hashes and all logged plans/actions agree")


if __name__ == "__main__":
    verify()
