"""Exercise theater city-industry budgets, legacy ordnance compatibility, cold-resume, and Haiti opening."""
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

    def run_scene(name, commands, seat="0", scenario="world1805-theater.btl", start=None, rejection=None):
        script = args.output / (name + ".txt")
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        invocation = (
            ["resume-world-scene", args.assets, start, script, dest]
            if start
            else ["world-scene", args.assets, seat, "1815", script, dest, scenario]
        )
        result = subprocess.run([args.game, *invocation], text=True, capture_output=True)
        if rejection:
            if result.returncode == 0 or rejection not in result.stderr:
                raise RuntimeError(f"{name}: expected {rejection!r}, got {result.stderr!r}")
            return {}
        if result.returncode:
            raise RuntimeError(f"{name} failed:\n{result.stderr}")
        with (dest / "observations.tsv").open(encoding="utf8", newline="") as stream:
            return {row["frame"]: row for row in csv.DictReader(stream, delimiter="\t")}

    # 1. France theater opening: sector budget debit, next-turn income/support grant, and cold resume parity.
    france = run_scene(
        "france-continuous",
        """frame before 6572 6572
card 6572 0
frame recruit 6572 6572
next
frame nextturn 6572 6572""",
        seat="0",
        scenario="world1805-theater.btl",
    )
    before = france["before"]
    recruit = france["recruit"]
    nextturn = france["nextturn"]
    assert before["player_sector"] == "6" and before["sector"] == "6"
    assert int(before["money"]) - int(recruit["money"]) == 60
    assert int(before["local_money"]) - int(recruit["local_money"]) == 60
    assert int(before["local_money"]) < int(before["money"])
    assert int(recruit["local_money"]) >= 0 and int(recruit["local_industry"]) == int(before["local_industry"])
    assert nextturn["round"] == "2"
    assert int(nextturn["local_money"]) <= int(nextturn["money"])
    assert int(nextturn["local_industry"]) <= int(nextturn["industry"])
    assert int(nextturn["granted_sector"]) >= 0
    assert int(nextturn["granted_money"]) >= 0 and int(nextturn["granted_industry"]) >= 0

    france_dir = args.output / "france-continuous"
    run_scene(
        "retire-ordnance",
        "manufacture 6572 1",
        start=france_dir / "before.ew4save",
        rejection="Field supply command rejected",
    )
    run_scene(
        "france-resume",
        "next\nframe nextturn 6572 6572",
        start=france_dir / "recruit.ew4save",
    )
    cmp_result = subprocess.run(
        [
            args.game,
            "compare-world-saves",
            args.assets,
            france_dir / "nextturn.ew4save",
            args.output / "france-resume/nextturn.ew4save",
            "--same-checkpoint",
        ],
        text=True,
        capture_output=True,
    )
    if cmp_result.returncode:
        raise RuntimeError(f"Cold resume parity failed:\n{cmp_result.stderr}")

    # 2. Legacy world1805-v3.btl preserves physical ordnance manufacture and convoy delivery.
    legacy_script = Path(__file__).resolve().parent / "scenes/french-carriage.txt"
    legacy = run_scene(
        "legacy-ordnance",
        legacy_script.read_text(encoding="utf8"),
        seat="0",
        scenario="world1805-v3.btl",
    )
    assert legacy["stocked"]["stock"] == "1"
    assert legacy["approaching"]["in_transit"] == "1"
    assert legacy["equipped"]["equipment"] == "1"

    # 3. Weak-nation Haiti theater opening: bounded local budget, legal recruitment, and turn advance.
    haiti = run_scene(
        "haiti-opening",
        """frame before 20992 20992
card 20992 0
frame recruit 20992 20992
next
frame nextturn 20992 20992""",
        seat="31",
        scenario="world1805-theater.btl",
    )
    assert haiti["before"]["player_sector"] == "9" and haiti["before"]["sector"] == "9"
    assert int(haiti["before"]["local_money"]) >= 60
    assert int(haiti["before"]["local_money"]) - int(haiti["recruit"]["local_money"]) == 60
    assert haiti["recruit"]["identity"] != "0"
    assert haiti["nextturn"]["round"] == "2"
    assert int(haiti["nextturn"]["local_money"]) <= int(haiti["nextturn"]["money"])
    assert int(haiti["nextturn"]["local_industry"]) <= int(haiti["nextturn"]["industry"])

    print(
        "Theater city-industry verified: France sector debit, cold resume, legacy ordnance, and Haiti opening passed."
    )


if __name__ == "__main__":
    main()
