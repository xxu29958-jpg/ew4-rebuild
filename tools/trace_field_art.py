"""Prepare transparent field illustrations from the commissioned 4 by 4 contact sheet."""
import argparse
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory

import resvg_py
from PIL import Image
from compile_field_plates import trace
from settlement_footprint import soften_foundation

NAMES = ("citadel", "river_town", "hamlet", "harbour", "star_fort", "battery", "blockhouse",
         "trench", "farm", "forge", "stables", "bridge", "grove", "pines", "palms", "crag")

def render(directory):
    atlas = Image.new("RGBA", (1024, 1024))
    for index, name in enumerate(NAMES):
        source = directory/(name+".svg")
        pic = Image.open(BytesIO(resvg_py.svg_to_bytes(svg_path=str(source)))).convert("RGBA")
        pic.thumbnail((248, 248), Image.Resampling.LANCZOS)
        if index < 12:
            pic = soften_foundation(pic, open_ground=index in (2, 4, 5, 6, 7, 8, 9, 10),
                                    waterfront=index in (1, 3, 5, 11))
        row, col = divmod(index, 4)
        atlas.alpha_composite(pic, (256*col+(256-pic.width)//2, 256*row+250-pic.height))
    atlas.save(directory/"plates.png", optimize=True)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--source", type=Path)
    args = parser.parse_args()
    args.destination.mkdir(parents=True, exist_ok=True)
    if args.source:
        with TemporaryDirectory() as tmp, Image.open(args.source) as sheet:
            for i, name in enumerate(NAMES):
                trace(sheet, i, args.destination/(name+".svg"), Path(tmp), rows=4, size=(265,265), detached=i in (2, 8, 12, 13, 14))
    render(args.destination)

if __name__ == "__main__":
    main()

