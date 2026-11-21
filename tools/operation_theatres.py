"""Opening corps and geographic command sectors for the fictional six-power scenario.
Indices refer to the individual deployments in world_tactical_1805. The compiler
uses their actual allocated hexes; an omitted or repeated army is an error.
"""
# Name, central meridian, latitude and width in degrees. Latitude determines local aspect.
THEATRES = {
    "baltic": ("波罗的海战区",17,55.5,45),
    "deccan": ("德干战区",77,21,36),
    "brazil": ("南大西洋战区",-41,-18,45),
    "america": ("北美东岸战区",-76,38,38),
    "china": ("东亚沿海战区",116,31.8,62),
    "levant": ("黑海海峡战区",31,42,33),
    "danube": ("中欧战区",9.3,48.7,32),
    "atlantic": ("伊比利亚战区",-5.8,37.6,22),
    "east": ("东欧战区",29.3,54.7,42),
    "caribbean": ("加勒比战区",-86,21.2,40),
    "java": ("东印度战区",106,-1.8,43),
    "india": ("印度洋战区",70,-4,103),
}
HOME = ("danube","atlantic","danube","atlantic","danube","java","baltic","levant","america","atlantic","baltic","china","deccan")
# Each lead counter sits on its first unit. Destinations depict scenario aims.
CORPS = {
    "fra": [
        ("拿破仑主力","danube","gun",[0,2,9,10],"乌尔姆"),
        ("达武军团","danube","gun",[1,4],"乌尔姆"),
        ("拉纳军团","danube","horse",[8,3],"斯特拉斯堡"),
        ("布雷斯特舰队","danube","fleet",[5],None),
        ("维尔纳夫舰队","atlantic","fleet",[6],None),
        ("法兰西岛分舰队","india","fleet",[7,11],None)],
    "gbr": [
        ("纳尔逊舰队","atlantic","fleet",[0,1],"加的斯"),
        ("英国本土守军","danube","foot",[2],None),
        ("西印度分舰队","caribbean","fleet",[4,3,8],"哈瓦那"),
        ("海峡分舰队","java","fleet",[5,6,9],None),
        ("马德拉斯驻军","india","foot",[7],None)],
    "aus": [
        ("乌尔姆军团","danube","foot",[0,1,2],"斯特拉斯堡"),
        ("卡尔大公军团","danube","foot",[3,4,5],"乌尔姆")],
    "spa": [
        ("格拉维纳舰队","atlantic","fleet",[0,1,2],"加的斯"),
        ("马德里驻军","atlantic","foot",[3],None),
        ("哈瓦那分舰队","caribbean","fleet",[5,4,7],"金斯敦"),
        ("新西班牙驻军","caribbean","foot",[6],None)],
    "rus": [
        ("库图佐夫军团","danube","foot",[0,2],"斯特拉斯堡"),
        ("巴格拉季昂前卫","danube","horse",[1,5],None),
        ("基辅守备军","east","foot",[3],None),
        ("莫斯科驻军","east","foot",[4],None)],
    "ned": [
        ("爪哇分舰队","java","fleet",[0,5],"马六甲"),
        ("巴达维亚守备军","java","foot",[1,2],"巴达维亚"),
        ("荷兰本土军团","danube","foot",[4,3],None)],
}
# Cartographic sectors describe the game board, independent of national borders.
SECTORS = {
    "danube": ([[(5,55),(5.8,51),(6.1,48),(4.7,44)],[(13.3,54),(13.1,51),(13.5,47.8),(15.4,44)]],
               [("法兰西后方",1.7,50.5),("莱茵正面",9.2,51.1),("多瑙防区",18.5,51.1)]),
    "atlantic": ([[(-11,43),(-9.8,39),(-8.5,35),(-7.7,32)]],
                 [("大西洋巡弋区",-12.7,39.7),("伊比利亚防区",-3.7,40.6)]),
    "east": ([[(24,62),(26,57),(25.4,52),(25,46)]],
             [("中欧接应区",17.7,56.5),("俄国本土",34.7,57.3)]),
    "caribbean": ([[(-88,32),(-88.5,26),(-87,21),(-85,14)],[(-77,30),(-77,24),(-75,18),(-73,12)]],
                  [("新西班牙",-98,25),("古巴海域",-83,26),("安的列斯",-73.5,21)]),
    "java": ([[(101.5,8),(102.5,3),(104,-1),(104,-10)]],
             [("马六甲海峡",100.2,3.2),("爪哇海防区",110.4,-2.8)]),
    "india": ([[(43,-9),(67,-7),(83,-5),(105,-8)]],
              [("印度沿岸",73,10),("西南印度洋",59,-15)]),
}


SECTORS.update({
    "baltic":([], [("波罗的海",18.6,56.1)]),
    "deccan":([], [("德干高原",76.3,19.4)]),
    "brazil":([], [("巴西沿岸",-40,-19)]),
    "america":([], [("切萨皮克湾",-76,37.1)]),
    "china":([], [("珠江口",113.7,22.2),("长江口",121.8,31.3)]),
    "levant":([], [("黑海",33,43),("博斯普鲁斯",29.1,41.1)]),
})
CORPS.update({
    "pru":[("勃兰登堡军","baltic","foot",[0,1,2],"柏林"),("波罗的海分队","baltic","fleet",[3,4],"哥德堡")],
    "tur":[("海峡守军","levant","foot",[0,1,2],"君士坦丁堡"),("黑海分队","levant","fleet",[3,4],"基辅")],
    "usa":[("波托马克军","america","foot",[0,1,2],"华盛顿"),("东岸分舰队","america","fleet",[3,4],"金斯敦")],
    "por":[("塔霍河口军","atlantic","fleet",[0,1,2,3],"加的斯"),("巴西守军","brazil","foot",[4],None)],
    "swe":[("南方分舰队","baltic","fleet",[0,2,3],"柏林"),("瑞典近卫军","baltic","foot",[1,4],"斯德哥尔摩")],
    "chi":[("珠江水陆营","china","foot",[0,1,2],"广州"),("京畿守军","china","foot",[3,4,5],"福州")],
    "mhr":[("德干骑兵","deccan","horse",[0,2,4],"孟买"),("高原守军","deccan","foot",[1,3],"那格浦尔")],
})
CORPS["gbr"].extend([("南海分舰队","china","fleet",[10],None),("北美巡洋队","america","fleet",[11],None),("孟买守军","deccan","foot",[12],None)])
CORPS["rus"].append(("黑海舰队","levant","fleet",[len([i for unit in CORPS["rus"] for i in unit[3]])],None))
CORPS["spa"].append(("边境守军","atlantic","foot",[8],None))

from world_national_openings import BORDER_COMMANDS, STARTS
THEATRES.update({
    "italy":("意大利半岛",12,42.4,32), "maghreb":("马格里布沿岸",-1,35.6,37),
    "persia":("两河与波斯",47.6,35.3,46), "pacific":("朝鲜海峡",131,35.8,42),
    "mekong":("中南半岛",102,15.5,41), "punjab":("旁遮普",74.9,30.4,37),
    "nile":("尼罗河与黎凡特",32.8,31.4,39),
})
HOME+=tuple(s.theatre for s in STARTS)
for state in STARTS:
    lead=state.formation[0].unit.kind
    branch={15:"fleet",6:"horse",10:"gun"}.get(lead,"foot")
    title=state.name+("分舰队" if branch=="fleet" else "前卫")
    home_force=(state.name+"守备队",state.theatre,"foot",list(range(2,len(state.formation))),state.towns[0][0])
    CORPS[state.tag]=[(title,state.theatre,branch,[0,1],state.capture[0]),home_force]
for key in ("italy","maghreb","persia","pacific","mekong","punjab","nile"):
    SECTORS[key]=([],[])

for tag,title,theatre,branch,detachment in BORDER_COMMANDS:
    first=sum(len(command[3]) for command in CORPS[tag])
    CORPS[tag].append((title,theatre,branch,list(range(first,first+len(detachment))),None))
