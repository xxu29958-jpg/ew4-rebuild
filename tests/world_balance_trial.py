"""Compare the same French opening under two recruitment budgets and replay the candidate."""
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def check_control_report(folder):
    with (folder/"rounds.tsv").open(encoding="utf8") as rows:
        history = list(csv.DictReader(rows, delimiter="\t"))
    report = json.loads((folder/"endgame.json").read_text(encoding="utf8"))
    if report["first_played_round"] != 1 or report["last_played_round"] != 3 or report["player_won"] is not None:
        raise AssertionError("The three-round observation must remain an unfinished campaign")
    opening = {int(r["seat"]): int(r["cities"]) for r in history if r["round"] == "1"}
    final = {int(r["seat"]): int(r["cities"]) for r in history if r["round"] == str(report["final_snapshot_round"])}
    if not report["city_history"]:
        raise AssertionError("No city transfers were reported for the French offensive")
    for site in report["city_history"]:
        before, after = site["owners"][0], site["owners"][-1]
        if before >= 0:
            opening[before] -= 1
        if after >= 0:
            opening[after] += 1
    if opening != final:
        raise AssertionError("City ownership changes do not explain the holdings of all 32 countries")
    return [r for r in history if r["seat"] == "0"]


def verify(executable, assets, root):
    runner = Path(__file__).resolve().parents[1]/"tools"/"compare_world_fronts.py"
    batch = root/"trials"
    subprocess.run([sys.executable, runner, executable, assets, batch, "--seats", "0", "--seeds", "1805",
                    "--policies", "enhanced:local", "--rounds", "3", "--trials", "standard", "recruit-gold=125",
                    "--jobs", "1"], check=True)
    baseline, candidate = batch/"00-1805-enhanced-local", batch/"00-1805-enhanced-local-recruit-gold=125"
    normal, dearer = check_control_report(baseline), check_control_report(candidate)
    if (baseline/"initial.ew4save").read_bytes() != (candidate/"initial.ew4save").read_bytes():
        raise AssertionError("The price experiment changed the starting board or random streams")
    if sum(int(r["units_created"]) for r in normal) <= sum(int(r["units_created"]) for r in dearer):
        raise AssertionError("Dearer recruits did not reduce actual French deployments in the measured opening")
    for folder,history in [(baseline,normal), (candidate,dearer)]:
        with (folder/"commands.tsv").open(encoding="utf8") as stream:
            # Human-seat card IDs 0..40 place a recruit or fortress. Equipment purchases,
            # training and upgrades spend money without deploying a second unit.
            deployments = sum(1 for c in csv.DictReader(stream,delimiter="\t")
                              if c["seat"] == "0" and c["kind"] == "card" and 0 <= int(c["card"]) <= 40)
        if deployments != sum(int(row["units_created"]) for row in history):
            raise AssertionError("Reported French reinforcements differ from the purchases played")

    replay = [executable, "replay-observation", assets, candidate]
    subprocess.run(replay, check=True)
    receipt = candidate/"catalog-changes.tsv"
    header, first, *tail = receipt.read_text().splitlines()
    fields = first.split("\t")
    fields[-1] = str(int(fields[-1])+1)
    receipt.write_text("\n".join([header, "\t".join(fields), *tail])+"\n")
    result = subprocess.run(replay, capture_output=True, text=True)
    if result.returncode == 0 or "catalog values differ" not in result.stderr:
        raise AssertionError("Replay accepted a substituted candidate price")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        verify(sys.argv[1], sys.argv[2], Path(directory))
