"""Regional powers of the playable 1805 scenario. Alliances and missions are scenario design."""
from world_formations import Deployment, Regular

# Profile tags chi and mhr have distinct scenario standards; their troop definitions use 'others'.
COUNTRIES = [
    ("pru", 1, (155, 105, 315),"普鲁士 · 以柏林为后方争夺波罗的海"),
    ("tur", 1, (155, 80, 390),"奥斯曼 · 守海峡，向黑海沿岸推进"),
    ("usa", 1, (125, 70, 320),"美国 · 守住东岸，争夺英属加勒比据点"),
    ("por", 2, (135, 55, 300),"葡萄牙 · 从里斯本出航，进逼西班牙港口"),
    ("swe", 2, (135, 90, 300),"瑞典 · 守住波罗的海航路"),
    ("chi", 1, (195, 75, 490),"大清 · 由珠江口集结，南下争夺海峡"),
    ("mhr", 1, (125, 55, 345),"马拉塔 · 由德干高原向沿岸经济点推进"),
]
MISSIONS = {
    "pru":(("柏林","柯尼斯堡"),("斯德哥尔摩","哥德堡")),
    "tur":(("君士坦丁堡","士麦那"),("基辅","斯摩棱斯克")),
    "usa":(("华盛顿","纽约"),("金斯敦","皇家港")),
    "por":(("里斯本","波尔图"),("加的斯","塞维利亚")),
    "swe":(("斯德哥尔摩","哥德堡"),("柏林","柯尼斯堡")),
    "chi":(("广州","福州"),("马六甲","槟榔屿")),
    "mhr":(("那格浦尔","瓜廖尔"),("孟买","加尔各答")),
}
# Only sites absent from the documented city inventory. City and port actions remain distinct.
SITES = [
    ("swe","乌普萨拉",17.64,59.86,0,3,-1),
    ("pru","马格德堡兵工厂",11.63,52.13,1,3,-1),("tur","伊兹密特兵工厂",29.92,40.77,1,3,-1),
    ("usa","斯普林菲尔德兵工厂",-72.59,42.10,1,3,-1),("por","里斯本船坞",-9.2,38.6,3,2,-1),
    ("swe","卡尔斯克鲁纳船坞",15.6,56.16,3,2,-1),("chi","虎门炮台",113.65,22.80,1,3,-1),
    ("mhr","德干兵工厂",78.5,21.3,1,3,-1),
    ("pru","柯尼斯堡",20.51,54.71,0,3,-1),("swe","哥德堡",11.97,57.71,0,3,-1),
    ("usa","华盛顿",-77.04,38.91,0,3,11),("mhr","那格浦尔",79.09,21.15,0,3,-1),
    ("mhr","瓜廖尔",78.17,26.22,0,3,-1),
]
FARMS = (
    ("pru","易北河谷农田",11.7,52.4),("tur","安纳托利亚麦田",32.6,39.6),
    ("usa","哈得孙河谷农田",-73.9,41.8),("por","阿连特茹农田",-7.98,38.4),
    ("swe","梅拉伦湖农田",16.7,59.5),("chi","珠江三角洲稻田",113.0,22.7),("mhr","班达拉稻区",79.65,21.17),
    ("pru","勃兰登堡农庄",12.7,52.4),("tur","色雷斯农田",26.9,41.2),
    ("usa","特拉华河谷农田",-75.4,40.0),("por","塔霍河谷农田",-8.72,39.2),
    ("swe","斯科讷农田",13.6,55.8),("chi","太湖稻田",120.1,31.2),("mhr","德干棉粮田",78.7,21.45),
)
# Maps true historic urban sites to their scenario government even on the edge of a sampled coast.
CITY_OWNERS = {city:tag for tag,places in {
    "pru":("柏林","华沙"),"tur":("君士坦丁堡","士麦那","阿勒颇","大马士革","巴格达"),
    "usa":("纽约","费城","巴尔的摩","波士顿","查尔斯顿"),
    "por":("里斯本","波尔图","里约热内卢","萨尔瓦多","累西腓"),"swe":("斯德哥尔摩",),
    "chi":("北京","江宁","广州","苏州","杭州","成都","西安","福州","开封","天津")
}.items() for city in places}
# Do not transfer the Nizam's seat, Awadh or Jaipur to the Maratha player.
INDEPENDENT = {"海得拉巴","勒克瑙","斋浦尔","喀布尔","布哈拉","汉堡","突尼斯",
               "佛罗伦萨","日惹","卡诺","卡齐纳","塞古"}

def foot(x,y,commander=None):return Deployment(x,y,Regular(1,commander=commander))
def horse(x,y,commander=None):return Deployment(x,y,Regular(6,commander=commander))
def guns(x,y):return Deployment(x,y,Regular(10))
def ship(x,y):return Deployment(x,y,Regular(15,0))
DEPLOYMENTS = {
    "pru":[foot(13.41,52.52),horse(14.5,53.7,"Blucher"),guns(13.2,52.4),ship(14.35,54.1),foot(20.51,54.71)],
    "tur":[foot(28.98,41.0),guns(27.8,41.3),horse(29.4,41.13),ship(30.1,42.3),foot(27.14,38.42)],
    "usa":[foot(-77.04,38.91),guns(-76.4,39.2),horse(-75.4,40.1),ship(-74.05,39.2),ship(-75.0,34.8)],
    "por":[ship(-9.45,38.72),foot(-9.13,38.72,"Andrade"),guns(-8.4,38.9),horse(-7.4,38.7),foot(-43.17,-22.9)],
    "swe":[ship(14.0,54.2),foot(18.06,59.33,"Dobeln"),guns(12.1,57.65),horse(13.6,55.9),ship(18.8,59.3)],
    "chi":[foot(113.26,23.13),ship(113.8,22.1),guns(113.3,22.9),foot(116.4,39.91),horse(117.2,39.1),foot(119.3,26.1)],
    "mhr":[horse(75.5,19.6),foot(79.09,21.15),guns(75.2,19.2),horse(78.17,26.22),foot(74.2,18.9)],
}
# Encounters at the periphery give the player a military choice during the opening.
REINFORCEMENTS = {
    "gbr":[ship(114.0,21.9),ship(-74.7,35.1),foot(73.0,18.9)],
    "rus":[ship(30.55,43.1)], "spa":[foot(-7.23,38.8)],
}
