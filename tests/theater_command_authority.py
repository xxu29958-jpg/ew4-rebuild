"""Exercise French command authority and cold-load an unexecuted fleet order."""
import argparse
import csv
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "assets", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    def scene(name, commands, start=None, rejection=None):
        script = args.output / (name + ".txt")
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        invocation = (["resume-world-scene", args.assets, start, script, dest] if start else
                      ["world-scene", args.assets, "0", "1815", script, dest, "world1805-theater.btl"])
        result = subprocess.run([args.game, *invocation], text=True, capture_output=True)
        if rejection:
            if result.returncode == 0 or rejection not in result.stderr:
                raise RuntimeError(f"{name}: expected {rejection}, got {result.stderr}")
            return {}
        if result.returncode:
            raise RuntimeError(result.stderr)
        with (dest / "observations.tsv").open() as stream:
            return {row["frame"]: row for row in csv.DictReader(stream, delimiter="\t")}

    direct = scene("continuous", """frame local 6794 6794
frame ocean 28224 6794
end
frame handoff 6794 6794
step
frame approached 14336 6794
step
step
frame queued 14120 6794
step
frame settled 14120 6794
ready
frame following 28224 6794""")
    assert direct["local"]["unit_sector"] == direct["ocean"]["player_sector"] == "6"
    assert direct["ocean"]["unit_sector"] == "11" and direct["ocean"]["identity"] == "8"
    assert direct["handoff"]["delegated"] == "1" and direct["following"]["delegated"] == "0"
    assert (direct["approached"]["pending_from"], direct["approached"]["pending_to"]) == ("13687", "14336")
    assert (direct["queued"]["pending_from"], direct["queued"]["pending_to"]) == ("14336", "14120")
    assert int(direct["settled"]["strength"]) < int(direct["queued"]["strength"])
    assert direct["following"]["round"] == "2" and direct["following"]["identity"] != "8"
    base = args.output / "continuous"
    scene("deny-ocean", "move 28224 28225", base/"ocean.ew4save", "Forecast move rejected")
    scene("deny-atlantic", "move 13687 13903", base/"local.ew4save", "Forecast move rejected")
    scene("deny-after-handoff", "next", base/"handoff.ew4save", "outside the commander's turn")
    scene("resume", "step\nframe settled 14120 6794\nready\nframe following 28224 6794", base/"queued.ew4save")
    for name in ("settled.ew4save", "following.ew4save"):
        if (base/name).read_bytes() != (args.output/"resume"/name).read_bytes():
            raise AssertionError(f"Cold command settlement diverged at {name}")
    print("Foreign orders refused. Fleet attack settled once. Player turn and both checkpoint files match.")


if __name__ == "__main__":
    main()
