"""Observe or verify ordinary and supplemental tactical evaluations on matched roots."""
from collections import Counter
from pathlib import Path
import argparse
import csv
import runpy

OPEN = """        if (reclaim && !selected_fixture_seed)
            review_vacant_moves(ctx, vis, saved_first, previous.complete_reuses(), pop[0], scratch_s1, diagnostics);"""
OBSERVED = r"""        proof.log('i',pop[0]);
        std::cerr<<"allow\t"<<saved_first<<"\t"<<previous.complete_reuses()<<"\n";
        operator_counter=[](int,std::string_view label,std::int64_t v){
            if(label.starts_with("oep_vacant_"))std::cerr<<label<<"\t"<<v<<"\n";
        };
        if (reclaim && !selected_fixture_seed)
            review_vacant_moves(ctx, vis, saved_first, previous.complete_reuses(), pop[0], scratch_s1, diagnostics);
        operator_counter=nullptr;"""


def instrument(path, output):
    observe = runpy.run_path(str(Path(__file__).with_name("response110.py")))["instrument"]
    src = observe(path.read_text(encoding="utf-8"))
    if src.count(OPEN) != 1:
        raise ValueError("Unrecognized late comparison")
    with output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(src.replace(OPEN, OBSERVED))


def load(path):
    with path.with_suffix(".tsv").open(encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream, delimiter="\t"))
    start, *groups = path.with_suffix(".log").read_text(encoding="utf-8").split("begin\n")
    if start or not rows or len({(r["key"], r["anchor"]) for r in rows}) != len(rows):
        raise ValueError("Expected one group per distinct root")
    for row, group in zip(rows, groups, strict=True):
        events = [line.split("\t") for line in group.splitlines()]
        if events[-2][0] != "w" or events[-1][0] != "end":
            raise ValueError("Missing decision")
        yield row, events


def only(events, tag):
    item, = [row[1:] for row in events if row[0] == tag]
    return item


def compare(before, after):
    counts = Counter()
    for (a, x), (b, y) in zip(load(before), load(after), strict=True):
        key = (a["key"], a["anchor"])

        def require(ok, reason):
            if not ok:
                raise ValueError((key, reason))

        def same(*names):
            return all(a[name] == b[name] for name in names)

        require(same("key", "anchor", "seed", "replay", "reused1", "reusedh"), "different input or credit")
        require(x[:-2] == y[:len(x)-2] and x[-1] == y[-1], "changed ordinary request")
        require(only(x, "w") == only(y, "i"), "lost incumbent")
        first, deep = map(int, only(y, "allow"))

        def total(tag):
            return sum(int(r[1]) for r in y if r[0] == "oep_vacant_" + tag)

        tried, extended, selected = map(total, ("checked", "extended", "selected"))
        require(0 <= selected <= 1 and selected <= extended <= tried <= min(first, deep), "unpaid comparisons")
        require(int(a["reused1"]) == first and int(b["trial1"]) == int(a["trial1"]) + tried, "first stage")
        for name in ("trial2", "trial3"):
            require(0 <= int(b[name]) - int(a[name]) <= extended, name)
            require(int(b[name]) <= sum(z[0] == "d" for z in x), "ordinary extension limit")
        require("0" not in (b["moved"], b["struck"]), "rejected order")
        changed = not same("kind", "source", "dest", "attack")
        if selected:
            require(int(b["rank"]) > int(a["rank"]), "tie or downgrade")
        else:
            require(not changed and only(x, "w") == only(y, "w"), "changed winner without improvement")
        if not changed:
            require(same("end", "rng"), "settlement drift")
        counts.update(roots=1, opportunities=int(tried > 0), checked=tried, extended=extended,
                      improvements=selected, changed=int(changed), lead=int(not same("source")),
                      ordinary=sum(z[0] == "d" for z in x), available=deep,
                      previous=int(a["trial2"]), current=int(b["trial2"]))
    print(dict(counts))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("observe", "compare"))
    parser.add_argument("left", type=Path)
    parser.add_argument("right", type=Path)
    args = parser.parse_args()
    (instrument if args.action == "observe" else compare)(args.left, args.right)
