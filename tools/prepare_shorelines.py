"""Simplify Natural Earth 1:50m land and lakes into the shared coast mask."""
import argparse
import gzip
import json
from math import hypot
from pathlib import Path


def simplify(points, tolerance=.035):
    if len(points) < 3:
        return points
    ax, ay = points[0]
    bx, by = points[-1]
    dx, dy = bx-ax, by-ay
    length2 = dx*dx + dy*dy
    best = tolerance
    split = None
    for i, (x, y) in enumerate(points[1:-1], 1):
        fraction = ((x-ax)*dx + (y-ay)*dy)/length2 if length2 else 0
        t = min(1, max(0, fraction))
        distance = hypot(x-ax-t*dx, y-ay-t*dy)
        if distance > best:
            best, split = distance, i
    if split is None:
        return [points[0], points[-1]]
    return simplify(points[:split+1], tolerance)[:-1] + simplify(points[split:], tolerance)


def prepare(directory, destination):
    output = []
    for layer in ("land", "lakes"):
        source = directory / f"ne_50m_{layer}.geojson"
        data = json.loads(source.read_text(encoding="utf8"))
        for feature in data["features"]:
            geometry = feature["geometry"]
            polygons = geometry["coordinates"]
            if geometry["type"] == "Polygon":
                polygons = [polygons]
            elif geometry["type"] != "MultiPolygon":
                raise ValueError(f"Unexpected geometry in {source.name}")
            for polygon in polygons:
                for index, ring in enumerate(polygon):
                    line = simplify(ring)
                    if len(line) >= 4:
                        land = int((layer == "land") == (index == 0))
                        output.append([land, [[round(x, 3), round(y, 3)] for x, y in line]])
    payload = json.dumps(output, separators=(",", ":")).encode()
    destination.write_bytes(gzip.compress(payload, mtime=0))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    prepare(args.directory, args.destination)
