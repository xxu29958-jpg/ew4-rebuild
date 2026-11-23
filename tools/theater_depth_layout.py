"""Regional map depth layout (non-Danube crossings & tactical depth towns) for world1805-theater.btl only."""
from __future__ import annotations

from collections import deque
import math
import struct

from world_overview import chart_point

# Major historical river crossings added outside Upper Danube for multi-theater flow (V3.2 §3.1).
THEATER_CROSSINGS: tuple[tuple[str, float, float], ...] = (
    ("Ebro-Zaragoza", -0.89, 41.65),
    ("Tagus-Toledo", -4.02, 39.86),
    ("Po-Piacenza", 9.69, 45.05),
    ("Po-Ferrara", 11.40, 44.92),
    ("Elbe-Dresden", 13.74, 51.05),
    ("Vistula-Warsaw", 21.01, 52.23),
    ("Vistula-Thorn", 18.61, 53.01),
    ("Dnipro-Kiev", 30.52, 50.45),
    ("Dnipro-Smolensk", 32.05, 54.78),
    ("Nile-Cairo", 31.25, 30.06),
    ("Tigris-Baghdad", 44.40, 33.34),
    ("Indus-Attock", 72.24, 33.89),
    ("Sutlej-Ludhiana", 75.85, 30.90),
    ("Ganges-Allahabad", 81.85, 25.43),
    ("Narmada-Hoshangabad", 77.72, 22.75),
    ("Godavari-Nanded", 77.32, 19.15),
    ("Irrawaddy-Prome", 95.22, 18.82),
    ("ChaoPhraya-Ayutthaya", 100.57, 14.35),
    ("Mekong-PhnomPenh", 104.92, 11.56),
    ("Yangtze-Wuchang", 114.27, 30.58),
    ("Yangtze-Nanjing", 118.77, 32.05),
    ("Huang-Kaifeng", 114.31, 34.80),
    ("Mississippi-StLouis", -90.19, 38.63),
    ("Ohio-Louisville", -85.76, 38.25),
    ("StLawrence-Montreal", -73.56, 45.50),
    ("Parana-SantaFe", -60.70, -31.63),
)

# Curated 1805 tactical depth fortresses, pass towns, and rear staging hubs across all 19 global theaters & 32 nations.
# Format: (country_tag, name, lon, lat, level, architecture_style, batch)
THEATER_DEPTH_SITES: tuple[tuple[str, str, float, float, int, str, int], ...] = (
    # Batch 1: Rhine-Low Countries, Central Europe & Northern Italy-Alps
    ("fra", "科布伦茨", 7.59, 50.36, 2, "european", 1),
    ("fra", "南锡", 5.60, 48.69, 2, "european", 1),
    ("fra", "贝桑松", 6.02, 47.24, 2, "european", 1),
    ("fra", "阿莱桑德里亚", 8.61, 44.91, 2, "european", 1),
    ("fra", "土伦", 6.15, 43.12, 2, "european", 1),
    ("aus", "维罗纳", 10.99, 45.44, 3, "european", 1),
    ("aus", "克拉根福", 14.31, 46.62, 2, "european", 1),
    ("bav", "特伦托", 11.12, 46.07, 2, "european", 1),
    ("koi", "布雷西亚", 10.22, 45.54, 2, "european", 1),
    ("che", "库尔", 9.53, 46.85, 2, "european", 1),
    ("sax", "茨维考", 12.49, 50.72, 2, "european", 1),
    # Batch 2: Iberia, Baltic-Scandinavia & Poland-Prussia-Western Russia
    ("spa", "巴达霍斯", -6.97, 38.88, 2, "european", 2),
    ("spa", "布尔戈斯", -3.70, 42.34, 2, "european", 2),
    ("spa", "潘普洛纳", -1.64, 42.82, 2, "european", 2),
    ("por", "法鲁", -7.93, 37.02, 2, "european", 2),
    ("rus", "格罗德诺", 23.83, 53.68, 2, "russian", 2),
    ("rus", "莫吉廖夫", 30.33, 53.90, 2, "russian", 2),
    ("rus", "布列斯特", 23.69, 52.10, 2, "russian", 2),
    ("aus", "卢布林", 22.57, 51.25, 2, "european", 2),
    ("pru", "科尔贝格", 15.58, 54.18, 2, "european", 2),
    ("swe", "卡尔马", 16.36, 56.66, 2, "european", 2),
    ("den", "奥尔堡", 9.92, 57.05, 2, "european", 2),
    # Batch 3: Balkans-Levant-Persia-Maghreb, India (Deccan/Punjab), Mekong-Java-East Asia, Americas-Caribbean
    ("tur", "贝尔格莱德", 20.45, 44.82, 3, "ottoman", 3),
    ("tur", "尼什", 21.90, 43.32, 2, "ottoman", 3),
    ("tur", "耶路撒冷", 35.22, 31.77, 2, "ottoman", 3),
    ("per", "克尔曼沙赫", 47.07, 34.31, 2, "persian", 3),
    ("egy", "坦塔", 31.00, 30.79, 2, "ottoman", 3),
    ("alg", "比斯克拉", 5.73, 34.85, 2, "maghreb", 3),
    ("mar", "得土安", -5.37, 35.57, 2, "maghreb", 3),
    ("nap", "塔兰托", 17.24, 40.47, 2, "european", 3),
    ("pie", "努奥罗", 9.33, 40.32, 2, "european", 3),
    ("pap", "里米尼", 12.57, 44.06, 2, "european", 3),
    ("gbr", "多佛", 1.31, 51.13, 2, "european", 3),
    ("gbr", "迈索尔", 76.64, 12.30, 2, "south_indian", 3),
    ("mhr", "奥兰加巴德", 75.34, 19.88, 2, "indian", 3),
    ("mhr", "萨塔拉", 74.00, 17.68, 2, "indian", 3),
    ("sik", "木尔坦", 71.47, 30.20, 2, "indian", 3),
    ("sik", "白沙瓦", 71.52, 34.01, 2, "indian", 3),
    ("sia", "大城", 100.57, 14.35, 2, "siamese", 3),
    ("sia", "尖竹汶", 102.10, 12.61, 2, "siamese", 3),
    ("vnm", "清化", 105.78, 19.81, 2, "vietnamese", 3),
    ("bur", "东吁", 96.44, 18.94, 2, "siamese", 3),
    ("ned", "万隆", 107.61, -6.91, 2, "maritime_java", 3),
    ("ned", "巨港", 104.76, -2.99, 2, "maritime_java", 3),
    ("chi", "保定", 115.46, 38.87, 2, "qing", 3),
    ("chi", "襄阳", 112.12, 32.01, 2, "qing", 3),
    ("chi", "常德", 111.69, 29.03, 2, "qing", 3),
    ("kor", "大田", 127.38, 36.35, 2, "joseon", 3),
    ("jap", "骏府", 138.38, 34.98, 2, "edo", 3),
    ("usa", "里士满", -77.44, 37.54, 2, "georgian", 3),
    ("usa", "萨凡纳", -81.09, 32.08, 2, "georgian", 3),
    ("hai", "雅克梅勒", -72.53, 18.23, 2, "spanish_american", 3),
    ("por", "库里蒂巴", -49.27, -25.43, 2, "spanish_american", 3),
    ("spa", "蒙得维的亚", -56.16, -34.90, 2, "spanish_american", 3),
)


def _neighbors_with_side(tile: int, width: int, height: int):
    x, y = tile % width, tile // width
    shift = y % 2
    deltas = ((1, 0), (shift, 1), (shift - 1, 1), (-1, 0), (shift - 1, -1), (shift, -1))
    for side, (dx, dy) in enumerate(deltas):
        nx, ny = x + dx, y + dy
        if 0 <= nx < width and 0 <= ny < height:
            yield side, ny * width + nx


def add_theater_crossings(projection, width: int, height: int, terrain: list[int],
                          rivers: list[int], bridges: list[int]) -> list[tuple[str, int, int]]:
    """Place symmetric river crossings near non-Danube strategic rivers for theater mode."""
    placed: list[tuple[str, int, int]] = []
    for label, lon, lat in THEATER_CROSSINGS:
        col, row = projection.to_hex(lon, lat, width, height)
        center = row * width + col
        visited = {center}
        frontier = deque([(center, 0)])
        best = None
        while frontier:
            tile, dist_steps = frontier.popleft()
            if dist_steps > 4:
                continue
            if terrain[tile] != 1 and rivers[tile]:
                tx, ty = tile % width + 0.5 * ((tile // width) % 2), tile // width
                u = projection.lon_to_u(lon) * width
                v = projection.lat_to_v(lat) * (height - 1)
                for side, nb in _neighbors_with_side(tile, width, height):
                    if terrain[nb] == 1 or not (rivers[tile] & (1 << side)):
                        continue
                    nx, ny = nb % width + 0.5 * ((nb // width) % 2), nb // width
                    score = math.hypot((tx + nx) * 0.5 - u, ((ty + ny) * 0.5 - v) * 0.87)
                    cand = (score, tile, side, nb)
                    if best is None or cand < best:
                        best = cand
            if dist_steps < 4:
                for _, nb in _neighbors_with_side(tile, width, height):
                    if nb not in visited:
                        visited.add(nb)
                        frontier.append((nb, dist_steps + 1))
        if best is not None:
            _, tile, side, nb = best
            if not (bridges[tile] & (1 << side)):
                bridges[tile] |= 1 << side
                bridges[nb] |= 1 << ((side + 3) % 6)
                placed.append((label, tile, nb))
    if len(placed) < 6:
        raise ValueError(f"Expected >= 6 non-Danube theater crossings, placed {len(placed)}")
    return placed


def add_theater_depth_sites(projection, width: int, height: int, tags: list[str],
                            terrain: list[int], owners: list[int], buildings: dict[int, bytearray],
                            armies: dict[int, bytes], site_owner: dict[int, int],
                            names: dict[str, str], settlements: list[dict],
                            anchor, adjacent) -> list[str]:
    """Place additional 1805 tactical depth cities across regional theaters without shifting existing sites."""
    by_name = {s["name"]: s for s in settlements}
    used_names = set(names.values())
    added: list[str] = []
    for tag, name, lon, lat, level, style, _batch in THEATER_DEPTH_SITES:
        if name in used_names:
            continue
        existing = by_name.get(name)
        if existing is not None and existing.get("tile") is not None:
            continue
        owner = tags.index(tag)
        center = anchor(lon, lat)
        visited = {center}
        frontier = deque([(center, 0)])
        candidates: list[int] = []
        while frontier:
            tile, d = frontier.popleft()
            if terrain[tile] != 1 and tile not in buildings and tile not in armies:
                candidates.append(tile)
            if d < 3:
                for n in adjacent(tile):
                    if n not in visited:
                        visited.add(n)
                        frontier.append((n, d + 1))
        if not candidates:
            continue
        u, v = projection.lon_to_u(lon) * width, projection.lat_to_v(lat) * (height - 1)
        def score_tile(t: int) -> tuple[int, float, int]:
            row, col = divmod(t, width)
            x = col + 0.5 * (row % 2)
            # Prefer matching or neutral owner tile first, then closest geographic hex.
            owner_rank = 0 if owners[t] == owner else (1 if owners[t] < 0 else 2)
            geo = (x - u) ** 2 + ((row - v) * 0.87) ** 2
            return (owner_rank, geo, t)
        candidates.sort(key=score_tile)
        best_rank, best_geo, tile = score_tile(candidates[0])
        if best_rank == 2 and best_geo > 4.5:
            # Don't steal a distant third-party interior tile; keep strict regional bounds.
            owned_or_neutral = [c for c in candidates if owners[c] in (owner, -1)]
            if not owned_or_neutral:
                continue
            tile = owned_or_neutral[0]

        record = bytearray(16)
        struct.pack_into("<hhBBBBbbBb", record, 0, tile, -1, 0, level, 0, 1, -1, -1, 0, -1)
        buildings[tile] = record
        owners[tile] = site_owner[tile] = owner
        names[str(tile)] = name
        used_names.add(name)
        for n in adjacent(tile):
            if terrain[n] != 1 and owners[n] < 0 and n not in armies and n not in buildings:
                owners[n] = owner
        sprite = "town_" + style.replace("-", "_")
        if existing is not None:
            existing.update(tile=tile, owner=owner, point=chart_point(lon, lat), sprite=sprite)
        else:
            entry = {
                "name": name,
                "point": chart_point(lon, lat),
                "tile": tile,
                "owner": owner,
                "population": 0,
                "capital": False,
                "sprite": sprite,
            }
            settlements.append(entry)
            by_name[name] = entry
        added.append(name)

    if len(added) < 18:
        raise ValueError(f"Expected >= 18 added tactical depth sites on theater map, got {len(added)}: {added}")
    settlements.sort(key=lambda city: (not city["capital"], -(city["population"] or 0), city["name"]))
    return added
