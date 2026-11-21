"""Prepare traced production art. Run --render after editing an SVG (requires resvg-py and Pillow)."""
import argparse
import hashlib
import io
import json
import re
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT/"artwork/print"
MATERIALS = ("grass","sea","hills","woodland")
PREVIEWS = ("assets_global/cartography_materials.jpg","artwork/campaign_print.jpg","artwork/frontispiece.jpg")
SVG = "{http://www.w3.org/2000/svg}"
ANDROID_NS = "http://schemas.android.com/apk/res/android"
ATTR = "{"+ANDROID_NS+"}"


def digest_files():
    files = sorted(SOURCES.glob("*.svg")) + [ROOT/name for name in PREVIEWS]
    digests = {}
    for path in files:
        data = path.read_bytes()
        if path.suffix == ".svg":
            data = data.replace(b"\r\n", b"\n")
        digests[path.relative_to(ROOT).as_posix()] = hashlib.sha256(data).hexdigest()
    return digests


def verify_print():
    record = json.loads((SOURCES/"production.json").read_text(encoding="utf8"))
    if digest_files() != record:
        raise ValueError("Print plates changed. Rebuild with python tools/campaign_print_assets.py --render")


def render_print():
    from PIL import Image
    import resvg_py
    def render(name, width, height):
        svg = SOURCES/(name+".svg")
        png = resvg_py.svg_to_bytes(svg_path=str(svg),width=width,height=height)
        with Image.open(io.BytesIO(png)) as image:
            return image.convert("RGB")

    plates = Image.new("RGB",(1280,640))
    for index, name in enumerate(MATERIALS):
        plates.paste(render(name,640,320),(index%2*640,index//2*320))
    interface = Image.new("RGB",(1280,640))
    for row,name in enumerate(("binding","orders")):
        interface.paste(render(name,1280,320),(0,row*320))
    cover = render("frontispiece",1536,768)
    for image,path in zip((plates,interface,cover),PREVIEWS):
        image.save(ROOT/path,quality=92,subsampling=0,optimize=True)
    (SOURCES/"production.json").write_text(json.dumps(digest_files(),indent=2)+"\n",encoding="utf8")


def compile_towns(resources):
    """Convert the traced SVG path subset into native Android VectorDrawable resources."""
    ET.register_namespace("android",ANDROID_NS)
    directory = resources/"drawable"
    directory.mkdir(parents=True)
    translation = re.compile(r"translate\(\s*(-?[\d.]+)[ ,]+(-?[\d.]+)\s*\)")
    for source in sorted(SOURCES.glob("town_*.svg")):
        name = source.stem
        svg = ET.parse(source).getroot()
        w,h = svg.get("width"),svg.get("height")
        vector = ET.Element("vector",{ATTR+"width":w+"dp",ATTR+"height":h+"dp",
                            ATTR+"viewportWidth":w,ATTR+"viewportHeight":h})
        for node in svg:
            if node.tag == SVG+"title": continue
            if node.tag != SVG+"path" or set(node.attrib)-{"fill","d","transform"}:
                raise ValueError(f"Unsupported vector element in {name}.svg")
            if not node.attrib.get("d","").strip():
                raise ValueError(f"Empty Android drawing path in {source.name}")
            parent = vector
            if node.get("transform"):
                match = translation.fullmatch(node.get("transform"))
                if not match: raise ValueError(f"Unsupported town transform: {node.get('transform')}")
                dx,dy = match.groups()
                parent = ET.SubElement(vector,"group",{ATTR+"translateX":dx,ATTR+"translateY":dy})
            ET.SubElement(parent,"path",{ATTR+"pathData":node.attrib["d"],ATTR+"fillColor":node.attrib["fill"]})
        ET.ElementTree(vector).write(directory/(name+".xml"),encoding="utf-8",xml_declaration=True)


def trace_towns(source):
    from tempfile import TemporaryDirectory
    from PIL import Image
    from compile_field_plates import trace

    towns = sorted(SOURCES.glob("town_*.svg"))
    if len(towns) != 18:
        raise ValueError("The regional sheet expects the eighteen mapped town styles")
    verify_print()
    with TemporaryDirectory() as temp, Image.open(source) as sheet:
        out = Path(temp)
        for index, town in enumerate(towns):
            trace(sheet, index, out/town.name, out, rows=5, size=(192,192))
        for town in towns:
            town.write_bytes((out/town.name).read_bytes())
    (SOURCES/"production.json").write_text(json.dumps(digest_files(),indent=2)+"\n",encoding="utf8")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--render",action="store_true")
    parser.add_argument("--town-sheet",type=Path)
    arguments=parser.parse_args()
    if arguments.town_sheet: trace_towns(arguments.town_sheet)
    if arguments.render: render_print()
    verify_print()

