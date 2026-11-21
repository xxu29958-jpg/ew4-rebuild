"""Resolve open ground from measured relief and the campaign's farming districts."""
from pathlib import Path

import numpy as np
from PIL import Image
from scipy.spatial import cKDTree

from board_surface import elevation

STEPPES = Path(__file__).resolve().parents[1]/"assets_global/open-grasslands.png"


def refine_lowlands(terrain, projection, width, height, buildings):
    tiles = np.flatnonzero(np.isin(terrain, (3, 4, 5, 6, 8, 9)))
    fields = [tile for tile, record in buildings.items() if record[4] == 4]

    def coordinates(ids):
        rows, cols = np.divmod(ids, width)
        lon = [projection.u_to_lon((col + .5 * (row % 2)) / width) for col, row in zip(cols, rows)]
        lat = [projection.v_to_lat(row / (height - 1)) for row in rows]
        return np.asarray(lon), np.asarray(lat)

    def sphere(lon, lat):
        lon, lat = np.radians(lon), np.radians(lat)
        return np.column_stack((np.cos(lat)*np.cos(lon), np.cos(lat)*np.sin(lon), np.sin(lat)))

    lon, lat = coordinates(tiles)
    east = .24 / np.cos(np.radians(lat))
    samples = [elevation(lon + dx*east, lat + dy*.24) for dx in (-1, 0, 1) for dy in (-1, 0, 1)]
    relief = np.ptp(samples, axis=0)
    nearest_field = cKDTree(sphere(*coordinates(fields))).query(sphere(lon, lat))[0] * 6371
    with Image.open(STEPPES) as chart:
        pixels = np.asarray(chart)
        grassland = pixels[np.clip(((90-lat)*4).astype(int),0,719),((lon+180)*4).astype(int)%1440]
    for tile, span, level, km, open_range in zip(tiles, relief, samples[4], nearest_field, grassland):
        if level < 0 or span > (180 if open_range else 95) or level > (1900 if open_range else 900):
            continue
        # A low-relief sampled hill is open ground. For woodland require
        # additional evidence of an agricultural catchment within a day's ride.
        if open_range or terrain[tile] in (8, 9) or km <= 55:
            terrain[tile] = 0


def prepare(geography):
    """Extract named open grassland regions, retaining interior rings and excluding forested lowlands."""
    import json
    from PIL import Image, ImageDraw
    regions = {"PONTIC STEPPE", "KAZAKH STEPPE", "PAMPAS", "LLANOS", "GREAT PLAINS",
               "Serengeti Plains", "Masai Steppe", "Iwembere Steppe", "Llano Estacado"}
    chart = Image.new("L",(1440,720))
    paint = ImageDraw.Draw(chart)
    for feature in json.loads(geography.read_text(encoding="utf8"))["features"]:
        if feature["properties"]["NAME"] not in regions:
            continue
        geometry = feature["geometry"]
        parts = geometry["coordinates"] if geometry["type"] == "MultiPolygon" else [geometry["coordinates"]]
        for part in parts:
            for i,ring in enumerate(part):
                paint.polygon([(4*(lon+180),4*(90-lat)) for lon,lat in ring],fill=255 if i==0 else 0)
    chart.save(STEPPES,optimize=True)


if __name__ == "__main__":
    import argparse
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("geography",type=Path)
    prepare(cli.parse_args().geography)
