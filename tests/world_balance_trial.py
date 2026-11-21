"""Compare the same French opening under two recruitment budgets and replay the candidate."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile


def play(executable, assets, folder, trial):
    subprocess.run([executable, "observe", assets, "world1805-v3.btl", "0", "1805",
                    "enhanced", "local", "steady", "domination", "3", folder, trial], check=True)
    with (folder/"rounds.tsv").open(encoding="utf8") as rows:
        return [row for row in csv.DictReader(rows, delimiter="\t") if row["seat"] == "0"]


def verify(executable, assets, root):
    baseline, candidate = root/"standard", root/"dearer"
    normal = play(executable, assets, baseline, "standard")
    dearer = play(executable, assets, candidate, "recruit-gold=125")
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
