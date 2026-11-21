"""Play a complete world turn, reproduce its decisions, then corrupt one accepted command."""
import csv
import subprocess
import sys
import tempfile
from pathlib import Path


def run(executable, assets, directory):
    subprocess.run([executable,"observe",assets,"world1805-v3.btl","1","1805",
                    "enhanced","enhanced","steady","domination","3",directory],check=True)
    with (directory/"rounds.tsv").open(encoding="utf8") as stream:
        rows = list(csv.DictReader(stream,delimiter="\t"))
    countries = {r["seat"] for r in rows if int(r["target"]) >= 0}
    if len(countries) < 2:
        raise AssertionError("World countries did not issue theater orders")
    if not any(int(r["issued"]) > 0 and int(r["round"])-int(r["issued"]) >= 2 for r in rows):
        raise AssertionError("No front order continued across turns")
    if not any(int(r["city_losses"]) > 0 for r in rows):
        raise AssertionError("Expected city control to change in this opening")
    replay = [executable,"replay-observation",assets,directory]
    subprocess.run(replay,check=True)
    trace = directory/"commands.tsv"
    lines = trace.read_text().splitlines()
    for i, line in enumerate(lines[1:],1):
        fields = line.split("\t")
        if fields[3] == "1":
            fields[5] = fields[4]  # Report a march as staying on the departure cell.
            lines[i] = "\t".join(fields)
            break
    else:
        raise AssertionError("No settled enemy move in the world turn")
    trace.write_text("\n".join(lines)+"\n")
    rejected = subprocess.run(replay,capture_output=True,text=True)
    if rejected.returncode == 0 or "AI command differs" not in rejected.stderr:
        raise AssertionError("The substituted enemy move was not identified")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
        run(sys.argv[1],sys.argv[2],Path(tmp)/"britain")
