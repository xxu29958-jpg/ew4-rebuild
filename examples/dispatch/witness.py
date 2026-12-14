"""Replay archived commands and compare one checkpoint decision without resuming play."""
import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from adapter import HERE, NETWORKS, normalized_sha, require, source_sha  # noqa: E402
from panel_audit import match_paths, read_match  # noqa: E402
from strategy_lab import artifacts, replay  # noqa: E402

TABLES = ("actions", "roots", "charges", "panels", "jobs", "receipts", "routes")


def check_journals(folder, row):
    # The executable validates the canonical byte representation, both checksums
    # and every state transition. Bind those same steps to the archived TSV.
    actions = replay.read_tsv(folder / "actions.tsv")
    steps = (folder / "final.relay").read_bytes().decode("ascii").splitlines()[1:-2]
    require(len(steps) == len(actions) == 16, "wrong journal length")
    for a, step in zip(actions, steps):
        command = [a["turn"], a["side"], a["view"], *a["loads"].split(",")]
        outcome = [a[k] for k in ("before", "after", "traffic", "demand", "arrivals")]
        require(step == " ".join(command + outcome), "journal differs from action log")
    require(actions[0]["before"] == str(row["initial"]), "journal start")
    return actions[5]


def witness(folder, row, exe, networks, source, archived):
    require(row["source"] == archived, "unapproved archived source")
    action = check_journals(folder, row)
    request = " ".join(str(row[k]) for k in ("network", "seed", "first", "left", "right"))
    proc = subprocess.run([exe.resolve(), "witness", networks, folder, archived],
                          input=(request + "\n").encode("ascii"), capture_output=True, timeout=30)
    if proc.returncode:
        raise ValueError("checkpoint rejected: " + proc.stderr.decode("utf8", "replace")[:200])
    head, _, data = proc.stdout.replace(b"\r\n", b"\n").partition(b"\n")
    header = head.decode("ascii").split("\t")
    expected = [row["rules"], source, row["model"], archived, str(row["map_key"]), str(row["config"])]
    require(len(header) == 14 and header[:6] == expected, "unexpected source, model, network or configuration")
    require((header[5] == header[6]) == (source == archived), "wrong resume identity")
    require(header[7:] == [str(row[k]) for k in
            ("final", "steps", "receipts", "traffic", "demand", "left_cash", "right_cash")], "terminal state")
    sections = data.split(b"\n\n")
    require(len(sections) == len(TABLES) + 1 and not sections[-1], "partial witness")
    result = Counter(matches=1, commands=row["steps"], nodes=int(action["nodes"]),
                     settlements=row["receipts"], **{action["mode"]: 1})
    for name, body in zip(TABLES, sections[:-1], strict=True):
        columns, *records = (folder / (name + ".tsv")).read_bytes().splitlines()
        relevant = [r for r in records if r.split(b"\t", 1)[0] == b"5"]
        require(body.split(b"\n") == [columns, *relevant], "changed checkpoint table " + name)
        result[name] = len(relevant)
    return result


def verify(folders, programs, networks, archived=None):
    source = source_sha()
    seen, total = set(), Counter()
    for path in folders:
        row, _ = read_match(path)
        key = tuple(row[k] for k in ("source", "model", "map_key", "seed", "first", "left", "right"))
        require(key not in seen, "duplicate match")
        seen.add(key)
        require(row["model"] in programs, "missing executable for recorded model")
        total.update(witness(path, row, programs[row["model"]], networks, source, archived or source))
    require(total["matches"], "no matches")
    return dict(source=source, archive=archived or source, network=normalized_sha(networks),
                programs={k: artifacts.file_sha256(p) for k, p in programs.items()}, totals=dict(total))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folders", nargs="+", type=Path)
    p.add_argument("--exe", type=Path, required=True, help="current solver with the default model")
    p.add_argument("--networks", type=Path, default=NETWORKS)
    p.add_argument("--archive-source", help="explicitly permit this historical source digest for offline checks")
    p.add_argument("--replacement", nargs=2, type=Path, metavar=("HEADER", "EXE"))
    args = p.parse_args()
    programs = {normalized_sha(HERE / "dispatch_model.hpp"): args.exe}
    if args.replacement:
        header, exe = args.replacement
        key = normalized_sha(header)
        require(key not in programs, "duplicate model")
        programs[key] = exe
    result = verify(match_paths(args.folders), programs, args.networks, args.archive_source)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
