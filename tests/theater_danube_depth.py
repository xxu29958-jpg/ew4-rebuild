"""Replay the same Upper Danube opening with a hold, an early retreat and reserve support."""
import argparse
import csv
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    def scene(name, commands, checkpoint=None, rejection=None):
        script = args.output / (name + ".txt")
        script.write_text(commands.strip() + "\n", encoding="ascii")
        directory = args.output / name
        if checkpoint is None:
            invocation = ["world-scene", args.assets, "2", "1815", script, directory, "world1805-theater.btl"]
        else:
            invocation = ["resume-world-scene", args.assets, checkpoint, script, directory]
        result = subprocess.run([args.game, *invocation], capture_output=True, text=True)
        if rejection is not None:
            if result.returncode == 0 or rejection not in result.stderr:
                raise RuntimeError(f"{name}: expected {rejection}, got {result.stderr}")
            return {}
        if result.returncode:
            raise RuntimeError(result.stderr)
        with (directory / "observations.tsv").open(encoding="utf8", newline="") as frames:
            return {row["frame"]: row for row in csv.DictReader(frames, delimiter="\t")}

    opening = scene("opening", "frame ulm 6797 6806")
    start = args.output / "opening/ulm.ew4save"
    hold = scene("hold", """
attack 6797 6798
next
frame second 6797 6806
frame exit 7014 6806
next
frame third 6797 6806
""", start)
    scene("late-withdrawal", "move 6797 7014", args.output / "hold/second.ew4save",
          "move 6797 7014: Forecast move rejected")
    retreat = scene("retreat", """
move 6797 7014
next
frame second 7014 6806
move 7014 7016
next
frame third 7016 6806
move 7016 7448
next
frame innsbruck 7448 6806
move 7448 7232
frame opponent 7016 6806
attack 7232 7016
frame counter 7016 6806
""", start)
    reserve = scene("reserve", """
move 7014 7016
frame reserve 7238 6806
move 7238 7020
next
move 7020 7019
frame arrived 7019 6806
frame gun 6803 6806
attack 7019 6803
frame cleared 6803 6806
""", args.output / "retreat/second.ew4save")

    core = opening["ulm"]["identity"]
    if (core == "0" or hold["second"]["identity"] != core or
            any(row["identity"] != core for row in
                (retreat["second"], retreat["third"], retreat["innsbruck"]))):
        raise RuntimeError("Lost the identity of the original Ulm garrison")
    hold_core_strength = int(hold["third"]["strength"]) if hold["third"]["identity"] == core else 0
    if not (hold["exit"]["identity"] != "0" and
            hold_core_strength < int(retreat["third"]["strength"]) and
            retreat["innsbruck"]["round"] == "4" and
            retreat["opponent"]["identity"] == retreat["counter"]["identity"] and
            int(retreat["opponent"]["strength"]) > int(retreat["counter"]["strength"])):
        raise RuntimeError("Delayed exit, conserved strength or Innsbruck counterattack changed")
    if not (reserve["reserve"]["identity"] != "0" and
            reserve["arrived"]["identity"] == reserve["reserve"]["identity"] and
            reserve["arrived"]["round"] == "3" and
            reserve["gun"]["identity"] != "0" and
            (reserve["cleared"]["identity"] == "0" or
             int(reserve["cleared"]["strength"]) * 2 < int(reserve["gun"]["strength"]))):
        raise RuntimeError("The same reserve must arrive by legal march and neutralize the gun")
    print(f"Ulm R3 hold/retreat {hold_core_strength}/{retreat['third']['strength']}; "
          f"Innsbruck R4 {retreat['innsbruck']['strength']}; "
          f"counterattack {retreat['opponent']['strength']} -> {retreat['counter']['strength']}; "
          f"reserve {reserve['arrived']['identity']} arrived R3, gun {reserve['gun']['strength']} -> {reserve['cleared']['strength']}")


if __name__ == "__main__":
    main()
