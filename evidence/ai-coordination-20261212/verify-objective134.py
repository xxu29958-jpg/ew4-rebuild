"""Check the projection of threat, charge, search and first settlement for #132."""
from collections import Counter
import csv
import hashlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
DIGESTS = {
    "triggers": "ff6144697a2c5e30f508a528899a8b1e14f561c6515aa823fd5b62ef3dd1b0c1",
    "checks": "2956fad461e84695ce81f8e31467a2b7306ae248e8366e15dc3a18592d89ecac",
    "offers": "3cf68cd7f780d8db0590976b6636c95c83c22fb18e5e4e20f593e62ae04f6847",
}


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def read(part):
    text = (HERE / ("objective134-" + part + ".tsv")).read_text(encoding="ascii")
    check(hashlib.sha256(text.encode()).hexdigest() == DIGESTS[part], part)
    return list(csv.DictReader(text.splitlines(), delimiter="\t"))


def verify():
    cells = {(r["case"], r["arm"]): r for r in read("checks")}
    offers = read("offers")
    check(len(cells) == 16 and len(offers) == 150, "coverage")
    costs = Counter()
    for row in offers:
        key = row["case"], row["arm"]
        costs[key] += int(row["paid"])
        if cells[key]["winner"] == row["candidate"]:
            check(all(row[k] == cells[key][k] for k in ("visits", "horizon", "score")), key)
    for (case, arm), r in cells.items():
        ref = cells[case, "prior"]
        check(all(r[f] == ref[f] for f in ("input", "view", "winner", "command", "state_rng_sha")), case)
        check(sum(int(r[k]) for k in ("screen", "deeper", "final")) == costs[case, arm] == int(r["nodes"]) <= 96,
              (case, arm))
    before = Counter()
    after = Counter()
    for r in read("triggers"):
        case, arm = r["case"], r["arm"]
        same = r["target"] == r["second_target"]
        available = int(r["before"]) < int(r["limit"]) <= 96
        eligible = arm == "prior" or (arm.startswith("objective") and same)
        check(int(r["charged"]) == int(available and (eligible or arm.endswith("_charge"))), "query")
        check(int(r["acted"]) == int(available and eligible), "response")
        check(float(r["primary_p"]) < .35, "primary probability")
        if arm == "prior":
            before[same] += int(r["acted"])
        elif arm == ("objective" if (case, "objective") in cells else "primary"):
            after[same] += int(r["acted"])
    check((before[False], before[True], after[False], after[True]) == (43, 34, 0, 34), "objective")
    v = "cycle2step479"
    check([cells[v, a]["horizon"] for a in ("prior", "primary", "objective")] == ["4", "1", "4"], v)
    check([cells["cycle1step29", a]["other_10498"] for a in ("prior", "primary")] == ["0", "12"],
          "other response")
    print("paid responses on different / same tile", before[False], before[True], "->", after[False], after[True])
    for case, arm in cells:
        if arm != "prior" or (case, "primary") not in cells:
            continue
        selected = "objective" if (case, "objective") in cells else "primary"
        print(case, [(cells[case, a]["nodes"], cells[case, a]["draws"], cells[case, a]["winner"])
                     for a in ("prior", selected + "_charge", selected)])


if __name__ == "__main__":
    verify()
