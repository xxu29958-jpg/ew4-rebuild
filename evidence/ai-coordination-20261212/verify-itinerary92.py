"""Check the post-portfolio reference without rewriting the older reference."""
import argparse
from collections import Counter
import hashlib
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
V29 = runpy.run_path(str(HERE / "verify-transfer75.py"))
require = V29["require"]
read = V29["read_tsv"]
ORDERED = "fb8e7ee395b13374a4d41c0dabbbde204735d001e35316742f7008f07228b535"
LEG = "9786605ee28d5838f88c7becd5d9a00efff68cd0f6fbc303a798630d7e0f3aa0"
DIFFER = [28, 59, 122, 124, 186, 220, 249, 251, 280, 282, 328, 353]


def check_positions(items):
    early = read(V29["PAIRS"])
    require([i["input"] for i in early] == [i["input"] for i in items], "input order")
    require([n for n, (a, b) in enumerate(zip(early, items, strict=True))
             if a["prior_sha256"] != b["prior_sha256"]] == DIFFER, "unexplained reference drift")
    require(V29["fingerprint"]([r["new_sha256"] for r in items]) == ORDERED, "post-portfolio pin")


def check_chain(versions):
    old, repaired, current, extracted = map(read, versions)
    keys = [r["input"] for r in read(V29["PAIRS"])]
    for trace in (old, repaired, current, extracted):
        require([r["input"] for r in trace] == keys, "wrong input")
    require([V29["fingerprint"]({k: v for k, v in r.items() if k != "ns"}) for r in old] ==
            [r["prior_sha256"] for r in read(V29["PAIRS"])], "early anchor")
    fields = Counter()
    for a, b in zip(old, repaired, strict=True):
        fields[tuple(k for k in a if k != "ns" and a[k] != b[k])] += 1
    require(fields == Counter({(): 427, ("plans",): 11,
                               ("choice", "plans", "command", "planned", "settled"): 1}),
            "unexplained repair")
    for a, b in zip(versions[1:-1], versions[2:], strict=True):
        check_positions(V29["compare"]([a, b]))
    print("80 to 83: 11 plan digests and 1 submitted decision. 83, 84 and 92 match.")


def routes(paths):
    before, after = (p.read_bytes() for p in paths)
    require(before == after, "ordered routes changed")
    require(hashlib.sha256(before).hexdigest() == LEG, "generated terrain observations")
    lines = iter(before.decode("ascii").splitlines())
    legs = labels = queries = reachable = 0
    for board in range(192):
        for mode in range(3):
            for variant in range(4):
                body, _, targets = next(lines).partition(" D")
                title, *rows = body.split(" | ")
                require(title == f"L {board} {mode} {variant} 0", "leg order")
                vertices = []
                for row in rows:
                    vertex, parent, origin, _left = map(int, row.split())
                    require((0 <= parent < len(vertices) and vertices[parent] == origin) if vertices
                            else (parent, origin, vertex) == (-1, -1, 31), "parent")
                    require(0 <= vertex < 63 and vertex not in vertices, "vertex")
                    vertices.append(vertex)
                dest = list(map(int, targets.split()))
                require(vertices and dest == [v for v in vertices[1:] if v in dest], "stop order")
                legs += 1
                labels += len(vertices)
        for t in range(63):
            for _ in range(4):
                tag, *data = next(lines).split()
                b, target, period, *path = map(int, data)
                require(tag == "P" and b == board and target == (t if board % 2 else 62-t), "plan order")
                require((period == 99 and not path) or (1 <= period <= 4 and path and path[0] == 31),
                        "path observation")
                queries += 1
                reachable += period < 99
    require(next(lines, None) is None, "trailing data")
    require((legs, labels, queries, reachable) == (2304, 47071, 48384, 32850), "route totals")
    print(legs, "legs,", labels, "labels,", queries, "queries,", reachable, "reachable")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--routes", type=Path, nargs=2, metavar=("OLD", "NEW"))
    parser.add_argument("--chain", type=Path, nargs=4, metavar=("M80", "M83", "M84", "M92"))
    args = parser.parse_args()
    table = HERE / "itinerary92-pairs.tsv"
    require(V29["file_sha256"](table) == "63235336af4099b8569dd66d6fa2ba6a490f27612e92ea5ea4484ae41605f6f1",
            "itinerary table")
    require(V29["file_sha256"](V29["PAIRS"]) == "1eb0d8d86257fc9a4c685d2a1965483b9756fb1233c3c226f3a4df302d6db00e",
            "transfer table")
    items = read(table)
    V29["summarize"](items)
    check_positions(items)
    if args.routes:
        routes(args.routes)
    if args.chain:
        check_chain(args.chain)
