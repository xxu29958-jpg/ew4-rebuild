"""Read the final played rounds of a completed EW4 observation or continuation."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path


def records(path):
    with path.open(encoding="utf-8", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def endgame_report(folder, window=50):
    if window <= 0:
        raise ValueError("The observation window must be positive")
    if not (folder / "final.ew4save").is_file():
        raise ValueError(f"Missing final game save in {folder}")
    steps = int((folder / "steps.txt").read_text(encoding="utf-8").strip())
    played = [int(row["round"]) for row in records(folder / "timing.tsv")]
    if not played:
        raise ValueError(f"No played rounds in {folder}")
    window_rounds = played[-window:]
    first_round, last_round = window_rounds[0], window_rounds[-1]
    seats = {}
    for row in records(folder / "rounds.tsv"):
        seats[int(row["seat"])] = row

    control = {}
    for row in records(folder / "cities.tsv"):
        if not first_round <= int(row["round"]) <= last_round:
            continue
        tile, before, after = (int(row[key]) for key in ("tile", "previous_seat", "new_seat"))
        if tile not in control:
            control[tile] = [before]
        if control[tile][-1] != before:
            raise ValueError(f"Broken city ownership history at hex {tile}, step {row['step']}")
        control[tile].append(after)

    # Backward compatibility: early observations omit both the defeat flag and the remnant ledger.
    # Ownership and unit counts remain observable in those runs.
    final_round = max(int(row["round"]) for row in seats.values())
    if any(int(row["round"]) != final_round for row in seats.values()):
        raise ValueError(f"Incomplete final country snapshot in {folder}")
    without_cities = {seat: row for seat, row in seats.items() if int(row["cities"]) == 0 and int(row["units"]) > 0}
    actions = {seat: Counter() for seat in without_cities}
    if actions:
        for row in records(folder / "commands.tsv"):
            seat = int(row["seat"])
            if seat not in actions or not first_round <= int(row["round"]) <= last_round:
                continue
            kind = row["kind"]
            if kind in ("1", "move") and row["source"] != row["target"]:
                actions[seat]["marches"] += 1
            if kind in ("3", "10", "attack", "steady_attack"):
                actions[seat]["attacks"] += 1
    cityless = []
    for seat, row in sorted(without_cities.items()):
        cityless.append({"country": row["country"], "seat": seat, "units": int(row["units"]),
                        "ports": int(row["ports"]), "gold": int(row["gold"]), "food": int(row["food"]),
                        "marches": actions[seat]["marches"], "attacks": actions[seat]["attacks"]})
    return {
        "observed_steps": steps,
        "first_played_round": first_round, "last_played_round": last_round, "final_snapshot_round": final_round,
        "countries_holding_cities": sum(int(r["cities"]) > 0 for r in seats.values()),
        "surviving_countries": (sum(int(r["defeated"]) == 0 for r in seats.values())
                                if "defeated" in next(iter(seats.values())) else None),
        "city_transfers": sum(len(owners) - 1 for owners in control.values()),
        "distinct_cities_transferred": len(control),
        "cities_with_changed_final_owner": sum(owners[0] != owners[-1] for owners in control.values()),
        "city_history": [{"tile": tile, "owners": owners} for tile, owners in sorted(control.items())],
        "countries_with_troops_but_no_cities": cityless,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observation", type=Path)
    parser.add_argument("--window", default=50, type=int)
    args = parser.parse_args()
    print(json.dumps(endgame_report(args.observation, args.window), indent=2))
