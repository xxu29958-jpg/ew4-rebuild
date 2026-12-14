"""Use two compiled policies and identical decisions until the first changed commitment."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import sys


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("kit", "default", "refit", "header", "maps", "out"):
        p.add_argument(name, type=Path)
    arg = p.parse_args()
    sys.path.insert(0, str(arg.kit.resolve() / "examples/dispatch"))
    from adapter import Request, decode, identity, inspect, require, normalized_sha
    from strategy_lab import artifacts

    folder = arg.out
    folder.mkdir(exist_ok=False)
    builds = [identity(arg.default), identity(arg.refit, arg.header)]
    for build in builds:
        build["network"] = normalized_sha(arg.maps)
    require(builds[0]["source"] == builds[1]["source"] and builds[0]["model"] != builds[1]["model"],
            "change the model only")
    data = []
    for k, net in enumerate(("loop", "split", "delta")):
        for j in range(6):
            r = Request(net, 62010 + k * 6 + j, j % 2)
            key = net + str(j)
            previous = []
            for i, exe in enumerate((arg.default, arg.refit)):
                path = folder / (key + "-" + str(i))
                raw = subprocess.run([exe.resolve(), "audit", arg.maps, path], check=True, capture_output=True,
                                     input=(r.line() + "\n").encode("ascii")).stdout.replace(b"\r\n", b"\n")
                (path / "results.tsv").write_bytes(raw)
                [row] = decode(raw, [r], builds[i])
                logs, _ = inspect(path, row, networks=arg.maps)
                previous.append((row, logs))
            (a, x), (b, y) = previous
            for name in ("initial", "map_key", "traffic", "demand", "first", "seed", "left", "right"):
                require(a[name] == b[name], "different field " + name)
            count = changed = 0
            for old, new in zip(x["actions"], y["actions"], strict=True):
                for field in ("before", "view", "side", "day", "turn", "traffic", "demand"):
                    require(old[field] == new[field], "diverged before an action")
                count += 1
                changed = int(old["loads"] != new["loads"])
                if changed:
                    require(old["side"] == "0", "changed fixed strategy")
                    break
                require(old["after"] == new["after"], "different rule settlement")
            data.append(dict(network=net, seed=r.seed, first=r.first, paired=count,
                             first_change=count - 1 if changed else -1, view=old["view"],
                             original=old["loads"], refit=new["loads"],
                             prior_nodes=a["nodes"], refit_nodes=b["nodes"],
                             max_nodes=max(a["high"], b["high"]), final_a=a["final"], final_b=b["final"]))
    r = Request("loop", 62010, 0)
    crossed = subprocess.run([arg.refit.resolve(), "audit", arg.maps, folder / "wrong",
                              folder / "loop0-0/turn5.relay"], input=(r.line() + "\n").encode(),
                             capture_output=True)
    require(crossed.returncode != 0, "cross-model journal accepted")
    with (folder / "pairs.tsv").open("x", encoding="utf8", newline="") as f:
        writer = csv.DictWriter(f, data[0].keys(), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(data)
    outcome = dict(pairs=len(data), matching_decisions=sum(r["paired"] for r in data),
                   changed_cases=sum(r["first_change"] >= 0 for r in data), builds=builds,
                   max_nodes=max(r["max_nodes"] for r in data), raw_sha256=artifacts.file_sha256(folder / "pairs.tsv"),
                   wrong_model=crossed.stderr.decode("utf8").strip())
    artifacts.atomic_json(folder / "overview.json", outcome)
    print({k: v for k, v in outcome.items() if k != "builds"})


if __name__ == "__main__":
    main()
