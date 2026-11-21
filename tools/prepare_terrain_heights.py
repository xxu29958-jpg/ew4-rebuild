"""Build the four-metre elevation master used by the three battlefields."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
from pathlib import Path
from urllib.request import urlopen

import numpy as np
from PIL import Image

ZOOM = 5
FIRST_ROW = 5
LAST_ROW = 23
TILE = 256
WIDTH = 1 << ZOOM


def fetch_terrarium(cache, position):
    x, y = position
    path = cache / f"{x}-{y}.png"
    if path.is_file():
        data = path.read_bytes()
    else:
        url = f"https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{ZOOM}/{x}/{y}.png"
        with urlopen(url, timeout=45) as response:
            data = response.read()
    with Image.open(BytesIO(data)) as tile:
        if tile.size != (TILE, TILE):
            raise ValueError(f"Invalid elevation tile {x}, {y}: {tile.size}")
        rgb = np.asarray(tile.convert("RGB"), dtype=np.int32)
    if not path.is_file():
        path.write_bytes(data)
    metres = rgb[:, :, 0] * 256 + rgb[:, :, 1] - 32768
    return x, y, np.clip(np.rint(metres / 4) + 3000, 0, 65535).astype("uint16")


def prepare(cache, output):
    cache.mkdir(exist_ok=True, parents=True)
    positions = [(x, y) for y in range(FIRST_ROW, LAST_ROW + 1) for x in range(WIDTH)]
    raster = np.empty(((LAST_ROW - FIRST_ROW + 1) * TILE, WIDTH * TILE), dtype=np.uint16)
    with ThreadPoolExecutor(max_workers=8) as pool:
        for x, y, elevation in pool.map(lambda position: fetch_terrarium(cache, position), positions):
            top = (y - FIRST_ROW) * TILE
            left = x * TILE
            raster[top:top + TILE, left:left + TILE] = elevation
    Image.fromarray(raster).save(output, optimize=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.cache, args.output)
