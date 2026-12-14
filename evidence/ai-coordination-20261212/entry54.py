"""Join the ten already identified f07076c arrivals to recorded replies.
No game process, no generated commands. Python >=3.10.
Usage: python -I -B entry54.py ORIGINAL_RUN NEW_OUTPUT_DIR
"""
from pathlib import Path
from collections import defaultdict
from hashlib import sha256
import sys
import csv
import json

HERE = Path(__file__).resolve().parent


def read(folder, name):
    with (folder / (name + ".tsv")).open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def digest(path):
    h = sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def line(r, cols):
    return tuple(r[key] for key in cols.split())


def emit(path, name, data):
    with (path / ("entry54-" + name + ".tsv")).open("x", encoding="utf-8", newline="") as stream:
        w = csv.DictWriter(stream, fieldnames=list(data[0]), delimiter="\t", lineterminator="\n")
        w.writeheader()
        w.writerows(data)


def collect(base, evidence, target):
    meta = json.loads((evidence / "soak42-run.json").read_text(encoding="utf8"))
    assert meta["frozen"] and meta["build"] == "f07076c2e17533f6a07ade9bb2e25f4a4df0e9ec"
    assert digest(base / "timeline.jsonl") == meta["timeline_sha256"]
    assert digest(base / "report" / "summary.json") == meta["summary_sha256"]
    ends = {r["game"]: r for r in read(evidence, "soak42-audit")}
    by_game = defaultdict(list)
    for case in read(evidence, "soak42-entries"):
        by_game[case["game"]].append(case)
    assert len(by_game) == 9 and sum(map(len, by_game.values())) == 10

    files, turns, battles, flips, moves = [], [], [], [], []
    for game, cases in by_game.items():
        assert game in ends and Path(game).name == game
        src = base / game
        for f in ("exchanges", "guarded-entries", "cities", "commands", "country-turns"):
            path = src / (f + ".tsv")
            files.append(dict(game=game, file=path.name, size=path.stat().st_size, sha256=digest(path)))
        anchors = list(read(src, "country-turns"))
        ownership = list(read(src, "cities"))
        queue = list(read(src, "guarded-entries"))
        assert len(queue) == 2 * len(cases)
        windows = []
        for case in cases:
            seat, city, landing, front, reserve = line(case, "seat city landing vanguard reserve")
            n, settled = int(case["round"]), int(case["settled"])
            key = game[:5] + "-r" + str(n)
            assert int(ends[game]["played"]) >= n + 6
            assert case["phase"] == "applied" and case["arrived"] == "True"
            assert reserve == case["unit"] != front and int(case["submitted"]) + 1 == settled
            for phase, time in (("submitted", settled-1), ("applied", settled)):
                event, = [r for r in queue if int(r["step"]) == time]
                cols = "round seat sector city source landing role vanguard reserve unit"
                assert event["phase"] == phase and line(event, cols) == line(case, cols)
            t = [r for r in anchors if r["country"] == seat and n <= int(r["round"]) <= n+6]
            assert [int(r["round"]) for r in t] == list(range(n, n+7))
            assert all(r["campaign_seed"] == game.split("-")[-1] for r in t)
            for j in range(7):
                turns.append(dict(key=key, delta=j, round=n+j, seat=seat, first_step=t[j]["first_step"],
                                  next_step=t[j]["next_step"]))
            lo, hi = int(t[0]["first_step"]), int(t[6]["first_step"])
            assert lo < settled <= int(t[0]["next_step"]) < hi
            xc = [r for r in ownership if r["tile"] == city and int(r["round"]) >= n]
            # A snapshot correction (step 0) does not have reliable intra-round order.
            assert all(int(r["step"]) > 0 for r in xc)
            assert lo < int(xc[0]["step"]) <= settled and xc[0]["new_seat"] == seat
            flips.extend(dict(key=key, **r) for r in xc)
            windows.append((key, lo, hi, {city, landing}, {front, reserve}))

        for r in read(src, "exchanges"):
            step = int(r["step"])
            if step > max(w[2] for w in windows):
                break
            for key, lo, hi, cells, people in windows:
                if lo < step <= hi and (cells.intersection(line(r, "source target")) or people.intersection(line(r, "actor victim"))):
                    assert r["applied"] == "1"
                    battles.append(dict(key=key, **r))
        cols = "step round seat kind source target card delegated sector unit_cat"
        # The generic log does not identify moving units or prove move success.
        # Keep every command touching either relevant cell, plus every recorded attack above.
        hit_steps = {k: {r["step"] for r in battles if r["key"] == k} for k, *_ in windows}
        for r in read(src, "commands"):
            step = int(r["step"])
            if step > max(w[2] for w in windows):
                break
            for key, lo, hi, cells, _ in windows:
                if lo < step <= hi and (r["step"] in hit_steps[key] or cells.intersection(line(r, "source target"))):
                    moves.append(dict(key=key, **{k: r[k] for k in cols.split()}))
    target.mkdir(exist_ok=False)
    for name, records in (("files", files), ("turns", turns), ("combat", battles), ("cities", flips), ("orders", moves)):
        emit(target, name, records)
        print(name, len(records))


if __name__ == "__main__":
    assert __debug__
    collect(Path(sys.argv[1]), HERE, Path(sys.argv[2]))
