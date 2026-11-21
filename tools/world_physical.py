"""Natural Earth coastline polygons shared by the theatre charts and game boards."""
import gzip
import json
from pathlib import Path
from PIL import Image,ImageDraw

DATA=Path(__file__).resolve().parents[1]/"assets_global"

def shores():
    with gzip.open(DATA/"physical-shores.json.gz","rt",encoding="utf8") as source:
        return json.load(source)

def coast_mask(size,point):
    land=Image.new("L",size)
    pen=ImageDraw.Draw(land)
    for is_land,ring in shores():
        pen.polygon([point(lon,lat) for lon,lat in ring],fill=255 if is_land else 0)
    return land

