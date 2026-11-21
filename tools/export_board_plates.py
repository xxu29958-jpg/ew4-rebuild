"""Export the three finished battlefields as generalised, editable terrain vectors."""
import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from PIL import Image
import vtracer

BOARDS = {"world-1805": "global/relief", "europe": "relief/europe", "america": "relief/america"}


def compose(folder, divisor):
    index = json.loads((folder / "index.json").read_text(encoding="utf8"))
    width, height, step = (index[key] for key in ("width", "height", "step"))
    plate = Image.new("RGB", ((width+divisor-1)//divisor, (height+divisor-1)//divisor))
    for y in range(0, height, step):
        for x in range(0, width, step):
            with Image.open(folder / f"{x//step}-{y//step}.jpg") as image:
                size = tuple((n+divisor-1)//divisor for n in image.size)
                plate.paste(image.resize(size, Image.Resampling.LANCZOS), (x//divisor, y//divisor))
    return plate


def export(assets, destination):
    destination.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory() as temp:
        for name, path in BOARDS.items():
            plate = compose(assets / path, divisor=6)
            raster = Path(temp) / (name+".png")
            plate.save(raster)
            vtracer.convert_image_to_svg_py(
                str(raster), str(destination / (name+".svg")),
                colormode="color", hierarchical="stacked", mode="spline",
                filter_speckle=4, color_precision=6, layer_difference=12,
                corner_threshold=55, length_threshold=4.0, splice_threshold=42,
                max_iterations=10, path_precision=2,
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    export(args.assets, args.output)
