"""Compare the packaged selection menu and its map labels with the 1805 opening ledger."""
import csv
import json
from pathlib import Path
import sys


def verify(assets):
    directory = assets / "global"
    menu = json.loads((directory / "opening.json").read_text(encoding="utf-8"))
    atlas = json.loads((directory / "settlements.json").read_text(encoding="utf-8"))
    towns = {(town["tile"], town["name"]): town["owner"] for town in atlas}
    with Path(__file__).with_name("fixtures").joinpath("1805-openings.tsv").open(encoding="utf-8") as stream:
        ledger = list(csv.DictReader(stream, delimiter="\t"))
    if len(menu) != 32 or len(ledger) != 32:
        raise ValueError(f"Expected 32 playable countries; menu {len(menu)}, ledger {len(ledger)}")
    for seat, (entry, row) in enumerate(zip(menu, ledger)):
        tag = row["country"]
        expected = (tag, int(row["cities"]), [int(row[key]) for key in ("money", "industry", "food")])
        actual = (entry["country"], entry["cities"], entry["reserves"])
        if actual != expected:
            raise ValueError(f"Seat {seat} ({tag}): menu shows {actual}, expected {expected}")
        if towns.get((int(row["tile"]), row["city"])) != seat:
            raise ValueError(f"{tag}: fiscal city {row['city']} missing or attributed to another country")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
