"""Compile a tactical conquest into the same scenario/map records as classic play."""
from collections import deque
from PIL import ImageColor
from world_overview import PIGMENTS, chart_point, render_overview
from world_coast import render_coast
from world_operations import build_operations
from board_surface import render_surface
import numpy as np
from pathlib import Path
import json
import shutil
import struct
import zlib
import xml.etree.ElementTree as ET

from world_settlements import RENAMED, apply_settlements
from world_formations import deploy_formations
from world_economy import SECONDARY_FARMS, add_economic_districts
import world_regional_powers as regional
from world_precipitation import refine_dry_terrain
from world_lowlands import refine_lowlands
from world_geography import FocalProjection
from world_national_openings import BORDER_COMMANDS, STARTS
from world_sovereignty import administration
from world_tactical_1805 import COUNTRIES, DEPLOYMENTS, FARM_DISTRICTS, OBJECTIVES, SITES

SCENARIO = "world1805-v3.btl"
THEATER_SCENARIO = "world1805-theater.btl"
WIDTH, HEIGHT = 216, 150
# Existing geography raster -> original terrain definition (including forest variants).
TERRAIN = (0, 1, 9, 6, 8, 7, 3, 4, 5, 2)
TAGS = [tag for tag, *_ in COUNTRIES]


def adjacent(tile):
    x, y = tile % WIDTH, tile // WIDTH
    shift = y % 2
    for dx, dy in ((1, 0), (shift, 1), (shift-1, 1), (-1, 0), (shift-1, -1), (shift, -1)):
        if 0 <= x+dx < WIDTH and 0 <= y+dy < HEIGHT:
            yield (y+dy)*WIDTH+x+dx


def ocean_tiles(terrain):
    remaining={i for i,kind in enumerate(terrain) if kind==1}
    largest=set()
    while remaining:
        origin=remaining.pop()
        body={origin}
        pending=deque([origin])
        while pending:
            for neighbor in adjacent(pending.popleft()):
                if neighbor in remaining:
                    remaining.remove(neighbor)
                    body.add(neighbor)
                    pending.append(neighbor)
        if len(body)>len(largest):largest=body
    return largest


def sample_world(source,projection):
    data = source.read_bytes()
    version, width, height = struct.unpack_from("<3I", data, 4)
    if data[:4] != b"EWG3" or version != 1 or zlib.crc32(data[:-4]) != struct.unpack_from("<I",data,len(data)-4)[0]:
        raise ValueError("Invalid world geography input")
    cells = memoryview(data)[-4-width*height*16:-4]
    terrain, owners = [], []
    original=FocalProjection()
    longitude_columns=[[original.lon_to_u(projection.u_to_lon((col+.5*parity)/WIDTH))*width
                        for col in range(WIDTH)] for parity in (0,1)]
    longitudes=[[projection.u_to_lon((col+.5*parity)/WIDTH) for col in range(WIDTH)] for parity in (0,1)]
    for row in range(HEIGHT):
        latitude=projection.v_to_lat(row/(HEIGHT-1))
        source_y=round(original.lat_to_v(latitude)*(height-1))
        for col in range(WIDTH):
            source_x = round(longitude_columns[row%2][col] - .5*(source_y%2)) % width
            offset = 16*(source_y*width + source_x)
            kind = TERRAIN[cells[offset]]
            country = administration(struct.unpack_from("<h",cells,offset+8)[0],longitudes[row%2][col],latitude)
            terrain.append(kind)
            owners.append(TAGS.index(country) if kind != 1 and country else -1)
    refine_dry_terrain(terrain,projection,WIDTH,HEIGHT)
    return terrain, owners


def original_countries(source):
    records = {}
    for filename in ("conquest3.btl","conquest2.btl","conquest1.btl","conquest4.btl","conquest5.btl","conquest6.btl"):
        data = (source/filename).read_bytes()
        count = struct.unpack_from("<i",data,24)[0]
        for index in range(count):
            record = bytearray(data[72+index*180:72+(index+1)*180])
            records.setdefault(record[24:40].split(b"\0")[0].decode(),record)
    for tag in TAGS:
        if tag in records:continue
        record=records["pru"].copy()
        # The classic country record supplies the binary layout and unit
        # profile. A new government starts at the standard fiscal rate.
        struct.pack_into("<f", record, 56, 1.0)
        for offset,value in ((24,tag),(40,"others")):
            record[offset:offset+16]=value.encode().ljust(16,b"\0")
        records[tag]=record
    return records


def compile_world(source, geography, target, *, theater=False, render=True):
    scenario = THEATER_SCENARIO if theater else SCENARIO
    projection = FocalProjection.theater_1805() if theater else FocalProjection(campaign=True)
    terrain, owners = sample_world(geography,projection)
    def anchor(lon, lat):
        x, y = projection.to_hex(lon, lat, WIDTH, HEIGHT)
        return y*WIDTH+x

    # Islands narrower than a tactical hex still need a real landfall.
    for lon, lat in ((57.5,-20.16),(-76.8,18),(-82.37,23.11),(-66.1,18.46),(100.33,5.41),
                     (106.82,-6.17),(109,-7),(112.74,-7.25),(-43.17,-22.91),(-38.50,-12.97)):
        terrain[anchor(lon, lat)] = 0
    # Trace navigable straits in longitude and latitude at this board's scale.
    def waterway(points):
        for a,b in zip(points,points[1:]):
            for i in range(33):
                t=i/32
                terrain[anchor(a[0]+t*(b[0]-a[0]),a[1]+t*(b[1]-a[1]))]=1
    waterway([(10.8,57.7),(11.8,56.3),(12.65,55.9),(12.75,55.55),(13.0,55.25),(14.1,54.9)])
    waterway([(22.0,59.6),(24.3,59.75),(27.1,59.95),(29.7,60.0)])
    waterway([(24.8,38.4),(25.6,39.7),(26.2,40.05),(26.73,40.4),(28.2,40.75),(29.0,41.0),(29.14,41.22),(29.9,41.7)])
    ocean = ocean_tiles(terrain)
    def place(lon, lat, accepts):
        start = anchor(lon, lat)
        visited = {start}
        frontier = [start]
        for distance in range(5):
            for tile in frontier:
                if accepts(tile):
                    return tile
            upcoming = []
            for tile in frontier:
                for neighbor in adjacent(tile):
                    if neighbor not in visited:
                        visited.add(neighbor)
                        upcoming.append(neighbor)
            frontier = upcoming
        raise ValueError(f"No suitable tactical tile near {lon}, {lat}")

    buildings, names, site_owner = {}, {}, {}
    for tag, name, lon, lat, kind, level, capital in SITES:
        def suitable(tile):
            if tile in buildings:
                return False
            if kind == 3:
                return tile in ocean and any(terrain[n] != 1 for n in adjacent(tile))
            return terrain[tile] != 1
        tile = place(lon, lat, suitable)
        owner = TAGS.index(tag)
        owners[tile] = site_owner[tile] = owner
        names[str(tile)] = name
        record = bytearray(16)
        struct.pack_into("<hhBBBBbbBb", record, 0, tile, -1, kind, level, 0, 1, capital, -1, 0, -1)
        buildings[tile] = record
    for tile, owner in site_owner.items():
        for neighbor in adjacent(tile):
            if terrain[neighbor] != 1 and owners[neighbor] == -1:
                owners[neighbor] = owner

    records = original_countries(source)
    countries, colors = [], []
    for tag, group, resources, briefing in COUNTRIES:
        country = records[tag]
        struct.pack_into("<6i", country, 0, *resources, 1, group, 2)
        # Standard US rate for this world scenario; Qing remittances leave
        # more of the provincial economy outside the field treasury.
        if tag in ("chi", "usa"):
            struct.pack_into("<f", country, 56, 0.85 if tag == "chi" else 1.0)
        countries.append(country)
        colors.append([*ImageColor.getrgb(PIGMENTS[tag]),108])
    armies, focus, roster = deploy_formations(source,countries,TAGS,DEPLOYMENTS,terrain,ocean,owners,site_owner,place)
    # A narrow river borders the Rhineland. Strasbourg is its prepared crossing.
    # Both banks carry the same edge so approach direction never changes the tariff.
    rivers = [0] * len(terrain)
    bridges = [0] * len(terrain)
    crossing = next(int(tile) for tile, name in names.items() if name == "斯特拉斯堡")
    west_bank = crossing % WIDTH + .5 * ((crossing // WIDTH) % 2) + .45
    mainz_row=anchor(8.27,50.0)//WIDTH
    for y in range(mainz_row-1, crossing//WIDTH+3):
        for x in range(crossing%WIDTH-2, crossing%WIDTH+2):
            tile = y*WIDTH+x
            if terrain[tile] == 1 or x+.5*(y%2) > west_bank:
                continue
            for direction, neighbor in enumerate(adjacent(tile)):
                nx, ny = neighbor%WIDTH, neighbor//WIDTH
                if terrain[neighbor] == 1 or nx+.5*(ny%2) <= west_bank:
                    continue
                opposite = (direction+3)%6
                rivers[tile] |= 1 << direction
                rivers[neighbor] |= 1 << opposite
                if tile == crossing and direction == 0:
                    bridges[tile] |= 1 << direction
                    bridges[neighbor] |= 1 << opposite
    def apply_bridges():
        for tile,mask in enumerate(bridges):
            if not mask: continue
            if tile not in buildings:
                overlay=bytearray(16)
                struct.pack_into("<hhBBBBbbBb",overlay,0,tile,-1,255,0,0,0,-1,-1,0,-1)
                buildings[tile]=overlay
            buildings[tile][12]=mask

    def scenario_prefix():
        header = struct.pack("<18i",2,3205 if theater else 1805,0,0,WIDTH,HEIGHT,len(countries),len(buildings),len(armies),
                             0,0,0,180,0,0,1,0,0)
        return header + b"".join(countries) + bytes(o % 256 for o in owners)

    settlements = apply_settlements(projection,WIDTH,HEIGHT,TAGS,SITES,terrain,owners,buildings,
                                    names,site_owner,armies,anchor,adjacent,ocean)
    listed={city["name"]:city for city in settlements}
    for state in STARTS:
        owner=TAGS.index(state.tag)
        for index,(name,lon,lat) in enumerate(state.towns):
            city=listed.get(name)
            if city is not None and city["tile"] is not None:
                tile=city["tile"]
                if city["owner"]!=owner:raise ValueError(f"Lost ownership of {name}")
                continue
            tile=place(lon,lat,lambda t:terrain[t]!=1 and t not in buildings and t not in armies)
            record=bytearray(16)
            struct.pack_into("<hhBBBBbbBb",record,0,tile,-1,0,4 if index==0 else 3,0,1,-1,-1,0,-1)
            buildings[tile]=record
            owners[tile]=site_owner[tile]=owner
            names[str(tile)]=name
            if city is None:
                city={"name":name,"point":chart_point(lon,lat),"population":0}
                settlements.append(city)
            city.update(tile=tile,owner=owner,capital=index==0,sprite="town_"+state.architecture)
            for n in adjacent(tile):
                if terrain[n]!=1 and owners[n]<0 and n not in armies and n not in buildings:owners[n]=owner
    for tag,label,lon,lat in FARM_DISTRICTS:
        owner=TAGS.index(tag)
        def farmland(tile):
            return (terrain[tile] not in (1,9) and tile not in buildings and tile not in armies
                    and owners[tile] in (-1,owner))
        tile=place(lon,lat,farmland)
        fields=bytearray(16)
        level = 2 if label in SECONDARY_FARMS else 3
        struct.pack_into("<hhBBBBbbBb",fields,0,tile,-1,4,level,0,1,-1,-1,0,-1)
        buildings[tile]=fields
        terrain[tile]=0
        owners[tile]=site_owner[tile]=owner
        names[str(tile)]=label
    extra_orders = dict(regional.DEPLOYMENTS, **regional.REINFORCEMENTS)
    extra_orders.update((s.tag,s.formation) for s in STARTS)
    for tag,_,_,_,detachment in BORDER_COMMANDS:
        extra_orders[tag]=(*extra_orders.get(tag,()),*detachment)
    _, extra_focus, extra_roster = deploy_formations(source,countries,TAGS,extra_orders,terrain,ocean,owners,site_owner,place,armies)
    for tag, tiles in extra_roster.items():
        roster[tag].extend(tiles)
    for owner,tile in extra_focus.items():
        focus.setdefault(owner,tile)
    formations = b"".join(armies.values())
    starts = [{"label":briefing,"tile":focus[i],"country":tag} for i,(tag,_,_,briefing) in enumerate(COUNTRIES)]
    from danube_crossings import add_crossings
    mainz_crossing=add_crossings(projection,WIDTH,HEIGHT,terrain,rivers,bridges)
    from world_waterways import add_chart_rivers
    add_chart_rivers(projection,WIDTH,HEIGHT,terrain,rivers,bridges)
    if theater:
        from theater_depth_layout import add_theater_crossings, add_theater_depth_sites
        add_theater_crossings(projection,WIDTH,HEIGHT,terrain,rivers,bridges)
    apply_bridges()
    add_economic_districts(projection, WIDTH, HEIGHT, TAGS, terrain, owners, buildings, armies,
                           site_owner, names, settlements, anchor, adjacent, ocean)
    if theater:
        add_theater_depth_sites(projection, WIDTH, HEIGHT, TAGS, terrain, owners, buildings, armies,
                                site_owner, names, settlements, anchor, adjacent)
    refine_lowlands(terrain, projection, WIDTH, HEIGHT, buildings)
    directory = target/("theater" if theater else "global")
    directory.mkdir()
    from operation_theatres import THEATRES
    centers = [anchor(lon, lat) for _, lon, lat, _ in THEATRES.values()]
    (directory/"command-centers.txt").write_text(" ".join(map(str, centers))+"\n",encoding="ascii")
    if theater:
        from operation_theatres import HOME, CORPS
        sectors = list(THEATRES)
        commands = [" ".join(str(sectors.index(home)) for home in HOME)]
        for country, tag in enumerate(TAGS):
            assigned = set()
            for _, region, _, members, _ in CORPS[tag]:
                for member in members:
                    tile = roster[tag][member]
                    if tile in assigned:
                        raise ValueError(f"Duplicate opening command at {tile}")
                    assigned.add(tile)
                    commands.append(f"{country} {tile} {sectors.index(region)}")
            if assigned != set(roster[tag]):
                raise ValueError(f"Incomplete command roster for {tag}")
        (directory/"command-roster.txt").write_text("\n".join(commands)+"\n", encoding="ascii")
    if render:
        render_overview(geography.with_name("global_relief_768x384.png"),directory/"overview.png",
                    (WIDTH,HEIGHT),owners,TAGS,projection)
        render_coast(directory/"coast.png", WIDTH, HEIGHT, terrain)
    shutil.copyfile(Path(__file__).resolve().parents[1]/"docs/HISTORICAL-CITIES-1805.md", directory/"map-credits.txt")
    prefix = scenario_prefix()
    (directory/"settlements.json").write_text(json.dumps(settlements,ensure_ascii=False),encoding="utf8")
    exact_points = {city["name"]:city["point"] for city in settlements}
    site_ids = {name:int(tile) for tile, name in names.items()}
    def marker(tile):
        u = (tile%WIDTH + .5*(tile//WIDTH%2))/WIDTH
        v = (tile//WIDTH)/(HEIGHT-1)
        return chart_point(projection.u_to_lon(u),projection.v_to_lat(v))

    if render:
        build_operations(directory,roster,armies,marker,site_ids,exact_points,WIDTH*HEIGHT)
    for player, tag in enumerate(TAGS):
        if theater:
            starts[player]["commandName"] = THEATRES[HOME[player]][0]
        starts[player]["focus"] = marker(focus[player])
        starts[player]["commander"] = struct.unpack_from("<h",armies[focus[player]],16)[0]
        starts[player]["cities"] = sum(buildings[t][4] == 0 for t, owner in site_owner.items() if owner == player)
        starts[player]["reserves"] = list(COUNTRIES[player][2])
        starts[player]["sites"] = [marker(tile) for tile,owner in site_owner.items() if owner == player]
        defend, capture = [[RENAMED.get(name,name) for name in group] for group in OBJECTIVES[tag]]
        starts[player]["seas"] = [[name,*chart_point(lon,lat)]
                                 for name,lon,lat in (("大西洋",-23,-18),("印度洋",72,-25),
                                                      ("太平洋",-129,-16))]
        starts[player]["objectives"] = [{"name": name, "tile": site_ids[name], "point": exact_points.get(name,marker(site_ids[name])), "defend": name in defend}
                                       for name in (*defend, *capture)]
        flags = {site_ids[name] for name in (*defend, *capture)}
        group = COUNTRIES[player][1]
        for name in (*defend, *capture):
            allegiance = COUNTRIES[site_owner[site_ids[name]]][1]
            if (allegiance == group) != (name in defend):
                raise ValueError(f"{tag} has an objective with incorrect allegiance at {name}")
        for tile, record in buildings.items():
            record[10] = int(tile in flags)
        path = target/scenario if player == 0 else directory/f"1805-{player}.btl"
        path.write_bytes(prefix + b"".join(buildings.values()) + formations)
        starts[player]["mission"] = "守住" + "、".join(defend) + "，夺取" + "、".join(capture) + "。"
    visual_cells = []
    map_bytes = bytearray(struct.pack("<4I",0x45415359,1,WIDTH,HEIGHT))
    variants = [len(group) for group in ET.parse(source/"def_mapterrain.xml").getroot()]
    navigable = ocean_tiles(terrain)
    for tile, kind in enumerate(terrain):
        # Forest density in the classic loader depends on the secondary layer.
        secondary = 0 if 2 <= kind <= 6 else 11
        variant = ((tile*2654435761) >> 15) % variants[kind]
        cell = [kind,variant,0,0,secondary,0,0,0]
        visual_cells.append(cell + [rivers[tile], bridges[tile]])
        sea_barriers = 63 if kind == 1 and tile not in navigable else 0
        map_bytes.extend(bytes(cell + [rivers[tile],sea_barriers,0,0]))
    records = np.asarray(visual_cells,dtype=np.uint8).reshape(HEIGHT,WIDTH,10)
    if render:
        render_surface(directory/"relief",records[:,:,0],records[:,:,8],records,source/"def_mapterrain.xml",
                   directory/"landscape.png",projection=projection,excluded_tiles=set(buildings.keys()))
    (directory/"world1805.bin").write_bytes(map_bytes)
    (directory/"opening.json").write_text(json.dumps(starts,ensure_ascii=False),encoding="utf8")
    images = {str(city["tile"]):city["sprite"] for city in settlements if "sprite" in city}
    for name in ("哈瓦那港","法兰西岛港","巴达维亚港区"):
        images[str(site_ids[name])] = "town_tropical_quay"
    return {"maps": {scenario if theater else str(WIDTH): {"id":3205 if theater else 1805,"height":0,"columns":0,"indices":[],"cells":visual_cells,"mainzBridge":mainz_crossing}},
            "settlementArt": {scenario:images},
            "areaNames": {scenario:names},
            "countryFlags": {scenario:TAGS},
            "countryColors": {scenario:colors}}

