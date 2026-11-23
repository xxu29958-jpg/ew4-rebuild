# 1805 世界征服的城镇与地图

## 1805 年秋的城市与财政

本剧本以 1805 年 10 月 1 日为行政归属的切面。军事部署、两大阵营和可选战争目标沿用征服玩法。计数单位是开局即能由玩家征税的城市格。另有港口、工坊、马场、粮区与只在图上标出的城镇。维也纳、米兰与热那亚分别由奥地利、意大利王国与法国控制。法国的比利时诸城、莱茵左岸、都灵与热那亚属于当时的直接统治区。佛罗伦萨属伊特鲁里亚王国，日惹有自己的宫廷，两处均不向相邻玩家上缴城市收入。瑞典保有芬兰的奥布、瓦萨和乌莱奥堡。美国已接管新奥尔良和圣路易斯。开普敦直到 1806 年才转归英国。[意大利国家档案](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto) · [热那亚兼并与意大利边界敕令](https://www.napoleon.org/en/history-of-the-two-empires/timelines/napoleons-consecration-and-coronation-in-milan-26-may-1805/) · [路易斯安那移交记录](https://www.nps.gov/articles/u-s-takes-possession-of-louisiana.htm) · [芬兰历史](https://finland.fi/life-society/main-outlines-of-finnish-history/) · [日惹宫城](https://whc.unesco.org/en/list/1671) · [开普行政沿革](https://sahistory.org.za/article/batavian-republic-1803-1806)

地图分别选取人口中心、行政驻地、市场与港口。Chandler 数据的 AD_1800 列记录有估计值的城镇，收录密度因地区而异。补充城镇用历史地图和区域地志定位，人口栏留空。伊犁惠远和吉林乌拉分别按旧城落点。高知、松山保留在四国岛的总图标注，棋盘上可用的陆格容不下两座独立计税城市。受投影压缩，偏远地区一个格子可代表一片腹地。区划修正集中在有明确记录的城市及相邻内陆地带；全图边界仍为近似。[城市资料与数据缺口](https://pmc.ncbi.nlm.nih.gov/articles/PMC4896125/) · [哈佛与复旦 CHGIS](https://gis.harvard.edu/china-historical-gis) · [俄国同期地图](https://www.loc.gov/item/2018693890/) · [1804 年地图集](https://www.davidrumsey.com/luna/servlet/view/all/what/World%2BAtlas/when/1804) · [朝鲜地志](https://www.nl.go.kr/EN/contents/EN31201000000.do)

城市等级影响本格征税和招募。英属印度公司辖区、西属美洲各财政区、日本各藩、清朝西北驻防等只把部分资源折入玩家当期可用的国库。实现采用现有城市等级上限；没有重建藩库、跨洋结算和汇兑时间。等级是剧本参数。人口、城名与归属三个字段独立保留。例如江户、大坂沿用中央城市待遇，金泽、鹿儿岛保留各自的城市与招募地点，按藩城等级开局。苏州织造、图拉兵工、备前窑、波托西矿业等另设可争夺的生产区。工业通用于军需生产，工坊图标也包括纺织与矿冶。[德川大名的财政与收支研究](https://www.jstage.jst.go.jp/article/jrbh/41/0/41_3/_html/-char/en) · [东印度公司收支研究](https://www.sciencedirect.com/science/article/pii/S0014498305000859) · [苏州织造署旧址](https://english.suzhou.gov.cn/szsenglish/szgshg/201611/21f8ff31146443c8bb796eb3017bfc29.shtml) · [波托西](https://whc.unesco.org/en/list/420)

采用 Dormans 的资源流分析，分别记录初始储备、城市税收、工业、粮食和驻军消耗，比较城市照常征收、地方留用和丢失生产区三种情形。测试在实际 C++ 规则上执行。玩家之间的地理差异有意保留，城市数和短局模拟均不能给出整局胜率。[Dormans，Simulating Mechanics to Study Emergence in Games](https://cdn.aaai.org/ojs/12477/12477-52-16005-1-2-20201228.pdf)

初版城镇目录收录 174 处。32 国剧本在这一目录上补充各国首府、区域城镇和生产区。选国图按经纬度落点。216 × 150 格的世界战场用城市、港口和生产设施格表示各地据点。城市与本城的港区只计一座城市。田地继续按田地处理。

新增国家采用 1.00 的常规收入系数。大清采用 0.85，美国在本剧本采用 1.00。引擎用该系数结算金与工业，粮食照原有地块与驻军规则结算。Sng 与 Moriguchi 对清朝和德川时期的比较指出，人口和产出增长没有等比例进入清廷财政。0.85 是实测过的剧本折算值，不能解读成历史税率。对照先禁用地方留用，再与旧版、调整前和调整后的固定种子对局比较，保留同一疆域和城址下的开局结果。[清日财政能力研究](https://gcoe.ier.hit-u.ac.jp/english/research/discussion/2008/gde12-284.html) · [Jaffe 等关于受限策略对照的研究](https://ojs.aaai.org/index.php/AIIDE/article/view/12513)

## 城镇依据

| 资料 | 在游戏中的用途与限度 |
| --- | --- |
| [Meredith Reba、Femke Reitsma、Karen C. Seto 发布的 Chandler 城市人口表](https://figshare.com/articles/dataset/Chandler_Population_Data/2059494) 及[研究说明](https://pmc.ncbi.nlm.nih.gov/articles/PMC4896125/) | 取约 1800 年的城市位置、地名和人口量级。原估计出自 Tertius Chandler, *Four Thousand Years of Urban Growth*, 1987。数据依据 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 使用。本项目节选城市、翻译地名、舍入坐标并对下列条目补订。人口估计决定地图标注次序。 |
| [美国人口普查局，1800 年普查](https://www.census.gov/programs-surveys/decennial-census/decade/decennial-facts.1800.html) | 用当年普查的城市口径校订纽约 60,515 人、费城 41,220 人、巴尔的摩 26,514 人、波士顿 24,937 人和查尔斯顿 18,824 人。 |
| [洪堡《新西班牙王国政治论》，1811 年英译本第二卷](https://darwin-online.org.uk/converted/Ancillary/BeagleLibrary/1811_Humboldt_A787.02.html) | 参照新西班牙考察记载，补入墨西哥湾的韦拉克鲁斯与太平洋岸的阿卡普尔科。两港的人口栏留空。 |
| [Arrowsmith 与 Lewis《新汇通用地图集》，1804 年奥地利图](https://www.davidrumsey.com/maps1150088-31612.html)、[俄国图](https://www.davidrumsey.com/luna/servlet/detail/RUMSEY~8~1~31611~1150087) | 对照中欧与俄国城镇的时代地理背景。旧资料中的布吕恩、伦贝格、普雷斯堡分别对应今天的布尔诺、利沃夫、布拉迪斯拉发。 |
| [俄国总统图书馆的迁都记录](https://www.prlib.ru/history/619516)、[阿姆斯特丹市档案馆](https://www.amsterdam.nl/stadsarchief/canon/windows/26/)、[海牙市档案馆城市史](https://haagsgemeentearchief.nl/images/PDF_bestanden/Publicaties/THE_BRIEFEST_HISTORY_OF_THE_HAGUE_2024_TOEGANKELIJK.pdf) | 1805 俄国政府驻圣彼得堡，巴达维亚共和国政府驻海牙。旧剧本的莫斯科与阿姆斯特丹继续作为城市，世界征服新局采用对应政府驻地。 |
| [新加坡国家文物局关于槟榔屿的馆刊](https://www.nhb.gov.sg/~/media/nhb/files/resources/publications/muse%20sg/bemuse_v4_issue1-vol4_issue1_exploring_the_world_through_artefacts.pdf)、[Raffles, The History of Java](https://www.gutenberg.org/cache/epub/49843/pg49843-images.html) | 区分槟榔屿与城镇乔治市、爪哇与巴达维亚的港区。 |

逐城表在 assets_global/settlements_1805.csv。source_name 保留资料中的检索名。人口空栏表示未采录，不能解释成零人口。部分原剧本据点沿用已有锚点与功能。选取范围优先覆盖六个参战国、开局战区、海外据点和资料收录的大城市。各地史料覆盖程度不同，这份名单用于征服剧本，不能充当全球城市普查。

## 战场换算

同一区域有城址竞争一格时，先落实政府驻地与有依据的港口，再按人口量级分配附近可用格。新增城市优先使用本格或相邻格，并设 150 公里上限。已有部队、城市与桥梁的位置受到保护。京都与大坂、金斯敦与皇家港等近邻在实地的距离往往小于一格；选国图保留实际地理关系。点地图放大，拖动查看同一地区，再点一次回到总览。

城市的阵营颜色、经济产出及胜利目标由 32 国征服剧本确定。部分城镇由中立地方势力控制。图面设色表现游戏中的实际控制范围。战役部队取自经典剧本的数据，属于跨年借用；地方城图是区域建筑风貌插画。地图中没有为每座城考证每幢建筑或完整复原 1805 年逐日国界。

## 32 国的开局经济

逐地的补充数据在 assets_global/districts_1805.csv。新增城市以 Chandler 的 AD_1800 列为据，记录原检索名、约 1800 年的人口与坐标。武昌汉口合用原表 Wuhan 的区域估数。战役尺度下，相邻集镇可以合用一处据点。补充地区在已有部队和旧据点就位后择格，港口须连接海洋且邻接本国陆地。压缩较大的区域按一个当地格宽择位，允许的地理偏移最高 225 公里。

工业包括矿冶、手工业和军需生产。粮食是能交给军队使用的供给。1 至 3 级农田每回合分别出产 5、15、40 粮。首回合用国库储备，次回合起按持有的地块结算，军队驻留也要吃粮。国库、设施等级和招募费用均为游戏单位。ScenarioDistrict 表示依托当地城镇或地貌设定的征服剧本产区。各国轮流行动、技术与经济将领会影响结算。

大运河沿线的漕粮、瑞典的铁、挪威的铜和新西班牙的矿业分别落实在可易手的格子上。工业设施在战棋中兼作炮兵生产点。马拉塔和锡克另有马场，可在马场招骑兵。[大运河](https://whc.unesco.org/en/list/1443/) · [恩厄尔斯贝里](https://whc.unesco.org/en/list/556/) · [勒罗斯](https://whc.unesco.org/en/list/55/) · [瓜纳华托](https://whc.unesco.org/en/list/482/) · [巴希奥农业](https://sic.cultura.gob.mx/ficha.php?table=fondo_editorial&table_id=2850) · [铁桥峡谷](https://whc.unesco.org/en/list/371/) · [厄尔士山矿区](https://whc.unesco.org/en/list/1478/)

设计检验沿用 MDA 对规则与实际局势的区分。在同一张棋盘测量首回合能买什么、守军的粮食消耗、易手后的收益转移，以及等待收入后是否能转投其他兵种。大国同时支撑多线军队，小国的开局侧重一项能持续经营的优势。两者的国库和产区由此分开调节。[Hunicke、LeBlanc、Zubek 的 MDA 论文](https://www.cs.northwestern.edu/~hunicke/pubs/MDA.pdf)

## 制图与美术

地形晕渲采用 Natural Earth 的 [1:50m Shaded Relief](https://www.naturalearthdata.com/downloads/50m-raster-data/50m-shaded-relief/)，河流取自 [1:50m Rivers and Lake Centerlines](https://www.naturalearthdata.com/downloads/50m-physical-vectors/50m-rivers-lake-centerlines/)。Natural Earth 数据为公有领域。河流线只表达地理位置，渡河与桥梁沿战场规则处理。

普通城市和港口按地区选用 18 款建筑插画，涉及清代街市、江户町屋、朝鲜韩屋、爪哇木屋、奥斯曼商旅院、萨赫勒土筑聚落、殖民港埠等。首都、兵工厂、马厩和农田沿用其专属图形。底图使用另行生成的铜版纸纹、水纹、丘陵线刻和树丛。军令册封面和帆舰版画用于界面。文字、城名、旗帜、部队、经济数字、操作按钮和地块控制权由游戏实时绘制。


## 战役尺度与渡口

从巴黎到土伦相距 15 格，经典欧洲同一段为 14 格。各地农业区按规模使用原版农田各等级的收入，供养扩图后需要连续行军的开局部队。玩家长按目的地可查看实际行军路线。各国的战区图保留开局目标与部队位置。

美因茨浮桥和雷根斯堡石桥各占一条可从两岸通行的格边。位置按世界棋盘尺度概括。渡河消耗沿用战役规则。[美因茨市桥史](https://www-aufbau.mainz.de/angebote-entdecken/zu-gast-in-mainz/sehenswertes/theodor-heuss-bruecke) · [雷根斯堡石桥](https://tourismus.regensburg.de/en/experience-discover/sightseeing-unesco-world-heritage/stone-bridge)

### 《1805》战区版（地图 3205）全球 19 战区与 32 国全覆盖纵深重设计

相对保留经典世界征服格局的 `world1805-v3.btl`（地图 1805），作为玩家进入“1805 全球征服”默认生效的 `world1805-theater.btl`（地图 3205）通过 `FocalProjection.theater_1805()` 与 `tools/theater_depth_layout.py` 对全球全部 19 个战区与全部 32 个国家执行可验证的纵深扩展，同时保持 `world1805-v3.btl` 比特级不变及既定锚点格位稳定：
- **全球多洲分段经纬展宽**：除上多瑙河走廊（5°E–26°E，乌尔姆→维也纳 10 格增至 14 格）外，分带重算新西班牙—密西西比（-105°W–-83°W）、伊比利亚—比利牛斯（-5.6°W–1.7°E）、东欧—巴尔干—安纳托利亚—黎凡特—波斯（29.5°E–58°E）、印度旁遮普—德干—恒河（71°E–86°E，德里→阿格拉 1→3 格、阿格拉→贝拿勒斯 6→7 格）、中南半岛—华中—长江平原（95°E–126.5°E）及华南—北印—埃及—波斯湾（20°N–30.5°N）、波河—亚平宁—巴尔干（41.6°N–45.8°N）纬向走廊。
- **32 国全覆盖新增 51 处 1805 纵深城镇与要塞（0 城丢失）**：恢复土伦海岸落点，并按三批次覆盖全部 32 国与 19 个全球战区：
  - 批次 1（莱茵—低地—中欧—北意—阿尔卑斯）：科布伦茨、南锡、贝桑松、阿莱桑德里亚、维罗纳、克拉根福、特伦托、布雷西亚、库尔、茨维考。
  - 批次 2（伊比利亚—波罗的海—斯堪的纳维亚—波俄）：巴达霍斯、布尔戈斯、潘普洛纳、法鲁、格罗德诺、莫吉廖夫、布列斯特、卢布林、科尔贝格、卡尔马、奥尔堡。
  - 批次 3（巴尔干—近东—北非—南意、印度德干/旁遮普、中南半岛—东印度—东亚、北美—加勒比—南美）：贝尔格莱德、尼什、耶路撒冷、克尔曼沙赫、坦塔、比斯克拉、得土安、塔兰托、努奥罗、里米尼、多佛、迈索尔、奥兰加巴德、萨塔拉、木尔坦、白沙瓦、大城、尖竹汶、清化、东吁、万隆、巨港、保定、襄阳、常德、大田、骏府、里士满、萨凡纳、雅克梅勒、库里蒂巴、蒙得维的亚。
- **全球战略河流渡口桥梁**：在波河、维斯瓦河、易北河、埃布罗河、塔霍河、第聂伯河、尼罗河、底格里斯河、印度河、萨特莱杰河、恒河、纳尔默达河、戈达瓦里河、伊洛瓦底江、湄南河、湄公河、长江、黄河、密西西比河、俄亥俄河、圣劳伦斯河与巴拉那河关键渡口补全对称双岸桥梁边。

## 矢量制版

首批六张生成原画分为 25 份可独立编辑的 SVG：主菜单扉画 1 份、城镇 18 份、地图纹样 4 份、军令册封面与帆舰版画 2 份。每份 SVG 由实心色块及曲线路径构成。城镇在构建中转换为 Android VectorDrawable，由战场按镜头比例绘制。地理底图和大面积界面底图使用从这些矢量稿导出的纹样与印版，运行时与地理数据、国界、文字和点击区域组合。修改 SVG 后可执行 python tools/campaign_print_assets.py --render 重新制版。普通构建验证矢量稿和制版产物的内容摘要。

## 1805 年的军马、河岸与部队服饰

开局新增七处能补充军马的地点。英国豪恩斯洛是 1793 年设立的骑兵营，西班牙科尔多瓦是皇家马厩，普鲁士特拉克嫩、葡萄牙阿尔特、瑞典斯特伦斯霍尔姆是马匹繁育机构。清朝察哈尔是跨越大片土地的官牧区，日本盛冈藩的御野包括多处牧场。地图将一处机构或一组牧场压缩到一个可操作格。等级是游戏折算，史料只支持机构的年代、地点和职能。[Historic England 豪恩斯洛考古区报告](https://historicengland.org.uk/content/docs/planning/apa-hounslow-2023-pdf/) · [科尔多瓦市旅游部门](https://www.turismodecordoba.org/caballerizas-reales/) · [特拉克嫩协会](https://www.trakehner-verband.de/verband/jubilaeumsjahr/mythos-der-elchschaufel/) · [Alter Real](https://alterreal.pt/quem-somos/) · [瑞典国家房地产局](https://www.sfv.se/vara-fastigheter/sverige/vastmanlands-lan/stromsholms-ridskola) · [察哈尔牧政研究](https://austriaca.at/0xc1aa500e_0x001e1cff.pdf) · [岩手县立图书馆](https://www.library.pref.iwate.jp/kids/kids_kyoudo/kyoudo_06.pdf)

法国勒潘马场在革命期间停办，1806 年重开，因此未作为 1805 年新设点。缺少已建模马场的国家仍可用国库资金改革陆军组织，再从本国城市单独付费征募初级轻骑。马场可以供应更高等级的骑兵。按照 MDA 将机制与玩家体验联系起来，这里用三种实际操作检验战略选择：把同一笔预算用于改革、直接在已有马场补充骑兵，或继续购买步兵。设施的历史存在、设施等级和规则价格分别记录。[勒潘国家马场教学档案](https://www.haras-national-du-pin.com/userfiles/fiches_pedago_4eme_3eme_hnp.pdf) · [Hunicke、LeBlanc、Zubek，MDA](https://users.cs.northwestern.edu/~hunicke/pubs/MDA.pdf)

河网从 Natural Earth 河流中心线投影到相邻陆格之间，沿用原有的渡河停步规则。另取较详细的永定河、伏尔塔瓦河。黄河下游按 1855 年北徙前经徐州、清口、云梯关的南道概括。卢沟桥只匹配永定河的河岸边，巴黎新桥匹配塞纳河，伦敦桥匹配泰晤士河。数字表示地图规则边的覆盖程度。地形以高程起伏、已定位的农业区及有名称的草原修正，全球 1805 年林地范围还有待考证。[Natural Earth 1:50m](https://www.naturalearthdata.com/downloads/50m-physical-vectors/50m-rivers-lake-centerlines/) · [Natural Earth 1:10m](https://www.naturalearthdata.com/downloads/10m-physical-vectors/10m-rivers-lake-centerlines/) · [淮安地方史资料](https://zx.huaian.gov.cn/col/14169_262675/art/17619264/1763431376876EdbHABVd.html) · [北京丰台卢沟桥史](https://www.bjft.gov.cn/fengtaibao/html/2023-03/03/content_9505_15862436.htm) · [伦敦博物馆桥史](https://www.londonmuseum.org.uk/collections/london-stories/london-bridge/) · [巴黎市政桥名档案](https://opendata.paris.fr/explore/dataset/denominations-emprises-voies-actuelles/table/?q=Pont+Neuf)

### 1805 年战场步兵的造型依据

游戏为下列八支军队绘制整身待命、迈步、换步、举枪四个姿势。图像为依据资料生成并整理的游戏美术。一个兵模代表一个有据可查的装束实例。队列人数、人物比例和动作衔接按六角格的显示尺度调整。

| 游戏部队 | 轮廓与考据依据 |
| --- | --- |
| 大清普通步兵 | William Alexander 在使团访华期间观察的舟山兵，宽檐斗笠、长衣、宽裤和裹腿在站立和迈步时均可辨认。该例用于普通步兵，八旗和地方营伍另有不同装束。[Wellcome Collection，L0051929](https://wellcomecollection.org/works/rxhmdn7a) · [《The Costume of China》，1805](https://www.fulcrum.org/concern/file_sets/zk51vk26r) |
| 海地普通步兵 | Rainsford 1805 年著作卷首 Barlow 版画右侧的士兵，取短军衣、浅色裤、深护腿、帽饰与羽饰。原版画为单色，军衣与饰边配色属美术推定。[原书卷首图，第 12 页](https://www.haiti-now.org/wp-content/uploads/2017/05/1805-An-historical-account-of-the-black-empire-of-Hayti-comprehending-a-view-of-the-principal-transactions-in-the-revolution-of-Saint-Domingo-with-its-antient-and-modern-state.-Part-1.pdf#page=12) · [美国国会图书馆书目](https://www.loc.gov/item/02012395/) |
| 法国、英国线列步兵 | 法国采用改用筒帽前的双角帽、蓝上衣和浅色翻襟。英国采用红上衣、白色交叉背带和当期的直筒高帽。两国分别绘制队服、全身轮廓和动作。[法国陆军博物馆](https://actualites.musee-armee.fr/evenements/le-campement-de-la-grande-armee-episode-1-sequiper/) · [Fondation Napoléon](https://www.napoleon.org/histoire-des-2-empires/articles/le-paquetage-du-fantassin-napoleonien) · [Fort York 关于英军步兵帽的考证](https://fortyorkfoundation.ca/newsletter/to-top-it-all-off-british-line-infantry-headdress-in-the-war-of-1812/) |
| 奥地利、巴伐利亚线列步兵 | 奥地利选德语区线列步兵的白军衣和 1798 式带脊头盔。巴伐利亚用浅蓝军衣及 1800 年开始装备的 Raupenhelm，省略 1806 年王国徽章。[德国国家博物馆 W1531](https://19jh.gnm.de/wisski/navigate/5093/view) · [Baird 关于奥军的博士论文](https://etheses.whiterose.ac.uk/id/eprint/31909/1/Baird_204038989_ThesisClean.pdf) · [巴伐利亚陆军博物馆](https://www.armeemuseum.de/en/180-objekt-raupenhelm.html) |
| 德川幕府、朝鲜王朝普通步兵 | 江户枪足轻采用浅阵笠、轻甲和草鞋。朝鲜士兵取普通军人的低檐毡帽、长褂、束带和窄袖。服饰的形制据馆藏及研究，军衣配色作棋盘尺度概括。[大都会艺术博物馆阵笠 2018.833.15](https://www.metmuseum.org/art/collection/search/27593) · [韩国国立民俗博物馆](https://folkency.nfm.go.kr/en/topic/detail/7033) · [据 1790 年《军服图》研究朝鲜后期士兵服饰](https://kci.go.kr/kciportal/landing/article.kci?arti_id=ART002424241) |

马拉塔轻骑与旁遮普精锐骑兵沿用原有骑乘动作，分别绘制营地骑手的缠巾和 Akali 的高裹深蓝头巾。地图的小旗始终显示部队实际所属国家。[James Forbes 骑手图，耶鲁馆藏目录](https://ead-pdfs.library.yale.edu/11734.pdf) · [Anglo Sikh Museum](https://www.anglosikhmuseum.com/akali-turban/)

### 世界征服的骑兵、炮组、舰队与驻防

旧战局里已经登上内湖的部队使用低舷无桅渡船，乘员穿部队所属国的军衣。八种浅水舟形属于游戏对区域水运的美术概括。新部队仍按地图可通航水域登船。

以上八国的四姿势步兵继续用于线列步兵。32 国各有五种步兵、三种骑兵、四种炮组、三种木造军舰和一种运输船的整身插画。看骑手的头盔、外衣、武备和鞍具区分轻骑、重骑、近卫骑兵。轻炮、重炮分别表现炮架和轮径，攻城炮与火箭队有各自的炮组轮廓。开火时切换到该兵种的动作。征募、地块详情和行军共用这些造型，守军穿本国军服。游戏保留三个编队等级和原有价格、兵科、编制与生产限制。

| 取材范围 | 影响造型的资料与界限 |
| --- | --- |
| 大清、日本、朝鲜 | 英国使团画稿同时记录了清军骑射、战船和虎门炮台。江户阵笠和朝鲜军服见上表。朝鲜板屋船取高起战斗甲板和桨位，清代战船取高艉与硬帆。采集地点、舰型和用途决定参考价值。[马戛尔尼使团图册](https://searcharchives.bl.uk/catalog/040-003280428) · [韩国国立海洋博物馆](https://www.mmk.or.kr/mobile/eng/?folder=collection&idx=1154&page=view&type=search) · [韩国军事史研究](https://journal.kci.go.kr/imhc/archive/articleView?artiId=ART003219757) |
| 海地、美国、英国、法国、西班牙、葡萄牙 | 加勒比海轻船取纵帆船体，法国与英国护卫舰取同时代船图的横帆、炮列与舷高。海地原书版画为单色，重骑、舰旗与阵地炮的具体配色属重建。美国采用早期共和国军装，葡萄牙采用改革前的双角帽轮廓。[海地 1805 年原书](https://www.loc.gov/item/02012395/) · [法国护卫舰原图](https://www.rmg.co.uk/collections/objects/rmgc-object-66624) · [1805 年护卫舰图](https://www.rmg.co.uk/collections/objects/rmgc-object-66307) · [美国陆军服装史](https://history.army.mil/html/museums/uniforms/survey_uwa.pdf) · [葡萄牙军服史料](https://www.arqnet.pt/exercito/evluninf.html) |
| 巴达维亚、瑞典、丹麦－挪威、俄国、普鲁士、奥地利、巴伐利亚、萨克森、瑞士 | 各自选择一套地方军队轮廓。荷兰参考巴达维亚时期馆藏，瑞典参考 m/1802 军服。萨克森使用相邻年代图版。沿海舰队、群岛桨炮艇和内河货船分别绘制。[荷兰国家军事博物馆](https://collectie.nmm.nl/nl/collectie/?q=uniform&selected_facets=person_keyword_exact%3ABataafse+Leger+%281795-1806%29) · [瑞典国家军事史博物馆军服研究](https://sfhm.se/wp-content/uploads/2021/11/SFHM-skriftserie_Svenska-armens-uniformer-del2-Infanteriet.pdf) · [萨克森图版书目](https://catalogue.bnf.fr/ark:/12148/cb40357064z) · [瑞士军史研究](https://aseaa.ch/wp-content/uploads/2021/12/Revue_7.pdf) |
| 意大利王国、那不勒斯、撒丁、教皇国、奥斯曼、阿尔及尔、摩洛哥、埃及、波斯 | 地中海舰种区分三角帆快船与深舷炮舰。奥斯曼新军和既有部队保留不同衣制。波斯骑兵取自早期卡扎尔军制，统一的近卫外观属游戏概括。同类炮在不同地区也可使用输入的炮架。[意大利王国军队研究](https://www.altaterradilavoro.com/wp-content/uploads/2021/02/Lesercito_del_Regno_dItalia_1805_1814.pdf) · [Shaw 对塞利姆三世新军的研究](https://psi424.cankaya.edu.tr/uploads/files/Shaw%2C%20The%20Nizam-i%20Cedid%20Army%20under%20Sultan%20Selim%20III%2C%201789-1807%20%281965-1966%29.pdf) · [《伊朗百科全书》卡扎尔军队](https://www.iranicaonline.org/articles/army-v/) · [纽约公共图书馆军服图集](https://digitalcollections.nypl.org/collections/the-vinkhuijzen-collection-of-military-uniforms) |
| 马拉塔、锡克、暹罗、缅甸、越南 | 马拉塔沿海轻船与武装 grab 采用不同舰艏、桨位与索具。锡克骑兵取缠巾与护具。伊洛瓦底江桨船与远洋船采用不同船体。暹罗与越南部分船型借用十九世纪初访使所见，越南兵装另有 1793 年人物画。[马哈拉施特拉地方志](https://www.gazetteers.maharashtra.gov.in/cultural.maharashtra.gov.in/english/gazetteer/KOLABA/his_maratha_period.html) · [华莱士典藏锡克头盔](https://www.wallacecollection.org/explore/explore-in-depth/the-sikh-empire/sikh-arms-armour/spotlight-arms-armour/turban-helmet/) · [Symes 缅甸使团记](https://www.burmalibrary.org/docs09/4.1Symes-red.pdf) · [Crawfurd 暹罗、越南使团记](https://www.sabrizain.org/malaya/library/embassysiam.pdf) · [英国皇家学会 1793 年越南士兵图](https://prints.royalsociety.org/products/cochin-chinese-soldier-rs-10738) |

港口、火炮和舰体可以通过贸易与改革获得。为内陆国家绘制的远洋主力舰、各国后期的机枪、装甲车和铁甲舰，都是玩家改变发展路线后可能看到的装备。七类后期机械或工事采用六套地区形制，再配所属国家的乘员或守军。资料能支持时代、地区或实物形制时，游戏依此取材。精确到某团某年的颜色、后期舰艇的虚构谱系、全部 32 国的精确编制和每幅插画中的细节尚无逐项史证。所有图为原创生成和整理后的游戏美术。
