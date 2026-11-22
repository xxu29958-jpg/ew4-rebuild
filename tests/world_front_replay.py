"""Play a complete world turn, reproduce its decisions, then corrupt one accepted command."""
import csv
import subprocess
import sys
import tempfile
from pathlib import Path


def run(executable, assets, directory):
    subprocess.run([executable,"observe",assets,"world1805-v3.btl","1","1805",
                    "enhanced","enhanced","steady","domination","6",directory],check=True)
    with (directory/"rounds.tsv").open(encoding="utf8") as stream:
        rows = list(csv.DictReader(stream,delimiter="\t"))
    countries = {r["seat"] for r in rows if int(r["target"]) >= 0}
    if len(countries) < 2:
        raise AssertionError("World countries did not issue theater orders")
    if not any(int(r["issued"]) > 0 and int(r["round"])-int(r["issued"]) >= 2 for r in rows):
        raise AssertionError("No front order continued across turns")
    if not any(int(r["city_losses"]) > 0 for r in rows):
        raise AssertionError("Expected city control to change in this opening")
    # Follow the two real units through accepted commands, independent of their
    # route and the AI's scores. Verify the city actually changed hands.
    transport, escort, havana = 20115, 19034, 19248
    supporting_fire = landed = False
    with (directory/"commands.tsv").open(encoding="utf8") as stream:
        for cmd in csv.DictReader(stream,delimiter="\t"):
            if cmd["seat"] != "1":
                continue
            source, target = int(cmd["source"]), int(cmd["target"])
            if cmd["kind"] == "attack" and source == escort and target == havana:
                supporting_fire = True
            if cmd["kind"] == "move":
                if source == escort:
                    escort = target
                elif source == transport:
                    transport = target
                    if target == havana and supporting_fire:
                        landed = True
                        break
    with (directory/"cities.tsv").open(encoding="utf8") as stream:
        transfers = list(csv.DictReader(stream,delimiter="\t"))
    captured = any(int(row["tile"]) == havana and row["new_seat"] == "1" and int(row["step"]) > 0
                   for row in transfers)
    # Follow ownership through two complete opponent rounds, including captures reversed
    # between round reports. In this opening France used to leave Ulm on its next order.
    ulm = [row for row in transfers if row["tile"] == "6799"]
    capture = next((r for r in ulm if r["previous_seat"] == "2" and r["new_seat"] == "0"),None)
    if capture is None:
        raise AssertionError("France never took the defended city of Ulm")
    acquired = int(capture["round"])
    observed = max(int(row["round"]) for row in rows)
    lost = any(int(r["step"]) > int(capture["step"]) and int(r["round"]) <= acquired+2
               and r["new_seat"] != "0" for r in ulm)
    if observed <= acquired+2 or lost:
        raise AssertionError("The French front failed to retain Ulm through the next two rounds")
    if not (landed and captured):
        raise AssertionError("The British Caribbean expedition failed to support a landing and take Havana")
    replay = [executable,"replay-observation",assets,directory]
    opening = directory/"playable-opening"
    subprocess.run([*replay,"--before-step","1",opening],check=True)
    if (opening/"checkpoint.ew4save").read_bytes() != (directory/"initial.ew4save").read_bytes():
        raise AssertionError("Starting from step one changed the saved game")
    view = directory/"havana-view"
    subprocess.run([executable,"focus-checkpoint",assets,directory/"final.ew4save",str(havana),view],check=True)
    subprocess.run([executable,"compare-world-saves",assets,directory/"final.ew4save",view/"checkpoint.ew4save","--camera-copy"],check=True)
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
    bad_checkpoint = directory/"invalid-replay"
    rejected = subprocess.run([*replay,"--before-step","1",bad_checkpoint],capture_output=True,text=True)
    if rejected.returncode == 0 or "AI command differs" not in rejected.stderr:
        raise AssertionError("The substituted enemy move was not identified")
    if bad_checkpoint.exists():
        raise AssertionError("Exported a playable save from a rejected replay")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
        run(sys.argv[1],sys.argv[2],Path(tmp)/"britain")
