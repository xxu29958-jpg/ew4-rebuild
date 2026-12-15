"""Compare regional offers on paired archived observations, with a fixed limit of 96.

Use --save to collect traces once, or --read for offline analysis. A comparison
never lets either planner issue a command or advance the archived match.
"""
import argparse
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "tools")]
from strategy_lab.competition import Decision, Entry, compare_versions  # noqa: E402
from strategy_lab.visits import Visit, compare_visits, ledger  # noqa: E402
from priority import jobs, normalized, paired_archives, recorded, require  # noqa: E402


def histories(kit):
    archives = iter(paired_archives(kit))
    next(archives)  # Unpaired example.
    for a in archives:
        b = next(archives)
        same = []
        for turn, (x, y) in enumerate(zip(a[2], b[2], strict=True)):
            if (all(x[f] == y[f] for f in ("turn", "side", "before", "view"))
                    and (turn == 0 or all(a[2][turn - 1][k] == b[2][turn - 1][k] for k in ("traffic", "demand")))):
                same.append(turn)
        require(0 in same, "divergent initial state")
        yield a, b, same


def capture(entry, turns, exe, visits=False):
    _, _, _, request, _, maps = entry
    mask = sum(1 << t for t in turns)
    p = subprocess.run([exe.resolve(), maps.name, "--visits" if visits else "--competition", str(mask)], cwd=maps.parent,
                       input=request, capture_output=True, timeout=30)
    require(not p.returncode and not p.stderr, p.stderr.decode("utf8", "replace")[:200] or "native audit failed")
    return p.stdout.replace(b"\r\n", b"\n")


def decision(lines, case, turn, action, arm):
    tag, tick, side, view, extra, first, mid, last, finalists, draws, mode, total, count = next(lines).split("\t")
    require((tag, tick, side, view, extra) == ("D", str(turn), action["side"], action["view"], str(arm)),
            "unmatched observation")
    require(0 < int(count) <= 96, "portfolio size")
    entries = []
    for _ in range(int(count)):
        kind, loads, stage, visits, cost, won, optional = next(lines).split("\t")
        require(kind == "C" and won in ("0", "1") and optional in ("0", "1"), "malformed offer")
        entries.append(Entry(jobs(loads), int(stage), int(visits), int(cost), won == "1", optional == "1"))
    d = Decision(case, 96, (int(first), int(mid), int(last)), int(finalists), int(draws), tuple(entries))
    require(sum(d.spent) == int(total) and sum(e.optional for e in entries) <= arm, "unbalanced offer ledger")
    require(mode in ("staged_shared_panel_ply4", "ismcts_ucb", "single_or_non_ismcts")
            and (mode == "staged_shared_panel_ply4") == bool(d.shared_draws), "unresolved comparison")
    if arm:
        require((first, mid, last, finalists, draws, mode, total) ==
                tuple(action[f] for f in ("screen", "contender", "final", "finalists", "draws", "mode", "nodes"))
                and int(action["extra_offered"]) == sum(e.optional for e in entries)
                and d.winner.optional == bool(int(action["extra_won"]))
                and d.winner.key == jobs(action["loads"]), "enabled arm differs from history")
    return d


def read_paths(lines, d):
    marker, size = next(lines).split("\t")
    require(marker == "V" and 0 < int(size) <= d.budget, "missing tree visits")
    paths = []
    for _ in range(int(size)):
        kind, loads, *cells = next(lines).split("\t")
        require(kind == "T" and len(cells) == 17 and
                all(str(int(c)) == c for c in cells), "invalid visit record")
        draw, before, limit, after, value, valid, depth, cut, *tail = map(int, cells)
        require(valid in (0, 1) and cut in (0, 1), "invalid visit flags")
        paths.append(Visit(jobs(loads), draw, before, limit, after, value, bool(valid), depth, bool(cut),
                           tuple(tail[:3]), tuple(tail[3:6]), tuple(tail[6:])))
    ledger(d, paths)
    return paths


def _decode(entry, turns, data, paths):
    _, meta, history, request, _, _ = entry
    stream = iter(data.decode("ascii").splitlines())
    recorded(request, next(stream), meta, history)
    source = next(stream)
    require(len(source) == 64 and all(ch in "0123456789abcdef" for ch in source), "unidentified audit solver")
    records = {}
    for t in turns:
        a = history[t]
        # Only the fitted model and the independent proposal switch vary.
        case = (meta["network"], meta["source"], meta["map_key"], meta["initial"], meta["seed"], meta["first"],
                meta["left"], meta["right"], source, t, a["side"], a["before"], a["view"],
                None if not t else (history[t - 1]["traffic"], history[t - 1]["demand"]))
        pair = []
        for arm in (0, 1):
            d = decision(stream, case, t, a, arm)
            if paths is not None:
                paths[t, arm] = read_paths(stream, d)
            pair.append(d)
        records[t] = tuple(pair)
    require(next(stream, None) is None, "extra trace")
    return source, records


def decode(entry, turns, data, paths=None):
    try:
        return _decode(entry, turns, data, paths)
    except StopIteration as exc:
        raise ValueError("truncated trace") from exc


def audit(kit, *, read=None, save=None, executables=(), visits=False):
    if read:
        require(not save and not executables, "choose online or offline")
    else:
        require(len(executables) == 2, "supply both audit executables")
    totals, outputs, programs, pairs = Counter(), {}, set(), set()
    for a, b, turns in histories(kit):
        pairs.add((a[1]["model"], b[1]["model"]))
        totals.update(dict(pairs=1, comparable=len(turns), diverged=len(a[2]) - len(turns)))
        if visits:
            turns = [t for t in turns if a[2][t]["mode"] == b[2][t]["mode"] == "ismcts_ucb"]
            totals["tree_observations"] += len(turns)
            if not turns:
                continue
        inputs, records = [], []
        for entry in (a, b):
            name = entry[0].name + ".tsv"
            data = normalized(read / name) if read else capture(entry, turns, executables[int(entry[4])], visits)
            paths = {} if visits else None
            source, frame = decode(entry, turns, data, paths)
            records.append(paths)
            programs.add(source)
            inputs.append(frame)
            outputs[name] = data
        for t in turns:
            four = inputs[0][t] + inputs[1][t]
            result = compare_versions(*four)
            totals["nodes"] += sum(sum(d.spent) for d in four)
            if not any(result.optional_present):
                totals["absent"] += 1
            elif result.changed_optional:
                totals["other_or_missing_offer"] += 1
            elif not result.common_loss:
                totals["optional_won"] += 1
            else:
                totals["common_loss"] += 1
                if not result.matched_loss:
                    totals["pool_changed"] += 1
                    continue
                totals["matched_loss"] += 1
                for name, arm in (("prior", result.prior), ("current", result.current)):
                    totals[name + "_excluded"] += bool(arm.removed)
                    totals[name + "_demoted"] += bool(arm.demoted)
                    totals[name + "_visits"] += bool(arm.lost_visits)
                    totals[name + "_choice"] += arm.changed_choice
                if visits:
                    for label, (x, y), paths in zip(("prior", "current"), (four[:2], four[2:]), records):
                        details = compare_visits(x, paths[t, 0], y, paths[t, 1])
                        totals.update({label + "_" + k: v for k, v in details.items()})
                if all(d.shared_draws for d in four):
                    totals["draws_" + result.draws.transition] += 1
                    if result.draws.new_deficit:
                        totals[result.draws.new_deficit] += 1
                else:
                    totals["no_common_panel"] += 1
    require(len(programs) == len(pairs) == 1, "mixed solvers or model identities")
    report = dict(totals=totals, source=programs.pop(), models=list(pairs.pop()),
                  files={k: sha256(data).hexdigest() for k, data in outputs.items()})
    if save:
        save.mkdir(parents=True, exist_ok=False)
        for name, data in outputs.items():
            (save / name).write_bytes(data)
        (save / "summary.json").write_text(json.dumps(report, sort_keys=True, indent=2) + "\n", encoding="ascii")
    if read:
        require(json.loads((read / "summary.json").read_text(encoding="ascii")) == report, "audit digest")
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kit", type=Path)
    p.add_argument("--read", type=Path)
    p.add_argument("--save", type=Path)
    p.add_argument("--visits", action="store_true", help="only compare matched tree decisions, with per-draw paths")
    p.add_argument("--executables", nargs=2, type=Path, default=())
    args = p.parse_args()
    report = audit(args.kit, read=args.read, save=args.save, executables=args.executables, visits=args.visits)
    print(json.dumps(report["totals"], sort_keys=True))


if __name__ == "__main__":
    main()
