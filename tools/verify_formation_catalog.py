"""Compare packaged scenario armies and animation clips to the original country/type/grade data."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
import xml.etree.ElementTree as ET

from compile_combat_catalog import ARMY_NAMES

def audit(source, assets):
    directory = assets/"visual"
    book = json.loads((directory/"catalog.json").read_text(encoding="utf8"))
    source_units = {u.get("name"):u for u in ET.parse(source/"def_motion.xml").getroot()}
    if source_units.keys() != book["motions"].keys(): raise ValueError("Motion catalog differs from source")
    animations = {}
    checked = 0
    for key, unit in source_units.items():
        clip = book["motions"][key]
        resource = unit.get("res")
        if resource != clip["resource"] or [motion.attrib for motion in unit] != clip["motions"]:
            raise ValueError("Changed source clips: "+key)
        if resource not in animations:
            animation = json.loads((directory/(resource+".json")).read_text(encoding="utf8"))
            animations[resource] = {v[0] for v in animation["items"]}
        for motion in unit:
            if motion.get("name") not in animations[resource]:
                raise ValueError("Missing animation in "+key+": "+motion.get("name"))
            checked += 1
    by_grade = Counter()
    by_scenario = {}
    world_widths = {v["id"]:int(width) for width,v in book["maps"].items()}
    scenarios = sorted(assets.glob("*.btl")) + sorted((assets/"global").glob("1805-*.btl"))
    for scenario in scenarios:
        data = scenario.read_bytes()
        h = struct.unpack_from("<18i",data)
        owners = 72+h[6]*180
        armies = owners+h[4]*h[5]+16*h[7]
        for row in range(h[8]):
            tile, kind, grade = struct.unpack_from("<hbb",data,armies+32*row)
            world_row, world_col = divmod(tile,world_widths[h[1]])
            x, y = world_col-h[2], world_row-h[3]
            if not (0 <= x < h[4] and 0 <= y < h[5]): raise ValueError(f"{scenario.name}: invalid tile {tile}")
            owner = data[owners+y*h[4]+x]
            if owner >= h[6]: raise ValueError(f"{scenario.name}: unknown owner at {tile}")
            country = data[72+180*owner+40:72+180*owner+56].split(b"\0",1)[0].decode()
            name = ARMY_NAMES[kind]
            keys = (f"{name} {country} {grade+1}",f"{name} {grade+1}",name)
            selected = next((k for k in keys if k in source_units), None)
            if not selected:
                raise ValueError(f"{scenario.name} tile {tile}: no formation for {keys[0]}")
            by_grade[str(grade)] += 1
        by_scenario[scenario.relative_to(assets).as_posix()] = h[8]
    return dict(source_sha256=hashlib.sha256((source/"def_motion.xml").read_bytes()).hexdigest(),
                definitions=len(source_units), motion_references=checked, animation_resources=len(animations),
                placements_by_zero_based_grade=by_grade, total_placements=sum(by_grade.values()),
                scenario_files=by_scenario)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source","assets","output"):
        parser.add_argument(key,type=Path)
    paths=parser.parse_args()
    result=audit(paths.source,paths.assets)
    paths.output.write_text(json.dumps(result,ensure_ascii=False,indent=2)+"\n",encoding="utf8")
    print(result["definitions"],result["motion_references"],result["total_placements"],len(result["scenario_files"]))

