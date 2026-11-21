"""Prepare fine relief for the large-scale classic boards and the Sunda archipelago."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
from pathlib import Path
import time
from urllib.error import URLError
from urllib.request import urlopen

import numpy as np
from PIL import Image
from scipy import ndimage

# Bounds are inclusive Web Mercator tile indices at zoom 7.
REGIONS = {"europe": (59, 78, 34, 51), "america": (28, 44, 42, 55), "sunda": (97, 106, 61, 68)}


def metres(cache, tile):
    x, y = tile
    path = cache / f"{x}-{y}.png"
    if path.exists():
        data = path.read_bytes()
    else:
        url = f"https://s3.amazonaws.com/elevation-tiles-prod/terrarium/7/{x}/{y}.png"
        for attempt in range(4):
            try:
                with urlopen(url, timeout=30) as response:
                    data = response.read()
                break
            except (URLError, TimeoutError):
                if attempt == 3:
                    raise
                time.sleep(attempt + 1)
    with Image.open(BytesIO(data)) as image:
        if image.size != (256, 256):
            raise ValueError(f"Invalid elevation tile {x}, {y}")
        rgb = np.asarray(image.convert("RGB"), dtype=np.float32)
    if not path.exists():
        path.write_bytes(data)
    return x, y, rgb[:, :, 0] * 256 + rgb[:, :, 1] + rgb[:, :, 2] / 256 - 32768


def prepare(cache, destination):
    cache.mkdir(parents=True, exist_ok=True)
    destination.mkdir(parents=True, exist_ok=True)
    for name, (west, east, north, south) in REGIONS.items():
        positions = [(x, y) for y in range(north, south + 1) for x in range(west, east + 1)]
        z = np.empty(((south-north+1)*256, (east-west+1)*256), dtype=np.float32)
        with ThreadPoolExecutor(max_workers=16) as pool:
            for x, y, height in pool.map(lambda tile: metres(cache, tile), positions):
                top, left = (y-north)*256, (x-west)*256
                z[top:top+256, left:left+256] = height
        lat = np.arctan(np.sinh(np.pi * (1 - 2 * (north * 256 + np.arange(z.shape[0])) / 32768)))
        spacing = (1223 * np.cos(lat))[:, None]
        dy, dx = np.gradient(z)
        shade = 41 * np.tanh(5 * (dx + dy) / spacing)
        # Keep only local ridges and drainage. The world field supplies large landforms.
        shade -= ndimage.gaussian_filter(shade, 3.5)
        shade *= np.clip(z / 28, 0, 1)
        encoded = np.round(128 + np.clip(shade, -48, 48) * 2).astype(np.uint8)
        Image.fromarray(encoded).save(destination / (name+".png"), optimize=True)
        print(name, len(positions), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    prepare(args.cache, args.destination)
