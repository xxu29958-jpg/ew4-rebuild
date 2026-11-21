"""Additional 1805 urban and productive districts, placed after the opening armies."""
import csv
import math
import struct
from pathlib import Path

from world_overview import chart_point
from world_settlements import nearby_cell

DISTRICTS = Path(__file__).resolve().parents[1] / "assets_global/districts_1805.csv"
KINDS = {"city": 0, "workshop": 1, "stable": 2, "port": 3, "farm": 4}

# A city level controls both taxable income and local recruitment in the
# classic rules. Use the opening level to model the resources available to
# this command. Keep the historical population and location in the atlas.
FISCAL_DISTRICTS = (
    # Separate East India Company establishment and Canadian treasuries.
    ("gbr", 3, "加尔各答 马德拉斯 贝拿勒斯 巴特那 德里"),
    ("gbr", 2, "达卡 穆尔希达巴德 苏拉特 阿格拉 克塔克 坦贾武尔 巴雷利 蒂鲁吉拉伯利 魁北克 蒙特利尔 哈利法克斯"),
    # American treasuries had local charges and made transfers to other colonies.
    ("spa", 3, "墨西哥城 利马 哈瓦那 布宜诺斯艾利斯 波托西"),
    ("spa", 2, "普埃布拉 瓜纳华托 库斯科 瓜达拉哈拉 加拉加斯 基多 卡塔赫纳 梅里达 瓦哈卡 巴利亚多利德 圣菲波哥大 圣地亚哥 科恰班巴 拉巴斯 阿雷基帕 瓜亚基尔 萨卡特卡斯 危地马拉城 马尼拉"),
    ("por", 3, "里约热内卢 萨尔瓦多"),
    ("por", 2, "累西腓 欧鲁普雷图 贝伦 马拉尼昂的圣路易斯 圣保罗"),
    # Castle towns of the domains, distinct from Edo, Osaka, Kyoto and Nagasaki.
    ("jap", 2, "金泽 仙台 名古屋 鹿儿岛 和歌山 广岛 福冈 久保田 德岛 福井 冈山 姬路 熊本"),
    # Distant garrisons retained supplies locally. The major trade and tax
    # centres of China proper and European Russia keep their ordinary levels.
    ("chi", 1, "喀什噶尔 伊犁惠远 迪化"),
    ("rus", 2, "奥伦堡 托博尔斯克 托木斯克 伊尔库茨克"),
    ("tur", 2, "巴格达 巴士拉 摩苏尔 阿卡 约阿尼纳"),
    ("mhr", 2, "印多尔 乌贾因 马赫什瓦尔"),
)

# Smaller secondary catchments retain a level-two farm beside their principal granary.
SECONDARY_FARMS = {
    "图尔高农田", "萨萨里近郊农田", "莱比锡盆地农田", "马尔凯农田", "库尔德萨克农田",
    "豪兹平原农田", "谢利夫河谷农田", "伊萨尔河农庄",
}


def add_economic_districts(projection, width, height, tags, terrain, owners, buildings, armies,
                           site_owner, names, settlements, anchor, adjacent, ocean):
    with DISTRICTS.open(encoding="utf-8", newline="") as stream:
        districts = list(csv.DictReader(stream))
    used_names = set(names.values()) | {city["name"] for city in settlements}
    for district in districts:
        name = district["name"]
        if name in used_names:
            raise ValueError(f"Duplicate economic site: {name}")
        used_names.add(name)
        lon, lat = float(district["longitude"]), float(district["latitude"])
        owner = tags.index(district["country"])
        kind = KINDS[district["kind"]]
        # Shikoku has too few vacant land cells to fit all three domain seats.
        # Keep their true chart positions without placing them across the sea.
        if name in {"高知", "松山"}:
            settlements.append({"name": name, "tile": None, "owner": owner,
                                "population": int(district["population_1800"]), "capital": False,
                                "point": chart_point(lon, lat)})
            continue
        level = int(district["level"])
        if not 1 <= level <= {0: 6, 1: 4, 2: 3, 3: 3, 4: 3}[kind]:
            raise ValueError(f"Invalid production level at {name}")
        center = anchor(lon, lat)
        region = {center, *adjacent(center)}
        region.update(n for tile in tuple(region) for n in adjacent(tile))
        vacant = region.difference(buildings, armies)
        if kind == 3:
            choices = [t for t in vacant if t in ocean and owners[t] in (-1, owner) and
                       any(terrain[n] != 1 and owners[n] == owner for n in adjacent(t))]
        else:
            choices = [t for t in vacant if terrain[t] != 1 and owners[t] in (owner, -1)]
            if kind == 4:
                choices = [t for t in choices if terrain[t] != 9]
        # The campaign projection compresses some longitudes. Allow at most one
        # local hex width in these regions, capped at 225 km for a regional district.
        x = projection.lon_to_u(lon)
        degrees = abs(projection.u_to_lon(min(1, x + 1 / width)) - lon)
        width_km = degrees * 111 * math.cos(math.radians(lat))
        tile = nearby_cell(lon, lat, projection, width, height, choices, radius=2.15,
                           max_km=min(225, max(150, width_km)))
        # A dated city governs its own site even where the low-resolution
        # political raster puts the border on the wrong side of the city.
        # Never displace a settlement, field installation or starting unit.
        if tile is None and kind == 0:
            land = [t for t in vacant if terrain[t] != 1]
            tile = nearby_cell(lon, lat, projection, width, height, land,
                               radius=1.3, max_km=125)
        if tile is None:
            raise ValueError(f"No suitable local {district['kind']} tile for {name}")
        record = bytearray(16)
        struct.pack_into("<hhBBBBbbBb", record, 0, tile, -1, kind, level, 0, 1, -1, -1, 0, -1)
        buildings[tile] = record
        owners[tile] = site_owner[tile] = owner
        names[str(tile)] = name
        if kind == 0:
            settlements.append({"name": name, "tile": tile, "owner": owner, "capital": False,
                                "population": int(district["population_1800"]) if district["population_1800"] else None,
                                "point": chart_point(lon, lat), "sprite": "town_" + district["architecture"]})

    by_name = {name: int(tile) for tile, name in names.items()}
    for country, ceiling, cities in FISCAL_DISTRICTS:
        for city in cities.split():
            tile = by_name[city]
            record = buildings[tile]
            if record[4] != KINDS["city"] or site_owner[tile] != tags.index(country):
                raise ValueError(f"Fiscal district must be a city controlled by {country}: {city}")
            record[5] = min(record[5], ceiling)
