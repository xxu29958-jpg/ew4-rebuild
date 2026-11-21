"""Country roster, historical ownership, hubs and sea routes for the 1805 world."""
from __future__ import annotations

from global_1805_catalog import build_1805_hubs

COUNTRIES_1805 = [
    # id, tag, zh, en, fill_rgba (authentic EW4 conquest palette), border_rgb, ai, major, agenda, money, ind, food, tech(4)
    (0, "fra", "法兰西帝国", "French Empire", (0, 225, 240, 255), (14, 88, 128), 0, 1, 1, 950, 380, 700, (3, 3, 2, 2)),
    (1, "uk", "大不列颠", "Great Britain", (245, 225, 42, 255), (132, 108, 18), 1, 1, 2, 1300, 460, 620, (2, 2, 4, 3)),
    (2, "aus", "奥地利帝国", "Austrian Empire", (195, 155, 255, 255), (96, 62, 148), 1, 1, 3, 720, 280, 640, (2, 2, 1, 2)),
    (3, "rus", "俄罗斯帝国", "Russian Empire", (235, 65, 65, 255), (128, 24, 24), 1, 1, 4, 760, 260, 880, (2, 2, 1, 2)),
    (4, "pru", "普鲁士王国", "Prussia", (52, 68, 92, 255), (24, 32, 48), 1, 1, 3, 620, 290, 520, (3, 2, 1, 3)),
    (5, "spa", "西班牙帝国", "Spanish Empire", (204, 65, 240, 255), (112, 24, 138), 1, 1, 2, 780, 210, 690, (2, 1, 3, 1)),
    (6, "tur", "奥斯曼帝国", "Ottoman Empire", (210, 155, 25, 255), (122, 82, 12), 1, 1, 5, 680, 200, 720, (2, 1, 2, 1)),
    (7, "chi", "大清帝国", "Qing Empire", (238, 178, 32, 255), (138, 92, 12), 1, 1, 6, 1080, 260, 1350, (2, 1, 1, 2)),
    (8, "usa", "美利坚合众国", "United States", (42, 95, 195, 255), (20, 48, 112), 1, 1, 7, 560, 240, 740, (2, 2, 2, 2)),
    (9, "hol", "巴达维亚共和国", "Batavian Rep.", (135, 235, 135, 255), (52, 118, 52), 1, 0, 2, 460, 180, 380, (2, 1, 3, 2)),
    (10, "por", "葡萄牙王国", "Portugal", (245, 145, 145, 255), (138, 62, 62), 1, 0, 2, 420, 140, 390, (1, 1, 3, 1)),
    (11, "ita", "意大利王国", "K. of Italy", (55, 115, 235, 255), (24, 58, 132), 1, 0, 1, 360, 150, 340, (2, 2, 1, 2)),
    (12, "bav", "巴伐利亚王国", "Bavaria", (102, 175, 235, 255), (46, 92, 138), 1, 0, 3, 340, 140, 320, (2, 2, 1, 2)),
    (13, "swe", "瑞典王国", "Sweden", (135, 195, 250, 255), (58, 98, 142), 1, 0, 3, 320, 150, 310, (2, 2, 2, 2)),
    (14, "den", "丹麦—挪威", "Denmark-Norway", (235, 45, 110, 255), (128, 18, 58), 1, 0, 2, 300, 120, 300, (1, 1, 2, 2)),
    (15, "nap", "那不勒斯王国", "Naples", (190, 235, 60, 255), (96, 128, 22), 1, 0, 3, 280, 110, 290, (1, 1, 2, 1)),
    (16, "swi", "瑞士邦联", "Switzerland", (110, 230, 50, 255), (48, 118, 20), 1, 0, 3, 260, 120, 240, (2, 1, 0, 2)),
    (17, "mar", "马拉塔联盟", "Maratha Confederacy", (225, 115, 35, 255), (132, 58, 14), 1, 0, 6, 480, 150, 560, (2, 1, 1, 1)),
    (18, "per", "恺加波斯", "Qajar Persia", (155, 105, 185, 255), (84, 48, 108), 1, 0, 5, 380, 130, 440, (1, 1, 1, 1)),
    (19, "mor", "摩洛哥苏丹国", "Morocco", (175, 95, 55, 255), (102, 46, 22), 1, 0, 5, 250, 80, 280, (1, 0, 1, 1)),
    (20, "jap", "德川幕府", "Tokugawa Japan", (215, 75, 105, 255), (122, 32, 52), 1, 0, 6, 460, 170, 510, (2, 1, 1, 2)),
    (21, "kor", "朝鲜王国", "Joseon Korea", (95, 135, 195, 255), (46, 72, 114), 1, 0, 6, 260, 100, 340, (1, 1, 1, 1)),
    (22, "sia", "暹罗王朝", "Siam", (135, 185, 75, 255), (68, 98, 32), 1, 0, 6, 320, 110, 450, (1, 0, 1, 1)),
    (23, "pol", "华沙波兰军团", "Poland", (55, 215, 75, 255), (22, 112, 36), 1, 0, 1, 310, 130, 320, (2, 2, 0, 2)),
    (24, "sax", "萨克森选侯国", "Saxony", (240, 85, 35, 255), (136, 42, 14), 1, 0, 3, 290, 135, 280, (2, 2, 0, 2)),
    (25, "rhc", "莱茵联邦", "Confed. of the Rhine", (245, 125, 30, 255), (138, 64, 12), 1, 0, 1, 330, 145, 310, (2, 2, 1, 2)),
    (26, "pie", "撒丁—皮埃蒙特", "Sardinia-Piedmont", (155, 55, 165, 255), (86, 24, 92), 1, 0, 3, 240, 100, 230, (1, 1, 2, 1)),
    (27, "egy", "埃及马穆鲁克", "Mamluk Egypt", (215, 185, 85, 255), (124, 98, 34), 1, 0, 5, 340, 120, 380, (2, 1, 1, 1)),
    (28, "alg", "阿尔及尔摄政", "Regency of Algiers", (145, 85, 45, 255), (82, 44, 20), 1, 0, 5, 240, 90, 250, (1, 0, 2, 1)),
    (29, "sik", "锡克帝国", "Sikh Empire", (65, 165, 145, 255), (28, 92, 78), 1, 0, 6, 350, 135, 390, (2, 2, 0, 2)),
    (30, "vnm", "大越阮朝", "Dai Viet (Nguyen)", (185, 145, 55, 255), (104, 76, 24), 1, 0, 6, 280, 110, 360, (1, 1, 1, 1)),
    (31, "mex", "新西班牙总督区", "New Spain (Mexico)", (165, 195, 85, 255), (88, 108, 36), 1, 0, 2, 390, 140, 460, (1, 1, 1, 1)),
    (32, "ind", "北美印第安联盟", "Native Confederacy", (115, 225, 45, 255), (56, 118, 18), 1, 0, 7, 220, 70, 300, (1, 0, 0, 1)),
]

TAG_TO_ID = {row[1]: row[0] for row in COUNTRIES_1805}

# Historical 1805 Hubs (cities/factories/fortresses/ports/farms/trade/stables)
# Decoupled from strategic provinces (PROVINCE_SEEDS_EN) via tools/global_1805_catalog.py
# kind: 0=city, 1=factory/arsenal, 2=fortress, 3=port, 4=farm/depot, 5=trade_post, 6=cavalry_stable
HUBS_1805 = build_1805_hubs()

# Active 1805 Historical Sea Lanes (lon/lat waypoints tuned strictly over water)
SEA_LANES_1805 = [
    [(-5.0, 49.5), (-12.0, 48.0), (-30.0, 43.0), (-52.0, 41.0), (-68.0, 40.5)],     # North Atlantic
    [(-7.5, 35.8), (-16.0, 31.0), (-32.0, 23.0), (-58.0, 19.0), (-74.0, 20.0), (-82.0, 23.2)], # Spanish Main
    [(-5.4, 36.0), (3.5, 38.2), (14.5, 36.2), (24.0, 35.0), (29.8, 31.5)],          # Mediterranean
    [(-16.0, 31.0), (-21.0, 20.0), (-21.0, 5.0), (-8.0, -18.0), (14.0, -35.2), (21.5, -36.2), (41.0, -26.5), (57.5, -20.2), (75.0, 4.5)], # Cape of Good Hope
    [(75.0, 4.5), (86.0, 13.0), (96.0, 6.0), (102.2, 2.2), (106.0, 4.0), (114.0, 17.5), (113.8, 22.3)], # Malacca -> Canton
    [(114.5, 22.0), (125.0, 27.5), (138.0, 33.8), (170.0, 37.5), (-160.0, 36.0), (-125.0, 35.0)], # Trans-Pacific wrap
    [(14.0, -35.2), (-15.0, -32.0), (-41.5, -24.5), (-56.0, -36.0)],                # South Atlantic
]

STRAITS_1805 = [
    (1, "多佛尔海峡", "English Channel", "uk", 1.35, 51.05),
    (2, "直布罗陀海峡", "Strait of Gibraltar", "uk", -5.50, 35.98),
    (3, "厄勒海峡", "The Sound (Oresund)", "den", 12.68, 55.80),
    (4, "博斯普鲁斯海峡", "Bosporus & Dardanelles", "tur", 28.98, 41.05),
    (5, "霍尔木兹海峡", "Strait of Hormuz", "per", 56.40, 26.60),
    (6, "马六甲海峡", "Strait of Malacca", "uk", 101.80, 2.50),
    (7, "好望角航道点", "Cape of Good Hope", "hol", 18.45, -34.35),
]

# Natural Earth mountain ridges for authentic elevation relief: (lon0, lat0, lon1, lat1, width_deg, height_01)
MOUNTAIN_SPINES = [
    (-2.0, 42.6, 2.8, 42.4, 1.3, 0.85),       # Pyrenees
    (6.2, 45.2, 15.2, 47.3, 1.7, 0.96),       # Alps
    (10.0, 44.1, 15.6, 39.2, 1.1, 0.68),      # Apennines
    (18.5, 49.4, 26.2, 45.6, 1.6, 0.78),      # Carpathians
    (19.0, 44.0, 23.5, 41.5, 1.5, 0.72),      # Balkans
    (-5.5, 40.5, -1.5, 40.2, 2.0, 0.62),      # Iberian Meseta
    (5.0, 60.5, 16.0, 68.0, 1.8, 0.76),       # Scandinavian
    (39.5, 43.8, 49.0, 40.5, 1.6, 0.92),      # Caucasus
    (59.0, 53.0, 60.0, 65.0, 2.2, 0.70),      # Urals
    (30.0, 38.0, 44.0, 39.0, 2.4, 0.78),      # Anatolian plateau
    (46.0, 36.0, 56.0, 28.0, 2.3, 0.80),      # Zagros
    (70.0, 36.0, 96.0, 28.0, 3.8, 1.00),      # Himalayas
    (78.0, 31.0, 98.0, 36.0, 5.5, 0.92),      # Tibetan plateau
    (73.0, 40.5, 92.0, 43.5, 2.0, 0.88),      # Tian Shan
    (86.0, 49.0, 102.0, 47.0, 2.2, 0.80),     # Altai
    (102.0, 30.0, 108.0, 34.0, 2.5, 0.74),    # Qinling / Sichuan rim
    (-5.0, 31.5, 4.0, 35.5, 1.8, 0.72),       # Atlas
    (36.0, 12.0, 41.0, 7.0, 2.5, 0.78),       # Ethiopian Highlands
    (-124.0, 49.0, -106.0, 36.0, 4.2, 0.90),  # Rockies / Cascades
    (-105.0, 28.0, -96.0, 18.0, 2.4, 0.80),   # Sierra Madre
    (-83.0, 35.5, -72.0, 44.0, 1.6, 0.64),    # Appalachians
    (-76.0, 6.0, -68.0, -24.0, 2.8, 0.96),    # Northern & Central Andes
    (-71.0, -24.0, -72.0, -50.0, 2.0, 0.86),  # Southern Andes
]

# Clean 1805 country assignment overrides by lon/lat region before falling back to modern ISO map
MODERN_ISO_TO_1805 = {
    "FRA": "fra", "BEL": "fra",
    "GBR": "uk", "IRL": "uk",
    "AUT": "aus", "CZE": "aus", "SVK": "aus", "HUN": "aus", "HRV": "aus", "SVN": "aus",
    "RUS": "rus", "UKR": "rus", "BLR": "rus", "EST": "rus", "LVA": "rus", "LTU": "rus",
    "KAZ": "rus", "GEO": "rus", "AZE": "rus",
    "DEU": "bav", "LUX": "fra", "CHE": "swi",
    "ESP": "spa", "CUB": "spa", "MEX": "mex", "GTM": "mex", "HND": "mex", "NIC": "mex",
    "CRI": "mex", "PAN": "spa", "COL": "spa", "VEN": "spa", "ECU": "spa", "PER": "spa",
    "BOL": "spa", "CHL": "spa", "ARG": "spa", "PRY": "spa", "URY": "spa", "PHL": "spa",
    "PRT": "por", "BRA": "por",
    "TUR": "tur", "GRC": "tur", "BGR": "tur", "ROU": "tur", "SRB": "tur", "BIH": "tur",
    "ALB": "tur", "MKD": "tur", "SYR": "tur", "IRQ": "tur", "JOR": "tur", "ISR": "tur",
    "LBN": "tur", "EGY": "egy", "LBY": "tur", "TUN": "tur", "DZA": "alg",
    "NLD": "hol", "IDN": "hol",
    "ITA": "ita",
    "SWE": "swe", "FIN": "swe",      # Finland was Swedish in 1805!
    "DNK": "den", "NOR": "den", "ISL": "den",
    "CHN": "chi", "MNG": "chi", "TWN": "chi",
    "KOR": "kor", "PRK": "kor",
    "JPN": "jap",
    "IND": "mar", "PAK": "sik", "NPL": "mar", "BGD": "uk", "LKA": "uk",
    "IRN": "per", "MAR": "mor",
    "THA": "sia", "MMR": "sia", "LAO": "sia", "KHM": "sia", "VNM": "vnm", "MYS": "uk",
    "USA": "usa", "CAN": "uk", "JAM": "uk", "BHS": "uk", "AUS": "uk",
    "POL": "pol",                    # Duchy of Warsaw / Polish Legions
    "ZAF": "hol",                    # Batavian Republic held Cape Colony in 1805!
}


def _override_1805_country(lon: float, lat: float, base_tag: str | None) -> int:
    # Exact historical 1805 refinements over 110m modern polygons:
    if base_tag is None:
        return -1
    # Iberian Pyrenees clamp so 110m vertex smoothing never bleeds France into Northern Spain
    if ((-9.6 <= lon <= -1.2 and 36.0 <= lat <= 43.8) or (-1.2 <= lon <= 3.4 and 39.5 <= lat <= 42.5)) and base_tag == "fra":
        return TAG_TO_ID["spa"]
    # 1805 North America (post-1803 Louisiana Purchase; pre-1819 Florida, pre-1848 SW, pre-1867 Alaska)
    if base_tag == "usa":
        if lon <= -129.0 and lat >= 54.0:
            return TAG_TO_ID["rus"]   # Russian America (Alaska)
        if lon <= -111.0 and lat >= 42.0:
            return TAG_TO_ID["uk"]    # Disputed Oregon Country / Rupert's Land margin
        if (lon <= -102.0 and lat <= 42.0) or (lon <= -94.0 and lat <= 33.5):
            return TAG_TO_ID["mex"]   # Viceroyalty of New Spain (California / Texas / New Mexico)
        if -88.0 <= lon <= -79.5 and 24.4 <= lat <= 31.1:
            return TAG_TO_ID["spa"]   # Spanish East & West Florida
    # Sardinia island belongs to Sardinia-Piedmont (pie)
    if 8.0 <= lon <= 10.0 and 38.8 <= lat <= 41.4:
        return TAG_TO_ID["pie"]
    # Venetia & Tyrol belong to Austria in Q3 1805 (prior to Dec Pressburg!)
    if 10.2 <= lon <= 13.8 and 45.0 <= lat <= 47.6:
        return TAG_TO_ID["aus"]
    # Southern Italy / Naples south of Rome
    if 12.6 <= lon <= 18.6 and 36.6 <= lat <= 41.6:
        return TAG_TO_ID["nap"]
    # Piedmont / Savoy / Nice belong to France in 1805
    if 5.5 <= lon <= 8.6 and 43.6 <= lat <= 46.2:
        return TAG_TO_ID["fra"]
    # Confederation of the Rhine (Frankfurt, Baden, Wurttemberg, Hesse)
    if 7.8 <= lon <= 10.4 and 47.6 <= lat <= 51.5 and base_tag in ("bav", "pru", "rhc"):
        return TAG_TO_ID["rhc"]
    # Saxony (Dresden, Leipzig, Jena)
    if 11.4 <= lon <= 14.8 and 50.4 <= lat <= 51.6 and base_tag in ("bav", "pru", "sax"):
        return TAG_TO_ID["sax"]
    # Duchy of Warsaw / Poland heartland
    if 16.5 <= lon <= 22.8 and 51.2 <= lat <= 53.3 and base_tag in ("pru", "pol"):
        return TAG_TO_ID["pol"]
    # Prussia: Brandenburg, Pomerania, Silesia, East Prussia
    if 11.2 <= lon <= 22.8 and 50.3 <= lat <= 55.2 and base_tag in ("bav", "pru", "pol"):
        return TAG_TO_ID["pru"]
    # Galicia -> Austria
    if 19.0 <= lon <= 25.5 and 48.3 <= lat <= 50.6:
        return TAG_TO_ID["aus"]
    # Sikh Empire (Punjab: Lahore, Amritsar, Multan)
    if 66.5 <= lon <= 76.2 and 24.5 <= lat <= 33.5 and base_tag in ("mar", "sik", "per"):
        return TAG_TO_ID["sik"]
    # East India Company Bengal/Madras/Bombay strongholds vs Maratha interior
    if base_tag in ("mar", "uk") and 68.0 <= lon <= 92.0 and 6.0 <= lat <= 28.0:
        if (lon >= 84.0 and lat >= 19.0) or (78.0 <= lon <= 82.5 and lat <= 15.0) or (lon <= 73.2 and 17.5 <= lat <= 21.5):
            return TAG_TO_ID["uk"]
        return TAG_TO_ID["mar"]
    # British Gibraltar
    if -6.0 <= lon <= -4.9 and 35.8 <= lat <= 36.4:
        return TAG_TO_ID["uk"]
    # French Mauritius
    if 56.5 <= lon <= 58.5 and -21.0 <= lat <= -19.5:
        return TAG_TO_ID["fra"]
    if base_tag in TAG_TO_ID:
        return TAG_TO_ID[base_tag]
    return -1


