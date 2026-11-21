"""Export the playable edition's geographic selection chart as an editable SVG."""
import argparse
import json
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

from PIL import Image, ImageFilter
from world_overview import chart_point

SVG = "{http://www.w3.org/2000/svg}"
ET.register_namespace("", SVG[1:-1])


def element(parent, name, attributes=None, text=None):
    node = ET.SubElement(parent, SVG+name, attributes or {})
    node.text = text
    return node


def trace_underprint(overview, work):
    import vtracer
    prepared = work/"underprint.png"
    traced = work/"underprint.svg"
    with Image.open(overview) as source:
        chart = source.convert("RGB").resize((1728,780),Image.Resampling.LANCZOS)
    chart = chart.filter(ImageFilter.MedianFilter(3)).quantize(68,dither=Image.Dither.NONE)
    chart.convert("RGB").save(prepared)
    vtracer.convert_image_to_svg_py(str(prepared),str(traced),colormode="color",
        hierarchical="stacked",mode="spline",filter_speckle=3,color_precision=7,
        layer_difference=10,corner_threshold=52,length_threshold=4,max_iterations=7,
        splice_threshold=45,path_precision=1)
    return [path for path in ET.parse(traced).getroot().findall(SVG+"path")
            if path.get("d","").strip()]


def label_position(x, y, width, height, occupied):
    for dx,dy in ((6,3),(-6-width,3),(6,-7),(6,14)):
        left = x+dx
        top = y+dy-height
        box = (left-2,top-2,left+width+2,top+height+3)
        if box[0]<0 or box[1]<0 or box[2]>2160 or box[3]>975:
            continue
        if any(max(box[0],b[0])<min(box[2],b[2]) and max(box[1],b[1])<min(box[3],b[3])
               for b in occupied):
            continue
        occupied.append(box)
        return dx,dy
    return None


def add_city_labels(body,cities):
    group = element(body,"g",{"id":"cities"})
    occupied = []
    for index,city in enumerate(cities,1):
        u,v = city["point"]
        x,y = u*2160,v*975
        capital = city["capital"]
        tile = city["tile"]
        node = element(group,"g",{"id":f"city-{index}","data-name":city["name"],
            "data-battle-tile":str(tile) if tile is not None else "",
            "transform":f"translate({x:.2f} {y:.2f})"})
        element(node,"title",text=city["name"])
        element(node,"circle",{"r":"3.2" if capital else "2","fill":"#3a443b",
                               "stroke":"#f8ebca","stroke-width":".8"})
        if capital:
            element(node,"circle",{"r":"4.9","stroke":"#655540","fill":"none","stroke-width":"1"})
        font_size = 14 if capital else 12
        location = label_position(x,y,font_size*len(city["name"]),font_size,occupied)
        dx,dy = location or (6,3)
        attributes = {"x":str(dx),"y":str(dy),"font-size":str(font_size),"fill":"#273b34",
                      "stroke":"#eadfbe","stroke-width":"2.8","paint-order":"stroke"}
        if location is None:
            attributes["display"] = "none"
        element(node,"text",attributes,city["name"])


def export_chart(assets,destination):
    cities = json.loads((assets/"settlements.json").read_text(encoding="utf8"))
    svg = ET.Element(SVG+"svg",{"viewBox":"0 0 2160 1080","width":"2160","height":"1080",
                                "font-family":"Microsoft YaHei, Noto Sans CJK SC, sans-serif"})
    element(svg,"title",text="1805 世界征服 · 城镇地图")
    element(svg,"desc",text=f"本版选国地图含 {len(cities)} 个城镇。各城名称和战场格号见 cities 图层。")
    element(svg,"metadata",text="Urban data: Meredith Reba, Femke Reitsma and Karen C. Seto, "
            "Chandler Population Data, CC BY 4.0, https://doi.org/10.6084/m9.figshare.2059494. "
            "Selected, translated and adapted for this scenario. Natural Earth public domain "
            "relief and river geometry. Additional sources in HISTORICAL-CITIES-1805.md.")
    element(svg,"rect",{"width":"2160","height":"1080","fill":"#eadfc5"})
    element(svg,"text",{"x":"27","y":"49","font-size":"33","font-weight":"bold","fill":"#223f3d"},"1805　世界征服")
    element(svg,"text",{"x":"2130","y":"47","font-size":"22","text-anchor":"end","fill":"#53645a"},"城镇与港口")
    clip = element(element(svg,"defs"),"clipPath",{"id":"map-edge"})
    element(clip,"rect",{"width":"2160","height":"975"})
    body = element(svg,"g",{"transform":"translate(0 68)","clip-path":"url(#map-edge)"})
    underprint = element(body,"g",{"id":"engraved-terrain","transform":"scale(1.25)"})
    with tempfile.TemporaryDirectory() as temporary:
        underprint.extend(trace_underprint(assets/"overview.png",Path(temporary)))
    rivers = element(body,"g",{"id":"rivers","stroke":"#617f80","stroke-width":".85",
                               "stroke-opacity":".73","fill":"none"})
    river_source = Path(__file__).resolve().parents[1]/"assets_global/chart_rivers.json"
    for reach in json.loads(river_source.read_text(encoding="utf8")):
        points = [chart_point(lon,lat) for lon,lat in reach]
        line = "M"+" L".join(f"{u*2160:.1f} {v*975:.1f}" for u,v in points)
        element(rivers,"path",{"d":line})
    add_city_labels(body,cities)
    element(svg,"text",{"x":"27","y":"1068","font-size":"14","fill":"#4a5144"},
            "城址按经纬度标绘　·　设色为六国剧本控制范围　·　经济与人口分别计量")
    element(svg,"text",{"x":"2130","y":"1068","text-anchor":"end","font-size":"14","fill":"#4a5144"},
            "Natural Earth　/　Reba、Reitsma 与 Seto · CC BY 4.0")
    ET.ElementTree(svg).write(destination,encoding="utf-8",xml_declaration=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("global_assets",type=Path,help="Staged Android assets/global directory")
    parser.add_argument("destination",type=Path)
    options = parser.parse_args()
    export_chart(options.global_assets,options.destination)

