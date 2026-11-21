"""Trace the six generated relief subjects, then export their game-scale colour plate."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from PIL import Image
import io
import resvg_py
from trace_campaign_print import trace_plate

NAMES = ("alpine", "hills", "woodland", "jungle", "volcano", "desert")


def produce(original, directory):
    directory.mkdir(exist_ok=True, parents=True)
    atlas = Image.new("RGBA", (900, 440))
    with Image.open(original) as sheet, TemporaryDirectory() as temporary:
        sheet = sheet.convert("RGBA")
        for i, name in enumerate(NAMES):
            x = i % 3 * sheet.width // 3
            y = i // 3 * sheet.height // 2
            subject = sheet.crop((x, y, x + sheet.width // 3, y + sheet.height // 2))
            box = subject.getchannel("A").point(lambda a: 255 if a > 36 else 0).getbbox()
            if not box:
                raise ValueError(f"Missing relief subject {name}")
            subject = subject.crop(box)
            subject.thumbnail((294, 214), Image.Resampling.LANCZOS)
            plate = Image.new("RGBA", (300, 220))
            plate.alpha_composite(subject, ((300-subject.width)//2, 217-subject.height))
            stage = Path(temporary)/"svg"
            stage.mkdir(exist_ok=True)
            trace_plate(plate, name, plate.size, 48, 2, stage)
            vector = directory/(name+".svg")
            vector.write_bytes((stage/vector.name).read_bytes())
            pixels = resvg_py.svg_to_bytes(svg_path=str(vector), width=300, height=220)
            with Image.open(io.BytesIO(pixels)) as sprite:
                atlas.paste(sprite, (i%3*300, i//3*220))
    atlas.save(directory/"landforms.png", optimize=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    produce(args.original, args.destination)

