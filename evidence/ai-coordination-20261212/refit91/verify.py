"""Check the replacement predictor and the first divergence in each pair without launching a game."""
import argparse
import csv
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kit", type=Path)
    parser.add_argument("--logs", type=Path, help="Optional complete logs from the two-build probe")
    parser.add_argument("--predictor", type=Path, help="Also compare the replacement C++ predictor")
    args = parser.parse_args()
    sys.path.insert(0, str(args.kit.resolve() / "examples/dispatch"))
    from adapter import Request, decode, inspect, require, normalized_sha
    from verify_archive import Comparison
    import fit
    require(normalized_sha(HERE / "overview.json") ==
            "fa8a30128f436a4eb665636bed71ba796cb20079303119ee5111380ecbfbe9eb", "changed overview")
    require(normalized_sha(HERE / "result.json") ==
            "1fd790a1ae1a078163db7279a4b7d7e23d33aa59edf3ce94d161ea9834f3cf53", "changed results")
    result = json.loads((HERE / "result.json").read_bytes())
    record = json.loads((HERE / "overview.json").read_bytes())
    default, changed = record["builds"]
    require(default["source"] == changed["source"] and default["model"] != changed["model"], "model identity")
    require(changed["network"] == normalized_sha(HERE / "maps.txt"), "wrong maps")
    require(changed["model"] == normalized_sha(HERE / "new.hpp") == result["header_sha256"], "wrong header")
    require(record["raw_sha256"] == normalized_sha(HERE / "pairs.tsv"), "changed probe")
    events = (HERE / "events.tsv").read_bytes().replace(b"\r\n", b"\n")
    emitted, metrics = fit.results(events, args.predictor)
    require(emitted == (HERE / "new.hpp").read_text(encoding="utf8"), "different replacement")
    if args.predictor:
        print("predictor", metrics.pop("parity"))
    result.pop("parity")
    Comparison(False).check(result, json.loads(json.dumps(metrics)), "fit")
    with (HERE / "pairs.tsv").open(encoding="utf8") as f:
        cases = list(csv.DictReader(f, delimiter="\t"))
    seeds = {s for x in result["splits"].values() for s in x["seeds"]}
    require(len(cases) == len({r["seed"] for r in cases}) == record["pairs"], "pair count")
    require(not seeds.intersection(int(r["seed"]) for r in cases), "probe leaked into fit")
    require(sum(int(r["paired"]) for r in cases) == record["matching_decisions"], "opportunities")
    require(sum(r["original"] != r["refit"] for r in cases) == record["changed_cases"], "changes")
    require(max(int(r["max_nodes"]) for r in cases) == record["max_nodes"] <= 96, "budget")
    print("retrained from 886 receipts, paired table verified")
    if not args.logs:
        print("full traces not supplied")
        return
    for k, case in enumerate(cases):
        pair = []
        req = Request(case["network"], int(case["seed"]), int(case["first"]))
        for i, key in enumerate(("a", "b")):
            folder = args.logs / (req.network + str(k % 6) + "-" + str(i))
            raw = (folder / "results.tsv").read_bytes()
            [row] = decode(raw, [req], record["builds"][i])
            logs, _ = inspect(folder, row, networks=HERE / "maps.txt")
            require(str(row["final"]) == case["final_" + key], "end state")
            require(row["nodes"] == int(case[("prior_nodes", "refit_nodes")[i]]), "total cost")
            pair.append((row, logs["actions"]))
        (a, one), (b, two) = pair
        require(all(a[s] == b[s] for s in ("initial", "traffic", "demand", "map_key")), "pair inputs")
        require(max(a["high"], b["high"]) == int(case["max_nodes"]), "pair budget")
        changes = -1
        for n, (x, y) in enumerate(zip(one, two, strict=True)):
            require(all(x[s] == y[s] for s in ("before", "view", "side", "turn", "traffic", "demand")), "turn")
            if x["loads"] != y["loads"]:
                require(x["side"] == "0", "fixed policy changed")
                changes = n
                break
            require(x["after"] == y["after"], "transition")
        require((n+1, changes, x["view"], x["loads"], y["loads"]) ==
                (int(case["paired"]), int(case["first_change"]), case["view"], case["original"], case["refit"]),
                "different first divergence")
    print("36 complete traces, 141 same-input decisions, 13 first divergences verified")


if __name__ == "__main__":
    main()
