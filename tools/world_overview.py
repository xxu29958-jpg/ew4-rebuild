"""Print the country-selection chart in geographic coordinates, using the playable map as its source."""
import json
import math
from world_landscape import shade_chart
from world_print import printed_ink
from PIL import Image, ImageChops, ImageColor, ImageDraw, ImageFilter, ImageOps

from world_geography import FocalProjection
from world_national_openings import STARTS

SIZE = (2160, 975)
PIGMENTS = {
    "fra": "#7999a6", "gbr": "#c7a86f", "aus": "#c6b28d",
    "pru":"#70849e","tur":"#b97868","usa":"#60999e","por":"#a47d82",
    "swe":"#8caacb","chi":"#d7b04f","mhr":"#d18d54",
    "spa": "#c38d76", "rus": "#9da27c", "ned": "#c59a68",
}


PIGMENTS.update((s.tag,s.pigment) for s in STARTS)


def mercator_y(lat):
    return math.asinh(math.tan(math.radians(lat)))


NORTH = mercator_y(FocalProjection.LAT_MAX)
SOUTH = mercator_y(FocalProjection.LAT_MIN)


def chart_point(lon, lat):
    return [(lon + 180) / 360, (NORTH - mercator_y(lat)) / (NORTH - SOUTH)]


def geographic_mesh(size, projection):
    width, height = size
    columns = list(range(0, width, 12)) + [width]
    rows = list(range(0, height, 12)) + [height]
    us = [projection.lon_to_u(x / width * 360 - 180) * width for x in columns[:-1]] + [width]
    vs = []
    for y in rows:
        latitude = math.degrees(math.atan(math.sinh(NORTH - y / height * (NORTH - SOUTH))))
        vs.append(projection.lat_to_v(latitude) * height)
    mesh = []
    for j in range(len(rows)-1):
        for i in range(len(columns)-1):
            left, right, top, bottom = us[i], us[i+1], vs[j], vs[j+1]
            mesh.append(((columns[i], rows[j], columns[i+1], rows[j+1]),
                         (left, top, left, bottom, right, bottom, right, top)))
    return mesh


def render_overview(relief_file, destination, grid_size, owners, tags, projection):
    with Image.open(relief_file) as relief:
        # The source relief is in the old projection. Match it to the new playable
        # grid before applying owner masks and the final geographic chart transform.
        original=FocalProjection()
        sw,sh=relief.size
        xs=list(range(0,SIZE[0],24))+[SIZE[0]]
        ys=list(range(0,SIZE[1],16))+[SIZE[1]]
        us=[original.lon_to_u(projection.u_to_lon(x/SIZE[0]))*sw for x in xs[:-1]]+[sw]
        vs=[original.lat_to_v(projection.v_to_lat(y/SIZE[1]))*sh for y in ys]
        mesh=[((x,y,xs[i+1],ys[j+1]),(us[i],vs[j],us[i],vs[j+1],us[i+1],vs[j+1],us[i+1],vs[j]))
              for j,y in enumerate(ys[:-1]) for i,x in enumerate(xs[:-1])]
        elevation,moisture,coast,waterways=[layer.transform(SIZE,Image.Transform.MESH,mesh,Image.Resampling.BICUBIC)
                                            for layer in relief.split()]

    land = ImageOps.colorize(moisture, "#ead8b5", "#c5c5a6")
    # Keep each selectable country's ink wash in a separate cell on one small transparent sheet.
    cell = (576,260)
    highlight_sheet = Image.new("RGBA",(cell[0]*3,cell[1]*2))
    small_mesh = geographic_mesh(cell,projection)
    shore = coast.point(lambda v: max(0,min(255,(v-118)*14)))
    for index, tag in enumerate(tags):
        mask = Image.new("L", grid_size)
        mask.putdata([255 if value == index else 0 for value in owners])
        mask = mask.resize(SIZE, Image.Resampling.BILINEAR)
        mask = mask.point(lambda value: min(195, max(0, (value-72)*2)))
        land.paste(PIGMENTS[tag], (0,0,*SIZE), mask)
        territory = ImageChops.multiply(mask, shore).resize(cell, Image.Resampling.LANCZOS)
        territory = territory.transform(cell, Image.Transform.MESH, small_mesh, Image.Resampling.BICUBIC)
        border = ImageChops.subtract(territory,territory.filter(ImageFilter.MinFilter(3)))
        tint = Image.new("RGBA",cell,ImageColor.getrgb(PIGMENTS[tag])+(0,))
        tint.putalpha(territory.point(lambda value: value//3))
        outline = Image.new("RGBA",cell,(82,71,49,0))
        outline.putalpha(border.point(lambda value: min(105,round(value*.8))))
        tint.alpha_composite(outline)
        highlight_sheet.paste(tint,(index%3*cell[0],index//3*cell[1]))
    highlight_sheet.save(destination.with_name("territories.png"))
    relief = elevation.filter(ImageFilter.Kernel((3,3), [-1,-1,0,-1,0,1,0,1,1], scale=4, offset=128))
    land = ImageChops.add(land,relief.convert("RGB"),offset=-128)
    # Short parallel strokes give the higher ridges the same engraved treatment as coastlines.
    strokes = Image.new("L",SIZE)
    engraver = ImageDraw.Draw(strokes)
    for x in range(-SIZE[1],SIZE[0],7):
        engraver.line((x,0,x+SIZE[1],SIZE[1]),fill=85)
    upland = elevation.point(lambda value: max(0,min(200,(value-54)*3)))
    land.paste("#767864",(0,0,*SIZE),ImageChops.multiply(upland,strokes))
    land.paste("#838f85",(0,0,*SIZE),waterways.point(lambda v: max(0,v-150)))

    shelf = shore.filter(ImageFilter.GaussianBlur(9))
    sea = ImageOps.colorize(shelf,"#719496","#b2bcaa")
    for width,ink in [(9,"#93aaa3"), (5,"#c4cbb5"), (3,"#6f7d71")]:
        fringe = ImageChops.subtract(shore.filter(ImageFilter.MaxFilter(width)),shore)
        sea.paste(ink,(0,0,*SIZE),fringe)
    land = printed_ink(land,0,400,.54)
    sea = printed_ink(sea,1,560,.94)
    chart = Image.composite(land,sea,shore).transform(
        SIZE,Image.Transform.MESH,geographic_mesh(SIZE,projection),Image.Resampling.BICUBIC)
    chart = shade_chart(chart,NORTH,SOUTH)
    lines = ImageDraw.Draw(chart,"RGBA")
    with relief_file.with_name("chart_rivers.json").open(encoding="utf8") as stream:
        for reach in json.load(stream):
            points = [chart_point(lon,lat) for lon,lat in reach]
            lines.line([(u*SIZE[0],v*SIZE[1]) for u,v in points],fill=(68,109,116,145),width=1)
    for lon in range(-150,180,30):
        x = round(chart_point(lon,0)[0] * SIZE[0])
        lines.line((x,0,x,SIZE[1]),fill=(62,76,67,36),width=1)
    for lat in range(-45,71,15):
        y = round(chart_point(0,lat)[1] * SIZE[1])
        lines.line((0,y,SIZE[0],y),fill=(62,76,67,36),width=1)
    chart.save(destination)

