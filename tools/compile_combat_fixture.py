"""Compile a private original getter-query capture into a C++ test fixture.

Definitions come from the frozen XML; expected answers come from the original
getter calls. This is a test adapter, not the game's future content pipeline.
The output contains private reference data and must not be committed.
"""

import argparse
import json
from pathlib import Path
import xml.etree.ElementTree as ET


def compile_fixture(assets, capture, output):
    events = [json.loads(line).get("message", {}).get("payload", {})
              for line in capture.read_text(encoding="utf-8").splitlines()]
    snapshots = [event for event in events if event.get("kind") == "query-snapshot"]
    if len(snapshots) != 1:
        raise ValueError("Expected exactly one successful original query snapshot")
    snapshot = snapshots[0]
    if snapshot["rngBefore"] != snapshot["rngAfter"]:
        raise ValueError("Query unexpectedly changed the original RNG")
    tiles = snapshot["tiles"]
    lines = ["EW4-COMBAT-QUERY 2", f"GRID {snapshot['width']} {snapshot['height']}"]

    def row(*values):
        lines.append(" ".join(str(value) for value in values))

    def xml(name):
        return list(ET.parse(assets / name).getroot())

    terrains = xml("def_terraintype.xml")
    row("TERRAIN_TYPES", len(terrains))
    penalty_fields = ["penalty_infantry", "penalty_cavalry", "penalty_artillery"]
    for index, terrain in enumerate(terrains):
        row(index, *(int(terrain.attrib[key]) for key in penalty_fields))
    terrain_ids = sorted(set((tile["terrainByte"], tile["terrainType"]) for tile in tiles))
    if len({entry[0] for entry in terrain_ids}) != len(terrain_ids):
        raise ValueError("Conflicting observed terrain ID mapping")
    row("TERRAIN_IDS", len(terrain_ids))
    for terrain_id, terrain_type in terrain_ids:
        row(terrain_id, terrain_type)

    constructions = xml("def_construction.xml")
    row("CONSTRUCTIONS", len(constructions))
    for index, construction in enumerate(constructions):
        levels = list(construction)
        if [int(level.attrib["idx"]) for level in levels] != list(range(len(levels))):
            raise ValueError("Construction levels are not a contiguous ordered definition")
        row(index, len(levels), *(int(level.attrib["avoid"]) for level in levels))
    installations = xml("def_installation.xml")
    installation_penalties = [tuple(int(item.attrib[key]) for key in penalty_fields) for item in installations]
    if len(set(installation_penalties)) != len(installation_penalties):
        raise ValueError("Installation ID cannot be uniquely recovered from captured definition fields")
    row("INSTALLATIONS", len(installations))
    for index, penalties in enumerate(installation_penalties):
        row(index, *penalties)

    units = [(tile["id"], tile["unit"]) for tile in tiles if tile["unit"]]
    generals = {unit["general"]["id"]: unit["general"] for _, unit in units if unit["general"]}
    commander_xml = {int(item.attrib["id"]): item for item in xml("def_commander.xml")}
    row("COMMANDERS", len(generals))
    for index, general in sorted(generals.items()):
        skills = [int(commander_xml[index].attrib[f"skill{slot}"]) for slot in range(1, 5)]
        if skills != general["skills"]:
            raise ValueError(f"Runtime commander {index} differs from its frozen skill definition")
        row(index, *skills)
    item_ids = sorted({item["id"] for general in generals.values() for item in general["items"] if item})
    item_xml = {int(item.attrib["id"]): item for item in xml("def_item.xml")}
    targets = {"all": -1, "infantry": 0, "cavalry": 1, "artillery": 2, "navy": 3, "fort": 4}
    row("ITEMS", len(item_ids))
    for index in item_ids:
        item = item_xml[index].attrib
        row(index, item["function"], item["value"], targets[item["target"]])

    armies = sorted(set(tuple(unit["definition"]) for _, unit in units))
    row("ARMIES", len(armies))
    for army in armies:
        row(*(army[index] for index in [0, 1, 2, 6, 7, 8, 9, 10]))
    countries = {}
    for tile in tiles:
        country = tile["country"]
        if country:
            if "relationshipGroup" not in country or "name" not in country:
                raise ValueError("Capture lacks distinct country identity and relationship group; obtain a new query")
            if country["id"] in countries and countries[country["id"]] != country:
                raise ValueError("Country has conflicting authoritative values")
            countries[country["id"]] = country
    row("COUNTRIES", len(countries))
    for index, country in sorted(countries.items()):
        name = country["armyName"]
        if not name.isascii() or not name.isalpha():
            raise ValueError("Country army name is not a bounded ASCII label")
        row(index, country["relationshipGroup"], country["ai"], country["defense"], name)

    row("TILES", len(tiles))
    for tile in tiles:
        construction = tile["construction"]
        installation = tile["installation"]
        # Current capture retained the definition's three penalties, not its ID.
        # Match that definition against XML only when the match is unique.
        installation_id = installation_penalties.index(tuple(installation["penalty"])) if installation else -1
        row(tile["id"], tile["enabled"], tile["terrainByte"], tile["vegetation"],
            tile["country"]["id"] if tile["country"] else -1,
            construction["type"] if construction else -1,
            construction["level"] if construction else 0, installation_id)
    row("UNITS", len(units))
    for tile, unit in units:
        general = unit["general"]
        row(tile, armies.index(tuple(unit["definition"])), unit["strength"], unit["maximum"],
            unit["morale"], unit["veteran"], unit["cooldown"], general["id"] if general else -1)
        if general:
            row(general["activeCount"], *general["abilities"],
                *(item["id"] if item else -1 for item in general["items"]))

    row("UNIT_CHECKS", len(units))
    tiles_by_id = {tile["id"]: tile for tile in tiles}
    for tile, unit in units:
        general = unit["general"]
        row(tile, unit["queriedMinimum"], unit["queriedMaximum"], unit["queriedRolls"],
            general["queriedEquipmentAttack"] if general else 0,
            general["queriedEquipmentDefense"] if general else 0,
            tiles_by_id[tile]["queriedAdjacentAttack"], tiles_by_id[tile]["queriedAdjacentDefense"])
    row("DEFENSE_CHECKS", len(tiles) * 10)
    for tile in tiles:
        for category, pair in enumerate(tile["queriedReduction"]):
            for ignore, value in enumerate(pair):
                row(tile["id"], category, ignore, value)
    row("NEIGHBOR_CHECKS", len(tiles) + len(snapshot["edges"]))
    for tile in tiles + snapshot["edges"]:
        row(tile["id"], *tile["neighbors"])
    row("DISTANCE_CHECKS", len(snapshot["distances"]))
    for entry in snapshot["distances"]:
        row(*entry)
    row("END")
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    compile_fixture(args.assets, args.capture, args.output)
