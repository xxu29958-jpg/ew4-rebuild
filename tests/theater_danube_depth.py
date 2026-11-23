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
frame open-exit 7014 6806
next
frame third 6797 6806
frame blocked-exit 7014 6806
""", start)
    timely = scene("timely-withdrawal", "move 6797 7014\nframe escaped 7014 6806",
                   args.output / "hold/second.ew4save")
    scene("late-withdrawal", "move 6797 7014", args.output / "hold/third.ew4save",
          "move 6797 7014: Forecast move rejected")
    retreat = scene("retreat", """
move 6797 7230
next
frame second 7230 6806
move 7230 7448
next
frame third 7448 6806
next
frame innsbruck 7448 6806
frame opponent 7447 6806
attack 7448 7447
frame counter 7447 6806
""", start)
    reserve = scene("reserve", """
move 6797 7014
next
move 7014 7016
frame reserve 7238 6806
frame earlier-gun 7233 6806
move 7238 7020
next
move 7020 7233
frame arrived 7233 6806
frame gun 7232 6806
attack 7233 7232
frame cleared 7232 6806
""", start)

    core = opening["ulm"]["identity"]
    if core == "0" or any(row["identity"] != core for row in
                          (hold["second"], hold["third"], timely["escaped"],
                           retreat["second"], retreat["third"], retreat["innsbruck"])):
        raise RuntimeError("Lost the identity of the original Ulm garrison")
    hold_core_strength = int(hold["third"]["strength"])
    if not (hold["open-exit"]["identity"] == "0" and
            hold["blocked-exit"]["identity"] not in ("0", core) and
            hold_core_strength < int(retreat["third"]["strength"]) and
            retreat["innsbruck"]["round"] == "4" and retreat["opponent"]["identity"] != "0" and
            retreat["opponent"]["identity"] == retreat["counter"]["identity"] and
            int(retreat["opponent"]["strength"]) > int(retreat["counter"]["strength"])):
        raise RuntimeError("Delayed exit, conserved strength or Innsbruck counterattack changed")
    if not (reserve["reserve"]["identity"] != "0" and
            reserve["arrived"]["identity"] == reserve["reserve"]["identity"] and
            reserve["arrived"]["round"] == "3" and reserve["gun"]["identity"] != "0" and
            reserve["earlier-gun"]["identity"] == reserve["gun"]["identity"] and
            (reserve["cleared"]["identity"] == "0" or
             (reserve["cleared"]["identity"] == reserve["gun"]["identity"] and
              int(reserve["cleared"]["strength"]) * 2 < int(reserve["gun"]["strength"])))):
        raise RuntimeError("The same reserve must arrive by legal march and neutralize the gun")
    print(f"Ulm R3 hold/retreat {hold_core_strength}/{retreat['third']['strength']}; "
          f"Innsbruck R4 {retreat['innsbruck']['strength']}; "
          f"counterattack {retreat['opponent']['strength']} -> {retreat['counter']['strength']}; "
          f"reserve {reserve['arrived']['identity']} arrived R3, gun {reserve['gun']['strength']} -> {reserve['cleared']['strength']}")


if __name__ == "__main__":
    main()
