"""Compile documented historical cities into both the atlas and the playable hex board."""
import csv
import math
import struct
from pathlib import Path

from world_regional_powers import CITY_OWNERS, INDEPENDENT
from world_national_openings import STARTS
from world_overview import chart_point

CATALOG = Path(__file__).resolve().parents[1] / "assets_global/settlements_1805.csv"
RENAMED = {"卢瓦尔河谷":"图尔", "安达卢西亚":"科尔多瓦", "黑土地带":"库尔斯克",
           "爪哇港":"巴达维亚港区", "槟榔屿":"乔治市", "匈牙利平原":"佩斯周边农田"}
# A separate sea-side action tile represents the harbour of the adjacent urban centre.
HARBOUR_DISTRICTS = {"哈瓦那港","法兰西岛港","巴达维亚港区"}
RURAL = {"佩斯周边农田","爪哇稻田"}


def nearby_cell(lon, lat, projection, width, height, candidates, *, radius=1.12, max_km=150):
    u, v = projection.lon_to_u(lon)*width, projection.lat_to_v(lat)*(height-1)
    ranked = []
    for tile in candidates:
        row, col = divmod(tile,width)
        x = col + .5*(row%2)
        offset = (x-u)**2 + ((row-v)*.87)**2
        dx = (projection.u_to_lon(x/width)-lon)*math.cos(math.radians(lat))
        dy = projection.v_to_lat(row/(height-1))-lat
        km = math.hypot(dx,dy)*111
        if offset <= radius**2 and km <= max_km:
            ranked.append((km,offset,tile))
    return min(ranked)[2] if ranked else None


def apply_settlements(projection, width, height, tags, original, terrain, owners, buildings,
                      names, site_owner, armies, anchor, adjacent, ocean):
    with CATALOG.open(encoding="utf8",newline="") as stream:
        records = list(csv.DictReader(stream))
    if len({item["name"] for item in records}) != len(records):
        raise ValueError("Duplicate historical city")
    old_tiles = {str(name):int(tile) for tile,name in names.items()}
    atlas = {}
    for tag,name,lon,lat,kind,level,capital in original:
        tile = old_tiles[name]
        name = RENAMED.get(name,name)
        names[str(tile)] = name
        if name in {"图尔","科尔多瓦","库尔斯克"}:
            buildings[tile][4] = 0
        if name in HARBOUR_DISTRICTS or name in RURAL:
            continue
        atlas[name] = {"name":name,"point":chart_point(lon,lat),"tile":tile,"owner":tags.index(tag),
                       "population":0,"capital":capital >= 0 and name not in {"莫斯科","阿姆斯特丹"}}
    # The older scenario assigned Russia's capital to Moscow. Its garrison stays in place.
    for former in ("莫斯科","阿姆斯特丹"):
        buildings[old_tiles[former]][8] = 255
    capitals = {"圣彼得堡":9,"海牙":2,"柏林":8,"君士坦丁堡":10,"斯德哥尔摩":-1,"北京":-1,"里斯本":-1}
    ports = {"韦拉克鲁斯","阿卡普尔科","三宝垄","利物浦","孟买","的里雅斯特","瓦莱塔","科伦坡"}
    governments=dict(CITY_OWNERS)
    for state in STARTS:
        governments.update((n,state.tag) for n,_,_ in state.towns)
    records.sort(key=lambda a:(a["name"] not in capitals,a["name"] not in ports,-int(a["population_1800"] or 0),a["name"]))
    for item in records:
        name, tag = item["name"], item["scenario_control"]
        lon,lat = float(item["longitude"]),float(item["latitude"])
        population = int(item["population_1800"] or 0)
        if name in atlas:
            atlas[name].update(point=chart_point(lon,lat),population=population)
            continue
        tag = governments.get(name,tag)
        owner = tags.index(tag) if tag in tags else -1
        if tag == "existing":
            raise ValueError(f"Missing original city {name}")
        start = anchor(lon,lat)
        possible = [t for t in (start,*adjacent(start)) if t not in buildings and t not in armies]
        kind = 0
        tile = None
        if name in ports:
            coastal_search={start,*adjacent(start)}
            coastal_search.update(n for t in tuple(coastal_search) for n in adjacent(t))
            water = [t for t in sorted(coastal_search) if t not in buildings and t not in armies
                     and t in ocean and any(terrain[n] != 1 for n in adjacent(t))]
            tile = nearby_cell(lon,lat,projection,width,height,water,radius=2.12)
            if tile is not None: kind = 3
        if tile is None:
            tile = nearby_cell(lon,lat,projection,width,height,[t for t in possible if terrain[t] != 1])
        capital = name in capitals
        if capital and tile is None:
            raise ValueError(f"No land tile for capital {name}")
        if tile is not None:
            if tag=="other" and name not in INDEPENDENT and terrain[tile]!=1:
                owner=owners[tile]
            level = 1 + sum(population >= threshold for threshold in (20000,50000,100000,250000))
            level = min(3,max(2,level)) if kind==3 else max(4 if capital else 1,level)
            record = bytearray(16)
            struct.pack_into("<hhBBBBbbBb",record,0,tile,-1,kind,level,0,1,capitals.get(name,-1),-1,0,-1)
            buildings[tile] = record
            owners[tile] = site_owner[tile] = owner
            names[str(tile)] = name
        atlas[name] = {"name":name,"point":chart_point(lon,lat),"tile":tile,"owner":owner,
                       "population":population,"capital":capital}
    drawings = Path(__file__).resolve().parents[1]/"artwork/print"
    for item in records:
        city = atlas[item["name"]]
        tile = city["tile"]
        if tile is None or city["capital"] or buildings[tile][4] not in (0,3):
            continue
        style = item["architecture"].replace("-","_")
        if buildings[tile][4] == 0 and style == "stone_quay":
            style = "european"
        if not (drawings/("town_"+style+".svg")).is_file():
            raise ValueError(f"Missing town drawing for {item['name']}: {style}")
        city["sprite"] = "town_"+style
    return sorted(atlas.values(),key=lambda city:(not city["capital"],-city["population"],city["name"]))

