"""Verify complete tiled plates and the corps atlas against packaged scenario records."""
import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import xml.etree.ElementTree as ET

from PIL import Image
from visual_grid import FIELDS, unpack_map

PLATES = {
    "europe.bin": ("relief/europe", 1), "america.bin": ("relief/america", 2),
    "global/world1805.bin": ("global/relief", 1805),
}


def verify(assets, vectors):
    index = json.loads((assets / "global/operations/index.json").read_text(encoding="utf8"))
    book = json.loads((assets / "visual/catalog.json").read_text(encoding="utf8"))
    counts = Counter()
    for scenario in assets.glob("*.btl"):
        header = struct.unpack_from("<18i", scenario.read_bytes())
        counts[header[1]] += 1
    coverage = {}
    for name, (directory, map_id) in PLATES.items():
        data = (assets / name).read_bytes()
        _, _, cols, rows = struct.unpack_from("<4i", data)
        visual = book["maps"][str(cols)]
        assert visual["id"] == map_id
        table = unpack_map(visual, lambda path: (assets / "visual" / path).read_bytes())
        assert len(table) == cols * rows * FIELDS
        folder = assets / directory
        meta = json.loads((folder / "index.json").read_text())
        width, height, step = (meta[k] for k in ("width", "height", "step"))
        # Check the full footprint of the final row, including its staggered half cell.
        assert width >= cols * 96 + (48 if rows > 1 else 0)
        assert height >= (rows-1) * 81 + 108
        expected = set()
        for y in range(0, height, step):
            for x in range(0, width, step):
                tile = folder / f"{x//step}-{y//step}.jpg"
                with Image.open(tile) as image:
                    image.load()
                    assert image.size == (min(step, width-x), min(step, height-y)), tile
                expected.add(tile)
        assert expected == set(folder.glob("*.jpg"))
        coverage[name] = dict(cells=cols*rows, tiles=len(expected), scenarios=counts[map_id])

    # The theater and global maps share their width but have different artwork.
    theater = assets / "theater/world1805.bin"
    scenario = "world1805-theater.btl"
    if theater.exists() or scenario in book["maps"]:
        _, _, cols, rows = struct.unpack_from("<4i", theater.read_bytes())
        visual = book["maps"][scenario]
        assert visual["id"] == 3205
        table = unpack_map(visual, lambda path: (assets / "visual" / path).read_bytes())
        assert len(table) == cols * rows * FIELDS
    worlds = [assets / "world1805-v3.btl", *sorted((assets / "global").glob("1805-*.btl"))]
    tags = [chart["country"] for chart in index["charts"]]
    from world_tactical_1805 import COUNTRIES
    from operation_theatres import THEATRES
    assert tags == [c[0] for c in COUNTRIES]
    assert len(set(tags)) == len(worlds) == len(COUNTRIES)
    atlas = set()
    for chart in index["charts"]:
        keys = {region["key"] for region in chart["regions"]}
        assert keys == set(THEATRES) and chart["home"] in keys
        for region in keys | {"world"}:
            name = chart["country"] + "-" + region
            atlas.add(name)
            source=index["sheets"][name]
            assert (vectors/(source+".svg")).read_bytes()==(vectors/(name+".svg")).read_bytes()
            with Image.open(assets / "global/operations" / (source + ".png")) as image:
                image.verify()
    assert atlas==set(index["sheets"])
    assert atlas == {path.stem for path in vectors.glob("*.svg")}
    for scenario in worlds:
        data = scenario.read_bytes()
        header = struct.unpack_from("<18i", data)
        owner_start = 72 + header[6] * 180
        owners = data[owner_start:owner_start + header[4]*header[5]]
        start = owner_start + len(owners) + header[7]*16
        records = {}
        for i in range(header[8]):
            record = data[start+32*i:start+32*(i+1)]
            records[struct.unpack_from("<h", record)[0]] = struct.unpack_from("<h", record, 16)[0]
        assigned = []
        for force in index["forces"]:
            filename = vectors / (force["country"]+"-"+force["theatre"]+".svg")
            labels = {node.text for node in ET.parse(filename).getroot().iter() if node.tag.endswith("}text")}
            assert force["name"] in labels, (filename, force["name"])
            assert records[force["tiles"][0]] == force["commander"]
            for tile in force["tiles"]:
                assert owners[tile] == tags.index(force["country"]), (scenario, force["name"], tile)
                assigned.append(tile)
        assert sorted(assigned) == sorted(records) and len(records) == header[8]
    return {"boards": coverage, "sheets": len(atlas), "formations": len(index["forces"]), "units": len(records)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("vectors", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.assets, args.vectors), ensure_ascii=False, indent=2))
