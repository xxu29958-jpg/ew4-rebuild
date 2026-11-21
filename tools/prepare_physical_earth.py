"""Prepare inland colour and a smooth coastal extension for displaced game coastlines."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter
from world_physical import coast_mask


def extend_over_water(colour, valid):
    # Average premultiplied colour independently of coverage. The pyramid
    # propagates the nearest basin's tones into missing areas without sampling
    # blue ocean pixels, repeating edge texels or forming Voronoi polygons.
    premultiplied = Image.fromarray(np.where(valid[:, :, None], colour, 0).astype("uint8"))
    coverage = Image.fromarray(valid.astype("uint8") * 255)
    levels = []
    while coverage.width > 1:
        levels.append((premultiplied, coverage))
        size = (max(1, coverage.width // 2), max(1, coverage.height // 2))
        premultiplied = premultiplied.resize(size, Image.Resampling.BOX)
        coverage = coverage.resize(size, Image.Resampling.BOX)
    result = Image.new("RGB", coverage.size, (158, 161, 128))
    for premultiplied, coverage in reversed(levels):
        previous = result.resize(coverage.size, Image.Resampling.BILINEAR)
        weight = np.asarray(coverage.filter(ImageFilter.GaussianBlur(1.25)), dtype=np.float32) / 255
        weighted = np.asarray(premultiplied.filter(ImageFilter.GaussianBlur(1.25)), dtype=np.float32)
        filled = weighted + np.asarray(previous) * (1 - weight[:, :, None])
        result = Image.fromarray(np.clip(filled, 0, 255).astype("uint8"))
    return Image.composite(Image.fromarray(colour), result, Image.fromarray(valid.astype("uint8") * 255))


def prepare(hypso, cover, destination):
    size = (8192, 4096)
    def scaled(path):
        with Image.open(path) as source:
            return np.asarray(source.convert("RGB").resize(size, Image.Resampling.LANCZOS))
    natural = scaled(cover)
    hypsometric = scaled(hypso)
    mask = coast_mask(size, lambda x, y: ((x + 180) * size[0] / 360, (90 - y) * size[1] / 180))
    inland = np.asarray(mask.filter(ImageFilter.MinFilter(3))) > 127
    # NE2 includes its own water layer. Keep it out near deltas and lakes where
    # the vector shoreline and the raster shoreline were generalised differently.
    inland &= (natural[:, :, 2].astype("i2") - natural[:, :, 1].astype("i2")) < 4
    tint = natural.astype(np.float32) * .70 + hypsometric.astype(np.float32) * .30
    colour = np.clip((tint - 180) * 1.13 + 170, 0, 255).astype("uint8")
    extend_over_water(colour, inland).save(destination, quality=94, subsampling=0, optimize=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hypso", type=Path)
    parser.add_argument("cover", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    prepare(args.hypso, args.cover, args.destination)
