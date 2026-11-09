"""Export numerical expectations from an original read-only load observation.

No save, XML, or independent implementation is consulted when making expected
values. Raw pointers/logs and this private fixture are not source assets.
"""

import argparse
import json
from pathlib import Path
import struct


def export(source, destination):
    messages = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    if any(message.get("type") == "error" for message in messages):
        raise ValueError("Observation contains probe errors")
    payloads = [message.get("payload", {}) for message in messages]
    loads = [payload for payload in payloads if payload.get("kind") == "observed-map"]
    snapshots = [payload for payload in payloads if payload.get("kind") == "query-snapshot"]
    if len(snapshots) != 1 or not loads:
        raise ValueError("Require exactly one snapshot after an observed natural map load")
    snapshot = snapshots[0]
    if snapshot["map"] != loads[-1]["map"] or snapshot["rngBefore"] != snapshot["rngAfter"]:
        raise ValueError("Map provenance or RNG invariance failed")
    tiles = snapshot["tiles"]
    if [tile["id"] for tile in tiles] != list(range(snapshot["width"] * snapshot["height"])):
        raise ValueError("Expected a complete ordered world map")
    countries = {}
    for tile in tiles:
        if tile["country"] is not None:
            country = tile["country"]
            old = countries.setdefault(country["id"], country)
            if old != country:
                raise ValueError("Country changed during snapshot")
    lines = []

    def row(*values):
        tokens = [str(int(value)) if isinstance(value, bool) else str(value) for value in values]
        if any(not token or any(char.isspace() for char in token) for token in tokens):
            raise ValueError("Invalid fixture token")
        lines.append(" ".join(tokens))

    def bits(value):
        return struct.unpack("<I", struct.pack("<f", value))[0]

    row("EW4-LOADED-POSITION", 1)
    row("GRID", snapshot["width"], snapshot["height"])
    row("COUNTRIES", len(countries))
    for key, country in sorted(countries.items()):
        row(key, country["name"], country["armyName"], country["relationshipGroup"], country["ai"], bits(country["defense"]))
    row("TILES", len(tiles))
    for tile in tiles:
        building = tile["construction"]
        installation = tile["installation"]
        row(tile["id"], tile["enabled"], tile["terrainByte"], tile["vegetation"], tile["movementCost"],
            -1 if tile["country"] is None else tile["country"]["id"],
            -1 if building is None else building["type"], 0 if building is None else building["level"],
            installation is not None, *(installation["penalty"] if installation else [0, 0, 0]),
            *(bits(value) for pair in tile["queriedReduction"] for value in pair))
    units = [tile for tile in tiles if tile["unit"] is not None]
    row("UNITS", len(units))
    for tile in units:
        unit = tile["unit"]
        row(tile["id"], *unit["definition"][:5], *unit["definition"][6:],
            unit["strength"], unit["maximum"], unit["morale"], unit["veteran"], unit["cooldown"], unit["runtimeWords"][2])
        general = unit["general"]
        row(-1 if general is None else general["id"])
        if general:
            row(general["rank"], general["nobility"], general["activeCount"], *general["abilities"],
                *(-1 if item is None else item["id"] for item in general["items"]))
        row(unit["queriedMinimum"], unit["queriedMaximum"], unit["queriedRolls"],
            0 if general is None else general["queriedEquipmentAttack"],
            0 if general is None else general["queriedEquipmentDefense"],
            tile["queriedAdjacentAttack"], tile["queriedAdjacentDefense"])
    row("END")
    with destination.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    export(args.source, args.destination)
