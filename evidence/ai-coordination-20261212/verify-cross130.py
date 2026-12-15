"""Two versions x two switches. Verify public reductions, optionally against the original observations."""
import argparse
from collections import Counter, defaultdict
import contextlib
import csv
import hashlib
import io
import runpy
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from strategy_lab.competition import Decision, DrawContrast, Entry, compare_versions  # noqa: E402

parent = runpy.run_path(str(HERE / "verify-selection129.py"))
budget, check = parent["budget"], parent["check"]
with budget["SOURCES"].open(encoding="ascii") as f:
    inputs = {r["case"]: r["sha256"] for r in csv.DictReader(f, delimiter="\t")}


def example_c():
    old = runpy.run_path(str(HERE / "verify-competition70.py"))
    cells = defaultdict(list)
    case = "2 2 1 15 160 60 1"
    for r in old["table"]("abc", "ca171d4f8cc836bed1a1d3d0a1a11bb5bbb9ed869980248728ceaf50e21ad06e"):
        if r["case"] == case:
            cells[r["branch"], r["U"]].append(r)
    four = [old["decision"](case, cells[v, a]) for v in ("b57d56a", "production") for a in ("0", "1")]
    c = compare_versions(*four)
    check(c.common_loss and len(c.prior.demoted) == 1 and not c.current.demoted, "C promotion")
    check(c.prior.changed_choice and not c.current.changed_choice and c.draws.deficit == (0, 0), "C choice")
    print("C", [(sum(d.spent), d.finalists, d.shared_draws) for d in four])


def versions():
    v0 = budget["load_table"](HERE / "budget125.tsv")
    with contextlib.redirect_stdout(io.StringIO()):
        v3 = parent["parent"]["portfolio"]()
        v4 = parent["portfolio"]()
    check(v0.keys() == v3.keys() == v4.keys(), "unaligned versions")
    return v0, v3, v4


def commitments(file):
    identities, views = {}, {}
    with file.open(encoding="ascii") as stream:
        for name, info, seat, root, role, content in csv.reader(stream, delimiter="\t"):
            key = name, int(root)
            check(key not in identities and name in inputs and 0 <= key[1] <= 12 and bool(content), key)
            check(views.setdefault(name, (info, seat)) == (info, seat), name)
            identities[key] = role, hashlib.sha256(content.encode("ascii")).hexdigest()
    for name in inputs:
        check(len({identities[name, i][1] for i in range(13)}) == 13, "ambiguous commitment")
    return identities, views


def reduction(files, expected, identities, views):
    seen, ordinary = {}, {}
    for block in budget["groups"](files):
        key, info, prefix, arm = budget["measure"](block)
        n, mask, _ = key
        check(key not in seen and arm == expected[key] and info == views[n], "case or assessment drift")
        check(ordinary.setdefault((n, mask), prefix) == prefix, "ordinary deep trial drift")
        entries = []
        for raw in block[0][13:]:
            i, role, cost, visits, stage, _, _, won = raw.split(",")
            old, content = identities[n, int(i)]
            check(old == role and won in ("0", "1"), "role or selection")
            entries.append(Entry(content, int(stage), int(visits), int(cost), won == "1", role == "U"))
        # Only completed fourth-level samples count. The published fallback
        # draw count describes a DIFFERENT depth when no final round completed.
        seen[key] = Decision((inputs[n], info, mask), 96, tuple(map(int, block[0][8:11])),
                             arm.final_size, arm.completed4, tuple(entries))
    check(expected.keys() == seen.keys(), "missing rows")
    return seen


def classify(a, b, c, d):
    if b.winner == 8 or d.winner == 8:
        return "optional", None
    x = DrawContrast(*(v.completed4 for v in (a, b, c, d)))
    return x.transition, x.new_deficit


def transition(before, after):
    return ("neither", "introduced", "removed", "remains")[2 * int(before) + int(after)]


def matrix(tag, prior, current, full=None):
    out = defaultdict(Counter)
    for n, m, side in sorted(prior):
        if side != 10:
            continue
        group = (tag, n, m.bit_count())
        totals = out[group]
        keys = [(n, m, s) for s in (10, 11)]
        a, b, c, d = [version[k] for version in (prior, current) for k in keys]
        totals["pairs"] += 1
        gap, severity = classify(a, b, c, d)
        totals["no_shared_panel" if gap != "optional" and group[2] == 7 else gap] += 1
        if severity:
            totals[severity] += 1
        if gap != "optional":
            totals["flip_" + transition(a.winner != b.winner, c.winner != d.winner)] += 1
            for suffix, ctrl, treatment in (("old", a, b), ("new", c, d)):
                totals["lost_deep_" + suffix] += bool(ctrl.stage2_ids & ~treatment.stage2_ids)
                totals["lost_late_" + suffix] += bool(ctrl.stage3_ids & ~treatment.stage3_ids)
                totals["failed_final_" + suffix] += group[2] == 8 and not treatment.completed4
                totals["dropped_nodes_" + suffix] += treatment.discarded
                totals["dropped_control_" + suffix] += ctrl.discarded
                for tag2, v in (("control", ctrl), ("treatment", treatment)):
                    totals[tag2 + "_rounds_" + suffix] += v.completed4
                    totals[tag2 + "_billed_" + suffix] += v.paid
        if full:
            r = compare_versions(*(v[k] for v in full for k in keys))
            check(not any(r.changed_pools) and not r.changed_optional and all(r.optional_present), group)
            check(r.matched_loss == (gap != "optional"), group)
            if r.matched_loss:
                check(r.draws.transition == gap and r.draws.new_deficit == severity, group)
                for suffix, t in (("old", r.prior), ("new", r.current)):
                    check(not t.removed and not t.added, group)
                    totals["lost_visits_" + suffix] += bool(t.lost_visits)
                    totals["changed_visits_" + suffix] += bool(t.changed_visits)
    return out

def render(rows):
    keys = sorted(set().union(*(q.keys() for q in rows.values())))
    seq = ["version\tcase\twidth\t" + "\t".join(keys)]
    for idx, values in sorted(rows.items()):
        seq.append("\t".join(map(str, (*idx, *(values.get(k, 0) for k in keys)))))
    return ("\n".join(seq) + "\n").encode("ascii")


def published(name, digest):
    raw = (HERE / f"cross130-{name}.tsv").read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(raw).hexdigest() == digest, name)
    return raw


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--keys", type=Path)
    for label in ("baseline", "prior", "current"):
        args.add_argument("--" + label, type=Path, nargs="+")
    a = args.parse_args()
    archives = [a.baseline, a.prior, a.current]
    if any(archives) != all(archives) or any(archives) != bool(a.keys):
        args.error("full verification needs commitment keys and all three event sets")
    example_c()
    v = versions()
    raw = published("table", "535176eca117ca9edf99eb4df84218902eaabbbca26fbe52246d80a69245d82b")
    keys = published("keys", "5508038ba9df20201d34045cc7ee18073ae99c5eb1a71d74f9053baca2977ad8")
    stored = {}
    for row in csv.DictReader(raw.decode("ascii").splitlines(), delimiter="\t"):
        key = row.pop("version"), row.pop("case"), int(row.pop("width"))
        check(key not in stored, key)
        stored[key] = Counter({k: int(x) for k, x in row.items()})
    full = []
    if a.keys:
        ids, views = commitments(a.keys)
        public = list(csv.DictReader(keys.decode("ascii").splitlines(), delimiter="\t"))
        check(len(ids) == len(public) == 143, "commitment count")
        for item in public:
            n = item["case"]
            check(views[n] == (item["view"], item["seat"]) and
                  ids[n, int(item["root"])] == (item["role"], item["digest"]), "commitment drift")
        full = [reduction(files, expected, ids, views) for files, expected in zip(archives, v, strict=True)]
    rows = {}
    for tag, i, j in (("baseline_to_current", 0, 2), ("prior_to_current", 1, 2)):
        part = matrix(tag, v[i], v[j], (full[i], full[j]) if full else None)
        rows.update(part)
        for width in (7, 8):
            totals = sum((c for k, c in part.items() if k[2] == width), Counter())
            print(tag, width, dict(totals))
    check(rows.keys() == stored.keys(), "input coverage")
    if full:
        check(render(rows) == raw, "full decision matrix")
    else:
        print("Visit counts are published aggregates. Pass all event files to recompute them.")
        for key, values in rows.items():
            expected = Counter({k: n for k, n in stored[key].items() if "_visits_" not in k})
            check(values == expected, key)


if __name__ == "__main__":
    main()
