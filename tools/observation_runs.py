"""Bind both offline strategy evaluators to the same complete C++ observation."""
from __future__ import annotations

import csv
import json
from pathlib import Path
import subprocess

if __package__:
    from .endgame_core.combat_and_endgame import _decode_ew4save_summary
    from .endgame_core.io_and_identity import _folder_campaign_identity
    from .strategy_lab.artifacts import file_sha256, fingerprint, verified_run
else:
    from endgame_core.combat_and_endgame import _decode_ew4save_summary
    from endgame_core.io_and_identity import _folder_campaign_identity
    from strategy_lab.artifacts import file_sha256, fingerprint, verified_run


OUTPUTS = ("experiment.tsv", "initial.ew4save", "final.ew4save", "steps.txt", "rounds.tsv",
           "commands.tsv", "country-turns.tsv", "cities.tsv", "theater-metrics.tsv", "isolated-forces.tsv")


def inputs(exe, assets, scenario, seat, rounds):
    """Bind game and data bytes, not their installation paths."""
    root = Path(assets)
    files = ["combat-catalog.txt", "content-id.txt", scenario]
    if scenario in ("world1805-theater.btl", "world1805-v3.btl"):
        folder = "theater" if scenario == "world1805-theater.btl" else "global"
        files.extend([folder + "/world1805.bin", folder + "/command-centers.txt"])
        if folder == "theater":
            files.append("theater/command-roster.txt")
        if seat != 0:
            files.append(f"{folder}/1805-{seat}.btl")
    else:
        files.extend(p.relative_to(root).as_posix() for p in sorted(root.rglob("*.bin")))
    return dict(executable=file_sha256(exe), files={name: file_sha256(root / name) for name in files},
                content=(root / "content-id.txt").read_text(encoding="utf8").strip(),
                scenario=scenario, seat=seat, rounds=rounds)


def training_id(exe, assets, scenario, seat, rounds, seeds):
    signature = inputs(exe, assets, scenario, seat, rounds)
    signature["metric"] = file_sha256(Path(__file__).with_name("doctrine_run_metrics.py"))
    return json.dumps(dict(version=1, domain=fingerprint(signature), seeds=list(seeds)), sort_keys=True)


def checked_seeds(seeds):
    values = list(seeds)
    if not values or len(values) != len(set(values)) or any(
            type(s) is not int or not 0 <= s <= 0xffffffff for s in values):
        raise ValueError("expected independent uint32 seeds")
    return values


def check_validation(archive, identity):
    if not archive.experiment:
        raise ValueError("training identity unavailable for independent validation")
    tr, te = json.loads(archive.experiment), json.loads(identity)
    if tr["version"] != te["version"] or tr["domain"] != te["domain"]:
        raise ValueError("different game, data, metric, seat or horizon")
    if set(checked_seeds(tr["seeds"])) & set(checked_seeds(te["seeds"])):
        raise ValueError("validation overlaps training")


def validate(folder, request):
    if (folder / "failure.txt").exists() or (folder / "failure.ew4save").exists():
        raise ValueError("failed observation")
    with (folder / "experiment.tsv").open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    expected = dict(scenario=request["scenario"], seat=str(request["seat"]), seed=str(request["seed"]),
                    player_policy="enhanced", enemy_policy="enhanced", steady=str(int(request["rules"] == "steady")),
                    domination=str(int(request["victory"] == "domination")),
                    observation_rounds=str(request["rounds"]), content=request["content"], tuning=request["tuning"])
    if len(rows) != 1 or any(rows[0].get(k) != v for k, v in expected.items()):
        raise ValueError("recorded parameters differ from request")
    if rows[0].get("advisor_seed", str(request["seed"])) != str(request["seed"]):
        raise ValueError("observer seed changed")
    if int((folder / "steps.txt").read_text(encoding="ascii").strip()) < 0:
        raise ValueError("invalid completed step count")
    # Reuse the authoritative save/ledger checks, including V29, instead of a second decoder.
    initial = _decode_ew4save_summary(folder / "initial.ew4save")
    if (not initial or initial["round"] != 1 or initial["human_seat"] != request["seat"]
            or initial["content_id"] != request["content"] or initial["player_won"] is not None):
        raise ValueError("invalid or inconsistent initial save")
    evidence = _folder_campaign_identity(folder, request["seat"])
    final = evidence.get("_final_save")
    if (evidence.get("sidecar_conflict") or evidence.get("seed_unknown") or not final
            or evidence.get("hint_seed") != str(request["seed"])
            or evidence.get("hint_seat") != request["seat"] or evidence.get("scenario") != request["scenario"]
            or final["content_id"] != request["content"] or final["human_seat"] != request["seat"]):
        raise ValueError("observation does not match save or ledger identity")
    if final["player_won"] is None and final["round"] != request["rounds"] + 1:
        raise ValueError("observation ended before the requested horizon")


def observe(exe, assets, scenario, seat, seed, rounds, out_dir, tuning="standard",
            rules="steady", victory="objectives"):
    directory = Path(out_dir)
    checked_seeds([seed])
    if rules == "revised":
        rules = "steady"
    if rounds < 1 or rules not in ("classic", "steady") or victory not in ("domination", "objectives"):
        raise ValueError("invalid observation parameters")
    source = inputs(exe, assets, scenario, seat, rounds)
    request = dict(source, seed=seed, rules=rules, victory=victory, tuning=tuning)

    def produce(folder):
        cmd = [str(exe), "observe", str(assets), scenario, str(seat), str(seed), "enhanced", "enhanced",
               rules, victory, str(rounds), str(folder), tuning]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode:
            raise RuntimeError(f"observation failed ({proc.returncode}): {proc.stderr[-500:]}")
        if source != inputs(exe, assets, scenario, seat, rounds):
            raise ValueError("engine or data changed during observation")

    verified_run(directory, request, OUTPUTS, produce, lambda folder: validate(folder, request))
    return directory
