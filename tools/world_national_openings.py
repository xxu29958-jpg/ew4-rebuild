"""National starts added to the tactical 1805 scenario. Alliances and missions are game design.

Town coordinates use longitude, latitude. The first two towns are the defended objectives.
The third provides a free recruitment site; the mobile opening force is deployed separately.
"""
from dataclasses import dataclass

from world_formations import Deployment, Regular


@dataclass(frozen=True)
class NationalStart:
    tag: str
    master: int | None
    name: str
    alliance: int
    theatre: str
    pigment: str
    reserves: tuple[int, int, int]
    objective: str
    towns: tuple
    capture: tuple
    farms: tuple
    formation: tuple
    architecture: str = "european"


def infantry(lon,lat,commander=None):
    return Deployment(lon,lat,Regular(1,commander=commander))


def cavalry(lon,lat,commander=None):
    return Deployment(lon,lat,Regular(6,commander=commander))


def artillery(lon,lat,commander=None):
    return Deployment(lon,lat,Regular(10,commander=commander))


def frigate(lon,lat,commander=None):
    return Deployment(lon,lat,Regular(15,0,commander=commander))


def marines(lon,lat):
    return Deployment(lon,lat,Regular(1,1,transport=True),embarked=True)


STARTS = (
    NationalStart("koi",11,"意大利王国",1,"italy","#759664",(145, 65, 305),"从波河平原向亚得里亚海沿岸推进",
        (("米兰",9.19,45.46),("博洛尼亚",11.34,44.49),("曼托瓦",10.79,45.16)),("罗马","安科纳"),
        (("波河中游农田",10.4,45.04),("伦巴第稻田",8.9,45.27)),
        (infantry(11.35,44.49),artillery(11.6,44.28),cavalry(10.2,45.03),infantry(9.19,45.46,"Eugene"))),
    NationalStart("bav",12,"巴伐利亚",1,"danube","#6ba5bd",(115, 55, 280),"用多瑙河沿岸粮仓支援东进",
        (("慕尼黑",11.58,48.14),("因戈尔施塔特",11.42,48.77),("兰茨胡特",12.15,48.54)),("乌尔姆","维也纳"),
        (("伊萨尔河农庄",11.85,48.4),("多瑙河谷农庄",12.63,48.88)),
        (infantry(11.67,48.05,"Deroy"),artillery(12.05,48.25),cavalry(11.21,48.55,"Wrede"))),
    NationalStart("den",14,"丹麦—挪威",1,"baltic","#ad6075",(150, 60, 285),"用舰队控制松德海峡",
        (("哥本哈根",12.57,55.68),("克里斯蒂安尼亚",10.75,59.91),("奥胡斯",10.20,56.16)),("哥德堡","斯德哥尔摩"),
        (("西兰岛农田",11.82,55.44),("日德兰农田",9.35,56.17)),
        (frigate(12.65,55.9,"Fischer"),marines(12.35,56.0),infantry(12.57,55.68),infantry(10.75,59.91))),
    NationalStart("nap",15,"那不勒斯王国",2,"italy","#a18abd",(135, 50, 300),"以西西里为后方，争夺半岛港口",
        (("那不勒斯",14.27,40.85),("巴勒莫",13.36,38.12),("巴里",16.87,41.12)),("博洛尼亚","曼托瓦"),
        (("坎帕尼亚农田",14.35,41.03),("普利亚农田",15.62,41.31)),
        (frigate(13.9,40.85),marines(13.7,40.9),infantry(14.27,40.85,"Nunziante"),artillery(13.36,38.12))),
    NationalStart("che",16,"瑞士邦联",1,"danube","#b86e65",(95, 60, 245),"守住高原城镇，向东控制山口",
        (("伯尔尼",7.45,46.95),("苏黎世",8.54,47.38),("卢塞恩",8.31,47.05)),("乌尔姆","布尔诺"),
        (("阿勒河谷农田",7.24,47.04),("图尔高农田",9.05,47.55)),
        (infantry(9.42,47.37),artillery(8.73,47.45),infantry(7.45,46.95))),
    NationalStart("per",18,"恺加波斯",2,"persia","#947aaf",(135, 55, 330),"从扎格罗斯山口进入两河流域",
        (("德黑兰",51.39,35.69),("伊斯法罕",51.68,32.65),("大不里士",46.29,38.08)),("巴格达","大马士革"),
        (("加兹温农田",50.0,36.25),("扎因代河农田",51.52,32.53)),
        (cavalry(45.63,34.47,"Mirza"),infantry(46.2,34.3),artillery(47.1,34.3),infantry(51.39,35.69)),"persian"),
    NationalStart("mar",19,"摩洛哥",2,"atlantic","#ae725b",(105, 40, 275),"从直布罗陀南岸牵制伊比利亚舰队",
        (("非斯",-5.0,34.04),("马拉喀什",-8.0,31.63),("丹吉尔",-5.81,35.77)),("加的斯","塞维利亚"),
        (("塞布河农田",-5.6,34.44),("豪兹平原农田",-7.84,31.53)),
        (frigate(-5.72,35.96),marines(-5.99,35.93),cavalry(-5.65,35.58),infantry(-5.0,34.04,"Slimane")),"maghreb"),
    NationalStart("jap",20,"德川幕府",2,"pacific","#b97686",(165, 85, 355),"从九州出航，控制对马海峡",
        (("江户",139.75,35.68),("大坂",135.5,34.68),("长崎",129.87,32.75)),("釜山","汉城"),
        (("关东农田",139.65,36.11),("筑后农田",130.48,33.22)),
        (frigate(129.25,34.06),marines(129.35,34.01),infantry(130.4,33.58),infantry(139.75,35.68)),"edo"),
    NationalStart("kor",21,"朝鲜王朝",1,"pacific","#7099b9",(125, 50, 320),"从釜山守海峡，掩护汉江流域",
        (("汉城",126.98,37.57),("釜山",129.08,35.17),("平壤",125.75,39.03)),("长崎","大坂"),
        (("汉江稻田",127.3,37.32),("全罗稻田",126.92,35.75)),
        (frigate(129.1,34.62),marines(128.7,34.6),artillery(128.82,35.22),infantry(126.98,37.57)),"joseon"),
    NationalStart("sia",22,"暹罗",2,"mekong","#a18b58",(120, 45, 350),"沿湄南河动员，向西守山口",
        (("曼谷",100.5,13.76),("清迈",98.98,18.79),("呵叻",102.1,14.98)),("仰光","阿玛拉补罗"),
        (("湄南河稻田",100.4,14.4),("彭世洛稻田",100.25,16.76)),
        (infantry(98.65,15.4),cavalry(99.06,15.47),artillery(99.5,14.85),infantry(100.5,13.76)),"siamese"),
    NationalStart("sax",24,"萨克森",2,"danube","#90a26c",(110, 75, 240),"守住易北河渡口，向勃兰登堡展开",
        (("德累斯顿",13.74,51.05),("莱比锡",12.37,51.34),("开姆尼茨",12.92,50.83)),("柏林","马格德堡兵工厂"),
        (("易北河上游农田",13.47,51.25),("莱比锡盆地农田",12.37,51.53)),
        (infantry(13.47,51.59),artillery(13.4,51.34),cavalry(12.66,51.64))),
    NationalStart("pie",26,"撒丁王国",2,"italy","#9a82a3",(105, 45, 240),"从撒丁岛集结，向意大利沿岸登陆",
        (("卡利亚里",9.12,39.22),("萨萨里",8.56,40.73),("奥里斯塔诺",8.59,39.9)),("米兰","博洛尼亚"),
        (("坎皮达诺农田",8.91,39.58),("萨萨里近郊农田",8.65,40.64)),
        (frigate(9.27,43.98),marines(9.38,43.88),infantry(9.12,39.22),frigate(9.78,40.58))),
    NationalStart("egy",27,"埃及行省",2,"nile","#c1a46c",(130, 50, 400),"以尼罗河粮仓支持东地中海作战",
        (("开罗",31.24,30.04),("亚历山大港",29.91,31.2),("达米埃塔",31.81,31.42)),("大马士革","阿勒颇"),
        (("尼罗河三角洲农田",30.95,30.81),("法尤姆农田",30.84,29.31)),
        (infantry(32.31,31.05),cavalry(33.71,31.06),artillery(31.24,30.04,"Mehemet.A"),frigate(30.1,31.65)),"ottoman"),
    NationalStart("alg",28,"阿尔及尔摄政",1,"maghreb","#9d8163",(120, 40, 250),"从奥兰出击，争夺马格里布沿岸据点",
        (("阿尔及尔",3.06,36.75),("奥兰",-0.64,35.7),("君士坦丁",6.61,36.37)),("非斯","丹吉尔"),
        (("米提贾农田",2.8,36.52),("谢利夫河谷农田",1.33,36.15)),
        (frigate(-4.81,35.65),marines(-4.57,35.59),infantry(-0.64,35.7),artillery(3.06,36.75)),"maghreb"),
    NationalStart("sik",29,"锡克帝国",2,"punjab","#ae9054",(125, 65, 315),"用旁遮普骑兵沿河谷南下",
        (("拉合尔",74.36,31.55),("阿姆利则",74.87,31.63),("古杰兰瓦拉",74.18,32.16)),("瓜廖尔","那格浦尔"),
        (("拉维河谷农田",74.12,31.55),("比阿斯河谷农田",75.23,31.49)),
        (cavalry(75.29,29.16),infantry(75.68,29.36),artillery(74.8,30.99),infantry(74.36,31.55)),"indian"),
    NationalStart("vnm",30,"阮朝越南",1,"mekong","#8fa474",(115, 45, 340),"从湄公河三角洲向暹罗湾推进",
        (("顺化",107.59,16.46),("升龙",105.83,21.03),("嘉定",106.70,10.78)),("曼谷","呵叻"),
        (("红河稻田",106.14,20.72),("嘉定稻田",106.28,10.53)),
        (frigate(101.72,12.27),marines(101.91,12.32),infantry(106.70,10.78),infantry(107.59,16.46)),"vietnamese"),
    NationalStart("pap",None,"教皇国",2,"italy","#b49b71",(105, 40, 250),"依托罗马与安科纳守住半岛中部",
        (("罗马",12.5,41.90),("安科纳",13.51,43.62),("佩鲁贾",12.39,43.11)),("博洛尼亚","米兰"),
        (("台伯河谷农田",12.55,42.16),("马尔凯农田",13.23,43.28)),
        (infantry(12.76,43.87),artillery(13.03,43.78),infantry(12.5,41.90))),
    NationalStart("bur",None,"缅甸贡榜王朝",1,"mekong","#9c8069",(115, 50, 325),"从伊洛瓦底河谷向东部山口推进",
        (("阿玛拉补罗",96.05,21.89),("仰光",96.16,16.80),("勃固",96.48,17.34)),("清迈","曼谷"),
        (("伊洛瓦底河稻田",95.45,17.36),("锡当河稻田",96.78,17.63)),
        (infantry(98.18,15.46),cavalry(98.28,15.71),artillery(97.92,16.01),infantry(96.05,21.89)),"siamese"),
    NationalStart("hai",None,"海地",2,"caribbean","#80688e",(85, 35, 230),"守住独立后的西部海港，争夺安的列斯海路",
        (("太子港",-72.34,18.55),("海地角",-72.20,19.76),("莱凯",-73.75,18.20)),("圣胡安","哈瓦那"),
        (("阿蒂博尼特农田",-72.61,19.25),("库尔德萨克农田",-72.10,18.58)),
        (frigate(-70.55,18.05),marines(-70.37,18.12),infantry(-72.34,18.55),infantry(-72.20,19.76)),"spanish_american"),
)

# Field detachments join existing armies at the geographic edge of their theatre.
BORDER_COMMANDS = (
    ("koi","半岛沿岸分舰队","italy","fleet",(frigate(13.45,41.2),)),
    ("tur","巴格达守军","persia","foot",(infantry(44.36,33.33),cavalry(45.03,33.82))),
    ("tur","黎凡特沿岸部队","nile","foot",(infantry(34.31,31.26),frigate(33.44,31.58))),
    ("fra","圣多明各驻军","caribbean","foot",(infantry(-69.90,18.48),frigate(-70.0,18.15))),
    ("mhr","北方骑兵","punjab","horse",(cavalry(76.45,28.37),)),
)
