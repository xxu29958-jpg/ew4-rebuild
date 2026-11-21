"""Design of the 1805 world conquest. Coordinates give geographic anchors.

Each deployment is one individually controlled army. Objective sites use the
standard conquest flags, including overseas objectives on both sides.
"""
import world_regional_powers as regional
from world_national_openings import STARTS
from world_formations import Deployment, Original, Regular

# tag, original alliance, starting treasury / industry / food, opening briefing
COUNTRIES = [
    ("fra", 1, (210, 110, 430), "法国 · 拿破仑从莱茵河向乌尔姆推进"),
    ("gbr", 2, (260, 115, 400), "英国 · 纳尔逊在加的斯外海截击联合舰队"),
    ("aus", 2, (160, 100, 360), "奥地利 · 守住乌尔姆，保住通向维也纳的道路"),
    ("spa", 1, (160, 65, 320), "西班牙 · 从加的斯出海，兼顾哈瓦那"),
    ("rus", 2, (150, 90, 500), "俄国 · 库图佐夫在摩拉维亚支援奥军"),
    ("ned", 1, (145, 65, 315), "巴达维亚 · 在爪哇海作战，守住巴达维亚"),
]
# Starting friendly flags and enemy flags for each playable country's operation.
OBJECTIVES = {
    "fra": (("巴黎","斯特拉斯堡"), ("乌尔姆","维也纳")),
    "gbr": (("伦敦","金斯敦"), ("加的斯","哈瓦那")),
    "aus": (("乌尔姆","维也纳"), ("斯特拉斯堡","里昂")),
    "spa": (("加的斯","哈瓦那"), ("金斯敦","皇家港")),
    "rus": (("基辅","布尔诺"), ("斯特拉斯堡","巴黎")),
    "ned": (("巴达维亚","爪哇港"), ("马六甲","槟榔屿")),
}
# country, place, longitude, latitude, building, level, capital sprite
SITES = [
    ("fra","巴黎",2.35,48.86,0,4,5), ("fra","斯特拉斯堡",7.75,48.58,1,3,-1),
    ("fra","里昂",4.84,45.76,2,2,-1), ("fra","卢瓦尔河谷",0.69,47.39,4,2,-1),
    ("fra","布雷斯特",-4.49,48.39,3,2,-1), ("fra","法兰西岛港",57.5,-20.16,3,2,-1),
    ("fra","路易港",57.5,-20.16,0,2,-1),
    ("gbr","伦敦",-0.12,51.5,0,4,6), ("gbr","朴次茅斯",-1.1,50.8,3,3,-1),
    ("gbr","伯明翰",-1.9,52.5,1,3,-1), ("gbr","约克",-1.08,53.96,4,2,-1),
    ("gbr","金斯敦",-76.8,18,0,3,-1), ("gbr","皇家港",-76.84,17.94,3,2,-1),
    ("gbr","马德拉斯",80.27,13.08,0,3,-1), ("gbr","槟榔屿",100.33,5.41,3,2,-1),
    ("gbr","马六甲",102.25,2.2,0,2,-1),
    ("aus","维也纳",16.37,48.21,0,4,0), ("aus","乌尔姆",9.99,48.4,0,3,-1),
    ("aus","布尔诺",16.61,49.2,2,2,-1), ("aus","格拉茨",15.44,47.07,1,3,-1),
    ("aus","匈牙利平原",19.3,47.2,4,3,-1),
    ("spa","马德里",-3.7,40.42,0,4,4), ("spa","加的斯",-6.29,36.53,3,3,-1),
    ("spa","塞维利亚",-5.99,37.39,1,2,-1), ("spa","安达卢西亚",-4.78,37.88,4,2,-1),
    ("spa","哈瓦那",-82.37,23.11,0,3,-1), ("spa","哈瓦那港",-82.35,23.14,3,2,-1),
    ("spa","圣胡安",-66.1,18.46,3,1,-1), ("spa","墨西哥城",-99.13,19.43,0,2,-1),
    ("rus","莫斯科",37.62,55.75,0,4,9), ("rus","基辅",30.52,50.45,2,2,-1),
    ("rus","斯摩棱斯克",32.05,54.78,1,2,-1), ("rus","黑土地带",36.2,51.7,4,3,-1),
    ("rus","喀琅施塔得",29.77,59.99,3,2,-1),
    ("ned","阿姆斯特丹",4.9,52.37,0,3,2), ("ned","鹿特丹",4.48,51.92,3,2,-1),
    ("ned","巴达维亚",106.82,-6.17,0,3,-1), ("ned","爪哇港",106.8,-6.08,3,2,-1),
    ("ned","爪哇稻田",109,-7,4,2,-1), ("ned","泗水",112.74,-7.25,1,2,-1),
]
# Rural production is separate from historical city sites. Each district uses
# the classic level-three farm income and is capturable by an individual unit.
FARM_DISTRICTS = (
    ("fra","博斯农田",1.54,48.16), ("fra","布里农田",3.05,48.70),
    ("fra","加龙河谷农田",0.58,44.20), ("gbr","东盎格利亚农田",0.89,52.24),
    ("gbr","孟加拉稻田",88.23,23.14), ("aus","摩拉瓦河谷农田",17.18,48.85),
    ("spa","瓜达尔基维尔河谷农田",-5.30,37.58), ("spa","卡斯蒂利亚农田",-4.72,41.55),
    ("rus","第聂伯河谷农田",31.45,49.55), ("rus","黑土区农田",36.24,51.35),
    ("ned","荷兰圩田",4.91,52.57),
)
# Original records supply unit, grade, commander equipment, orders and reserve release.
# Regular garrisons use classic order 3, which can attack locally and hold the tile.
DEPLOYMENTS = {
    "fra": [
        Deployment(8.4,48.4,Original("conquest3.btl",20105)),       # Napoleon, heavy artillery
        Deployment(8.3,49.2,Original("campaign1_07.btl",20202)),    # Davout's artillery
        Deployment(8.2,47.8,Regular(6)), Deployment(2.1,48.8,Regular(1,0,3)),
        Deployment(10.14,48.46,Regular(2,commander="Ney")),  # Light infantry on the Elchingen approach.
        Deployment(-5,48.1,Regular(15,0)),
        Deployment(-7,36.4,Original("conquest3.btl",7702)),        # Villeneuve
        Deployment(57.5,-20.2,Regular(15,0)),
        Deployment(3,48.3,Original("conquest3.btl",501)),          # Lannes, guards cavalry
        Deployment(6.6,47.8,Regular(1)), Deployment(7.4,48.1,Regular(3,commander="Soult")),
        Deployment(58,-20.2,Regular(2,1,transport=True),embarked=True),
    ],
    "gbr": [
        Deployment(-8.2,36.2,Original("conquest1.btl",401)),       # Nelson, battleship
        Deployment(-8.8,35.3,Regular(15,0,commander="Collingwood")), Deployment(-1,51.4,Regular(1,1,3)),
        Deployment(-76.8,18,Regular(1,0,3)), Deployment(-81.45,23.65,Regular(15,0)),
        Deployment(104,-0.7,Regular(15,0)), Deployment(102,2,Regular(1,1,3)),
        Deployment(80.27,13.08,Original("conquest3.btl",302)),     # Wellesley, economic skill in Madras
        Deployment(-80.6,20.65,Regular(1,1,transport=True),embarked=True),
        Deployment(101,3.4,Original("conquest3.btl",2502),embarked=True),
    ],
    "aus": [
        Deployment(10,48.4,Original("campaign1_07.btl",7901)),     # Leiberich, holds Ulm
        Deployment(11,48,Regular(10)), Deployment(12.1,48.5,Regular(6,commander="Kienmayer")),
        Deployment(14,47.6,Original("conquest1.btl",901)),         # Archduke Charles
        Deployment(16.4,48.2,Regular(1,0,3)), Deployment(13.2,48.3,Regular(1)),
    ],
    "spa": [
        Deployment(-6.4,36.1,Original("campaign2_07.btl",5301)),   # Gravina
        Deployment(-6.2,35.9,Regular(15,0)), Deployment(-6,37.4,Regular(1)),
        Deployment(-3.7,40.4,Regular(1,0,3)), Deployment(-82.4,23.1,Regular(1,1,3)),
        Deployment(-80.3,22.8,Regular(15,0)), Deployment(-99.1,19.4,Regular(1,0,3)),
        Deployment(-81.5,21,Regular(3,1,transport=True),embarked=True),
    ],
    "rus": [
        Deployment(16.9,49.5,Original("conquest3.btl",702)),       # Kutuzov
        Deployment(17.7,49.8,Original("conquest1.btl",1901)),     # Bagration
        Deployment(19,50,Regular(10,commander="Buxhoeveden")), Deployment(30.5,50.4,Regular(1)),
        Deployment(37.62,55.75,Original("conquest3.btl",2701)),    # Alexander I, holds Moscow
        Deployment(12.15,48.2,Regular(6)),
    ],
    "ned": [
        Deployment(105,-4.8,Regular(15,0)), Deployment(106.82,-6.17,Regular(1,1,3)),
        Deployment(107.4,-6.7,Regular(10,0)), Deployment(4.6,52.5,Original("conquest5.btl",6902)),
        Deployment(4.9,52.4,Original("conquest3.btl",5702)),       # Louis Bonaparte
        Deployment(105,-3.8,Regular(1,1,transport=True),embarked=True),
    ],
}

COUNTRIES.extend(regional.COUNTRIES)
OBJECTIVES.update(regional.MISSIONS)
SITES.extend(regional.SITES)
FARM_DISTRICTS += regional.FARMS

for start in STARTS:
    COUNTRIES.append((start.tag, start.alliance, start.reserves, start.name+" · "+start.objective))
    OBJECTIVES[start.tag] = (tuple(place[0] for place in start.towns[:2]),start.capture)
    FARM_DISTRICTS += tuple((start.tag,*farm) for farm in start.farms)
