"""Convert frozen XML combat definitions to independent runtime data (stdlib only).

This imports the verified combat fields, not all game content or progression.
Original XML and the generated catalog remain private. No original executable
code is copied. Name mappings are based on the frozen original's XML consumers;
see docs/CONTENT-LOADING.md. Output creation is exclusive to preserve evidence.
"""

import argparse
from pathlib import Path
import xml.etree.ElementTree as ET


ARMY_NAMES = [
    "Militia", "Line Infantry", "Light Infantry", "Grenadier", "Guards", "Machine Gun",
    "Light Cavalry", "Heavy Cavalry", "Guards Cavalry", "Armored Car", "Light Artillery",
    "Heavy Artillery", "Siege Artillery", "Rocket", "Privateer", "Frigate", "Battleship",
    "Ironclad", "Small Fortress", "Fortress", "Large Fortress", "Coastal Fort",
]
CATEGORIES = {"infantry": 0, "cavalry": 1, "artillery": 2, "warship": 3, "fort": 4}
WEAPONS = {"gun": 0, "guns": 1, "mgun": 2, "cannon": 3, "rocket": 4, "cold": 5}
TARGETS = {"all": -1, "infantry": 0, "cavalry": 1, "artillery": 2, "navy": 3, "fort": 4}
TERRAINS = {name: index for index, name in enumerate(
    ["land", "sea", "plant", "forest", "desert", "hill", "mountain"])}
CONSTRUCTIONS = {name: index for index, name in enumerate(["city", "industry", "stable", "port", "farmland"])}
INSTALLATIONS = {name: index for index, name in enumerate(["trench", "fence", "bunker"])}
PENALTIES = ["penalty_infantry", "penalty_cavalry", "penalty_artillery"]


def compile_catalog(assets, output):
    lines = ["EW4-COMBAT-CATALOG 7"]

    def row(*values):
        tokens = [str(value) for value in values]
        if any(not token or any(char.isspace() for char in token) for token in tokens):
            raise ValueError("Catalog token is empty or contains whitespace")
        lines.append(" ".join(tokens))

    def xml(name):
        return list(ET.parse(assets / name).getroot())

    def numbers(element, fields):
        return [int(element.attrib[field]) for field in fields]

    countries = xml("def_army.xml")
    explicit = [country for country in countries if "ref" not in country.attrib]
    aliases = [country for country in countries if "ref" in country.attrib]
    row("ARMY_SETS", len(explicit))
    for country in explicit:
        row(country.attrib["name"], len(country))
        for unit in country:
            attr = unit.attrib
            row(ARMY_NAMES.index(attr["name"]), CATEGORIES[attr["type"]],
                *numbers(unit, ["grade", "strength", "movement", "minatk", "maxatk"]),
                WEAPONS[attr["weapon"]], *numbers(unit, ["minatkrange", "maxatkrange", "consumption"]))
    row("ALIASES", len(aliases))
    for alias in aliases:
        row(alias.attrib["name"], alias.attrib["ref"])

    commanders = xml("def_commander.xml")
    row("COMMANDERS", len(commanders))
    for general in commanders:
        row(*numbers(general, ["id", "rank", "nobilityrank", "training",
                              "infantry", "cavalry", "artillery", "warship", "fort", "business", "movement",
                              "skill1", "skill2", "skill3", "skill4", "item1", "item2"]))
    items = xml("def_item.xml")
    row("ITEMS", len(items))
    for item in items:
        row(*numbers(item, ["id", "function", "value"]), TARGETS[item.attrib["target"]])
    terrain_types = xml("def_terraintype.xml")
    row("TERRAIN_TYPES", len(terrain_types))
    for terrain in terrain_types:
        row(TERRAINS[terrain.attrib["type"]], *numbers(terrain, ["movementcost", *PENALTIES]))
    terrains = xml("def_mapterrain.xml")
    row("TERRAIN_IDS", len(terrains))
    for index, terrain in enumerate(terrains):
        row(index, TERRAINS[terrain.attrib["type"]])
    row("TERRAIN_VARIANTS", len(terrains))
    for index, terrain in enumerate(terrains):
        variants = list(terrain)
        if [int(tile.attrib["idx"]) for tile in variants] != list(range(len(variants))):
            raise ValueError("Terrain variants must be contiguous and ordered")
        row(index, len(variants), *(int(tile.attrib.get("n", "1")) for tile in variants))
    constructions = xml("def_construction.xml")
    row("CONSTRUCTIONS", len(constructions))
    for construction in constructions:
        levels = list(construction)
        if [int(level.attrib["idx"]) for level in levels] != list(range(len(levels))):
            raise ValueError("Construction levels must be contiguous and ordered")
        row(CONSTRUCTIONS[construction.attrib["type"]], len(levels),
            *(int(level.attrib["avoid"]) for level in levels))
    row("CONSTRUCTION_SUPPLY", len(constructions))
    for construction in constructions:
        levels = list(construction)
        row(CONSTRUCTIONS[construction.attrib["type"]], len(levels),
            *(int(level.attrib["supply"]) for level in levels))
    row("CONSTRUCTION_INCOME", len(constructions))
    for construction in constructions:
        levels = list(construction)
        values = [value for level in levels for value in numbers(level, ["tax", "industry", "food"])]
        row(CONSTRUCTIONS[construction.attrib["type"]], len(levels), *values)
    capitals = xml("def_capital.xml")
    row("CAPITALS", len(capitals))
    for capital in capitals:
        row(*numbers(capital, ["id", "tax"]))
    installations = xml("def_installation.xml")
    row("INSTALLATIONS", len(installations))
    for installation in installations:
        row(INSTALLATIONS[installation.attrib["type"]], *numbers(installation, PENALTIES))
    dialogues = xml("def_dialogues.xml")
    row("DIALOGUES", len(dialogues))
    for dialogue in dialogues:
        row(*numbers(dialogue, ["id", "commander", "textid"]), int(dialogue.attrib.get("left", "0")))
    cards = xml("def_card.xml")
    card_types = {"recruit": 0, "fortress": 1, "installation": 2, "special": 3}
    row("CARDS", len(cards))
    for card in cards:
        attr = card.attrib
        row(int(attr["id"]), card_types[attr["type"]],
            ARMY_NAMES.index(attr["army"]) if "army" in attr else -1,
            int(attr.get("grade", "0")), int(attr["price"]), int(attr["industry"]), int(attr.get("buildround", "0")))
    row("CONSTRUCTION_RECRUITS", len(constructions))
    for construction in constructions:
        levels = list(construction)
        row(CONSTRUCTIONS[construction.attrib["type"]], len(levels))
        for level in levels:
            recruits = list(level)
            row(len(recruits), *(value for recruit in recruits
                                for value in (ARMY_NAMES.index(recruit.attrib["name"]), int(recruit.attrib["grade"]))))
    row("CONSTRUCTION_MAXIMUM_LEVEL", len(constructions))
    for construction in constructions:
        row(CONSTRUCTIONS[construction.attrib["type"]], int(construction.attrib["maxlevel"]))
    row("END")
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    compile_catalog(args.assets, args.output)
