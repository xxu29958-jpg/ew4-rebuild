"""Trace the six original illustration sheets in the art pack to editable SVG masters."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

from PIL import Image, ImageFilter
import vtracer

SVG = "{http://www.w3.org/2000/svg}"
ET.register_namespace("", SVG[1:-1])

# Rectangles on the original transparent sheets, in pixels. A few eaves and
# leaves cross the cell boundaries of the nominal three-column layout.
SETTLEMENTS = {
    "settlements-1": [
        ("european", (70, 82, 485, 482)),
        ("stone_quay", (547, 164, 960, 480)),
        ("spanish_american", (1031, 120, 1474, 481)),
        ("indian", (63, 581, 487, 911)),
        ("qing", (537, 596, 967, 904)),
        ("russian", (1022, 555, 1473, 908)),
    ],
    "settlements-2": [
        ("edo", (34, 80, 485, 484)),
        ("joseon", (527, 130, 990, 481)),
        ("maritime_java", (1033, 90, 1508, 485)),
        ("vietnamese", (21, 576, 503, 928)),
        ("siamese", (527, 543, 999, 942)),
        ("tropical_quay", (1024, 562, 1517, 945)),
    ],
    "settlements-3": [
        ("ottoman", (16, 18, 488, 473)),
        ("maghreb", (521, 18, 1000, 473)),
        ("persian", (1026, 105, 1527, 479)),
        ("sahel", (11, 606, 497, 973)),
        ("georgian", (515, 561, 1005, 979)),
        ("south_indian", (1024, 577, 1526, 989)),
    ],
}


def trace_plate(picture, name, size, palette, speckle, output):
    image = picture.convert("RGBA").resize(size, Image.Resampling.LANCZOS)
    alpha = image.getchannel("A")
    ink = image.convert("RGB").filter(ImageFilter.MedianFilter(3))
    # Hidden RGB in transparent pixels would otherwise consume the town palette.
    matte = Image.new("RGB", size, "#685b46")
    matte.paste(ink, mask=alpha)
    indexed = matte.quantize(palette, dither=Image.Dither.NONE).convert("RGBA")
    if alpha.getextrema()[0] == 0:
        indexed.putalpha(alpha.point(lambda value: 255 if value > 108 else 0))
    raster = output.parent / "plate.png"
    indexed.save(raster)
    vector = output / (name + ".svg")
    vtracer.convert_image_to_svg_py(
        str(raster), str(vector), colormode="color", hierarchical="stacked", mode="spline",
        filter_speckle=speckle, color_precision=7, layer_difference=12, corner_threshold=55,
        length_threshold=4, max_iterations=8, splice_threshold=45, path_precision=1,
    )
    tree = ET.parse(vector)
    root = tree.getroot()
    root.set("viewBox", f"0 0 {size[0]} {size[1]}")
    title = ET.Element(SVG + "title")
    title.text = name
    root.insert(0, title)
    for path in root.findall(SVG + "path"):
        if not path.get("d", "").strip():
            root.remove(path)
    paths = root.findall(SVG + "path")
    if not paths or any("fill" not in path.attrib for path in paths):
        raise ValueError(f"Missing filled paths in {name}")
    tree.write(vector, encoding="utf-8", xml_declaration=True)


def trace_settlements(originals, output):
    for sheet_name, towns in SETTLEMENTS.items():
        with Image.open(originals / (sheet_name + ".png")) as sheet:
            if sheet.size != (1536, 1024) or "A" not in sheet.getbands():
                raise ValueError(f"Expected a transparent 1536 × 1024 sheet in {sheet_name}.png")
            for name, rectangle in towns:
                town = sheet.crop(rectangle)
                town.thumbnail((156, 156), Image.Resampling.LANCZOS)
                canvas = Image.new("RGBA", (160, 160))
                canvas.alpha_composite(town, ((160 - town.width) // 2, 157 - town.height))
                trace_plate(canvas, "town_" + name, canvas.size, 32, 3, output)


def trace_illustrations(originals, output):
    with Image.open(originals / "terrain.png") as terrain:
        width, height = terrain.size
        for index, name in enumerate(("grass", "sea", "hills", "woodland")):
            x = index % 2 * width // 2
            y = index // 2 * height // 2
            area = (x + 4, y + 4, x + width // 2 - 4, y + height // 2 - 4)
            trace_plate(terrain.crop(area), name, (512, 256), 13, 2, output)
    with Image.open(originals / "interface.png") as plates:
        width, height = plates.size
        binding = plates.crop((0, 0, width, height // 2 - 2))
        orders = plates.crop((0, height // 2 + 2, width, height))
        trace_plate(binding, "binding", (768, 192), 14, 3, output)
        trace_plate(orders, "orders", (896, 224), 18, 2, output)
    with Image.open(originals / "title.png") as cover:
        trace_plate(cover, "frontispiece", (1152, 576), 30, 3, output)


def trace_collection(originals, destination):
    if destination.exists():
        raise FileExistsError(f"Choose a new directory for traced drawings: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as temporary:
        output = Path(temporary) / "svg"
        output.mkdir()
        trace_settlements(originals, output)
        trace_illustrations(originals, output)
        output.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("originals", type=Path, help="The originals folder extracted from the illustration pack")
    parser.add_argument("destination", type=Path, help="New directory for the 25 SVG drawings")
    args = parser.parse_args()
    trace_collection(args.originals, args.destination)

