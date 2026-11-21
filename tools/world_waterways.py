"""Project the 1805 river chart onto shared, bidirectional movement edges."""
import gzip
import json
from math import ceil, floor, hypot
from pathlib import Path

CHART = Path(__file__).resolve().parents[1] / "assets_global/rivers-1805.json.gz"
# Each bridge is matched to an edge cut by its own river, before other rivers are merged.
CROSSINGS = {"Seine": (2.342, 48.857), "Thames": (-.087, 51.508),
             "Yongding": (116.215, 39.852)}
# Lower Huang He before the 1855 avulsion, generalized through dated towns and Qingkou.
OLD_HUANG = ((114.83,35.02),(115.38,34.80),(115.82,34.52),(116.35,34.52),
             (116.85,34.33),(117.19,34.27),(117.94,34.12),(118.28,33.96),
             (118.65,33.85),(119.03,33.62),(119.26,33.78),(119.70,34.22))


def prepare(medium, detailed):
    rivers = {}
    for file in (medium,detailed):
        for feature in json.loads(file.read_text(encoding="utf8"))["features"]:
            attrs = feature["properties"]
            name = attrs.get("name") or ""
            if file == detailed and name not in ("Yongding","Vltava"):
                continue
            lines = feature["geometry"]["coordinates"]
            if feature["geometry"]["type"] == "LineString":
                lines = [lines]
            for line in lines:
                if name == "Huang" and min(x for x,y in line)>114.8:
                    continue
                rivers.setdefault(name,[]).append([[round(x,3),round(y,3)] for x,y in line])
    rivers["Huang"].append(OLD_HUANG)
    raw = json.dumps(rivers,separators=(",",":"),sort_keys=True).encode("ascii")
    CHART.write_bytes(gzip.compress(raw,mtime=0))


def river_chart():
    return json.loads(gzip.decompress(CHART.read_bytes()))


def cross(a, b, c):
    return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])


def add_chart_rivers(projection, width, height, terrain, masks, bridges):
    surveyed = {tile for tile, mask in enumerate(masks) if mask}
    def point(lon,lat):
        return 4*width*projection.lon_to_u(lon),3*(height-1)*projection.lat_to_v(lat)

    def edges(line):
        for start,end in zip(line,line[1:]):
            if (min(start[1],end[1]) > projection.LAT_MAX or max(start[1],end[1]) < projection.LAT_MIN
                    or abs(start[0]-end[0]) > 180):
                continue
            a,b = point(*start),point(*end)
            for row in range(max(0,floor(min(a[1],b[1])/3)-1),min(height,ceil(max(a[1],b[1])/3)+2)):
                shift = row % 2
                for col in range(max(0,floor(min(a[0],b[0])/4)-2),min(width,ceil(max(a[0],b[0])/4)+2)):
                    tile = row*width+col
                    if terrain[tile]==1 or tile in surveyed:
                        continue
                    origin = (4*col+2*shift,3*row)
                    for side,(nx,ny) in enumerate(((col+1,row),(col+shift,row+1),(col+shift-1,row+1))):
                        if nx<0 or nx>=width or ny>=height:
                            continue
                        neighbor = ny*width+nx
                        if terrain[neighbor]==1 or neighbor in surveyed:
                            continue
                        dest = (4*nx+2*(ny%2),3*ny)
                        if cross(a,b,origin)*cross(a,b,dest)<0 and cross(origin,dest,a)*cross(origin,dest,b)<=0:
                            yield tile,side,neighbor,(origin[0]+dest[0])/2,(origin[1]+dest[1])/2

    for name,lines in river_chart().items():
        bridge = point(*CROSSINGS[name]) if name in CROSSINGS else None
        closest = None
        for line in lines:
            for tile,side,neighbor,x,y in edges(line):
                masks[tile] |= 1<<side
                masks[neighbor] |= 1<<((side+3)%6)
                if bridge:
                    edge = (hypot(x-bridge[0],y-bridge[1]),tile,side,neighbor)
                    if closest is None or edge < closest:
                        closest = edge
        if bridge:
            if not closest or closest[0] > 5:
                raise ValueError(f"No local two-bank crossing for {name} at {CROSSINGS[name]}")
            _,tile,side,neighbor = closest
            bridges[tile] |= 1<<side
            bridges[neighbor] |= 1<<((side+3)%6)


if __name__ == "__main__":
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("medium",type=Path,help="Natural Earth 1:50m rivers and lake centerlines GeoJSON")
    parser.add_argument("detailed",type=Path,help="Natural Earth 1:10m rivers and lake centerlines GeoJSON")
    args=parser.parse_args()
    prepare(args.medium,args.detailed)
