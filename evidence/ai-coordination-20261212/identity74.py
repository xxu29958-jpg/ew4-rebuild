"""Check two legacy adapter paths using a copy of a completed observation. Launch no game."""
from pathlib import Path
import csv
import json
import shutil
import sys
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path.cwd() / "tools"))
import map_elites_doctrines as me
import metagame_alpha_rank as ma
import observation_runs as runs
from strategy_lab.artifacts import file_sha256


def reject(fn):
    try:
        fn()
    except ValueError as e:
        return str(e)
    raise RuntimeError("invalid observation accepted")


def exercise(folder, exe, assets, out):
    with (folder / "experiment.tsv").open() as f:
        meta, = csv.DictReader(f, delimiter="\t")
    src = runs.inputs(exe, assets, meta["scenario"], int(meta["seat"]), int(meta["observation_rounds"]))
    args = [exe, assets, src["scenario"], src["seat"], int(meta["seed"]), src["rounds"], out, meta["tuning"],
            "steady" if meta["steady"] == "1" else "classic", "domination" if meta["domination"] == "1" else "objectives"]
    initial = {name: file_sha256(folder / name) for name in runs.OUTPUTS}
    calls = []

    def copy_complete_record(cmd, **kwargs):
        if len(calls) != 0 or Path(cmd[11]) != out:
            raise RuntimeError("attempted a second observation")
        calls.append(1)
        out.mkdir()
        for name in runs.OUTPUTS:
            shutil.copyfile(folder / name, out / name)
        return SimpleNamespace(returncode=0)

    with patch.object(runs.subprocess, "run", copy_complete_record):
        first = me.run_ew4_observe(*args)
        if ma._run_observe_once(*args) != out or len(calls) != 1:
            raise RuntimeError("matching receipt did not reuse the same record")
        reasons = []
        for idx, value in [(4, args[4] ^ 1), (5, args[5] + 1), (7, "changed"), (9, "other")]:
            changed = args.copy()
            changed[idx] = value
            for adapter in (me.run_ew4_observe, ma._run_observe_once):
                reasons.append(reject(lambda: adapter(*changed)))
        old = args.copy()
        old[6] = folder
        reasons.append(reject(lambda: ma._run_observe_once(*old)))
        changes = out / "rounds.tsv"
        with changes.open("a", encoding="utf8") as f:
            f.write("changed\n")
        reasons.append(reject(lambda: me.run_ew4_observe(*args)))
        print("recorded seat", args[3], "score", first["score"], "matching calls", len(calls))
        print("rejected", len(reasons), sorted(set(reasons)))
    if initial != {name: file_sha256(folder / name) for name in runs.OUTPUTS}:
        raise RuntimeError("original changed")


if __name__ == "__main__":
    exercise(*map(Path, sys.argv[1:]))
