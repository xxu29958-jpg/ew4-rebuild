"""Place individual 1805 armies with the same formation fields used by classic conquest."""
from dataclasses import dataclass
import struct
import xml.etree.ElementTree as ET

from compile_combat_catalog import ARMY_NAMES


@dataclass(frozen=True)
class Regular:
    kind: int
    grade: int = 1
    behavior: int = 0
    transport: bool = False
    commander: str | None = None


@dataclass(frozen=True)
class Original:
    scenario: str
    commander: int


@dataclass(frozen=True)
class Deployment:
    longitude: float
    latitude: float
    unit: Regular | Original
    embarked: bool = False


def scenario_officers(path):
    data = path.read_bytes()
    header = struct.unpack_from("<18i", data)
    start = 72 + 180*header[6] + header[4]*header[5] + 16*header[7]
    officers = {}
    for i in range(header[8]):
        record = data[start+32*i:start+32*(i+1)]
        commander = struct.unpack_from("<h", record, 16)[0]
        if commander >= 0:
            if commander in officers:
                raise ValueError(f"Ambiguous commander {commander} in {path.name}")
            officers[commander] = record
    return officers


class FormationCatalog:
    def __init__(self, source):
        self.source = source
        self.scenarios = {}
        self.officers = {}
        for entry in ET.parse(source/"def_commander.xml").getroot():
            key = entry.get("country"), entry.get("name")
            officer_id = int(entry.get("id"))
            self.officers[key] = min(officer_id, self.officers.get(key, officer_id))
        self.profiles = {e.get("name"): e for e in ET.parse(source/"def_army.xml").getroot()}

    def record(self, tag, army_country, unit):
        if isinstance(unit, Original):
            if unit.scenario not in self.scenarios:
                self.scenarios[unit.scenario] = scenario_officers(self.source/unit.scenario)
            record = bytearray(self.scenarios[unit.scenario][unit.commander])
            # Death triggers and target flags belong to the source mission.
            record[19] = 0
            record[26] = 255
            return record
        profile = self.profiles.get(army_country, self.profiles["others"])
        if profile.get("ref"):
            profile = self.profiles[profile.get("ref")]
        stats = next(e for e in profile if e.get("name") == ARMY_NAMES[unit.kind]
                     and int(e.get("grade")) == unit.grade)
        hp = int(stats.get("strength"))
        record = bytearray(32)
        struct.pack_into("<bbhh", record, 2, unit.kind, unit.grade, hp, hp)
        record[13] = int(stats.get("movement"))
        commander = self.officers[tag, unit.commander] if unit.commander else -1
        struct.pack_into("<h",record,16,commander)
        record[20] = unit.behavior
        record[22] = int(unit.transport)
        record[25] = 1
        record[26] = 255
        return record


def deploy_formations(source, countries, tags, deployments, terrain, ocean, owners, site_owner, place, armies=None):
    catalog = FormationCatalog(source)
    if armies is None:
        armies = {}
    opening_tiles = {}
    roster = {tag: [] for tag in tags}
    for tag, orders in deployments.items():
        owner = tags.index(tag)
        army_country = countries[owner][40:56].split(b"\0")[0].decode()
        for index, deployment in enumerate(orders):
            record = catalog.record(tag, army_country, deployment.unit)
            navy = 14 <= record[2] <= 17
            if deployment.embarked and (navy or not record[22]):
                raise ValueError(f"Embarked {tag} army needs transport equipment")

            def suitable(tile):
                if tile in armies or site_owner.get(tile,owner) != owner:
                    return False
                if navy or deployment.embarked:
                    return tile in ocean
                return terrain[tile] != 1

            tile = place(deployment.longitude, deployment.latitude, suitable)
            owners[tile] = owner
            struct.pack_into("<h",record,0,tile)
            armies[tile] = record
            roster[tag].append(tile)
            if index == 0:
                opening_tiles[owner] = tile
    return armies, opening_tiles, roster

