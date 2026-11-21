# 1805 年秋的城市、税源与开局

以 1805 年 10 月 1 日为行政参考日。世界征服保留两大游戏阵营和架空战争目标。表内“城”指开局能收城市税的地块。港口、工坊、粮区和地图标注另计。此前 211 个计税城格，这版有 392 个。

## 法国原来的 22 城

原本土 14 城为巴黎、图尔、波尔多、马赛、鲁昂、南特、里尔、图卢兹、梅斯、奥尔良、土伦、格勒诺布尔、第戎、兰斯。低地与莱茵左岸 5 城为布鲁塞尔、安特卫普、根特、科隆、美因茨。意大利西北的都灵、热那亚和印度洋法兰西岛的路易港合计 3 城。本轮加入日内瓦，合计 23 城。里昂和斯特拉斯堡在本剧本承担专门设施功能，布雷斯特承担港口功能。它们同样出现在战场上。[拿破仑基金会整理的 1805 敕令与时间表](https://www.napoleon.org/en/history-of-the-two-empires/timelines/napoleons-consecration-and-coronation-in-milan-26-may-1805/) · [日内瓦州档案，终结法国统治的过程](https://archives-etat-ge.ch/page_de_base/9-la-restauration/)

## 地图如何进入财政

先用城市观测、地区地志和同期地图定点，再按秋季行政背景分配游戏控制者。Chandler 只给部分城镇提供 1800 年人口，区域资料用于补入遗漏的城镇。资料留空的地方没有插值人口。清朝的吉林乌拉与伊犁惠远使用历史城址。领地轮廓及国别开战关系仍有剧本抽象。[Reba 等论文，地域收录及观测年份的缺口](https://pmc.ncbi.nlm.nih.gov/articles/PMC4896125/) · [复旦与哈佛中国历史地理信息系统，时序及 1820 年断面](https://gis.harvard.edu/china-historical-gis) · [霍城县公布的惠远城历史资料](https://www.xjhc.gov.cn/xjhc/c116857/202306/209afeb65fc74d10b3f8ba1c8dd2695a.shtml)

海外财政与藩镇的税源在本地先有支出。用现有城市等级表达部分留用；市场规模和上缴总量分别处理。收复城市会恢复该格收入，普通游戏升级沿用原机制。清代税收研究给出低人均征收能力的方向；0.85 仅为本次调试值，作用于金与工业。新增席位默认 1.00，避免复制普鲁士模板的加成。[东印度公司与英国国际收支 1757—1812](https://www.sciencedirect.com/science/article/pii/S0014498305000859) · [德川大名的收支与财务安排](https://www.jstage.jst.go.jp/article/jrbh/41/0/41_3/_html/-char/en) · [清朝与德川财政](https://gcoe.ier.hit-u.ac.jp/english/research/discussion/2008/gde12-284.html)

## 32 个势力

城市数从上一份已交付包逐格读出。每回合收入由实际 C++ 规则结算，含初始将领、设施和国别倍率。粮食栏为总产量，净粮须扣除驻军粮耗。

| 势力 | 旧城 → 新城 | 金 / 工 / 粮收入 | 驻军耗粮 | 历史依据及本局取舍 |
|---|---:|---:|---:|---|
| 法国 | 22 → 23 | 311 / 34 / 160 | 143 | 法国原来已密集收录本土及兼并区。保留热那亚、都灵和莱茵左岸；补入 1798 年并入法国的日内瓦。米兰的财政独立。 [拿破仑基金会整理的 1805 敕令与时间表](https://www.napoleon.org/en/history-of-the-two-empires/timelines/napoleons-consecration-and-coronation-in-milan-26-may-1805/) |
| 英国 | 18 → 32 | 455 / 79 / 150 | 141 | 按不列颠、爱尔兰、加拿大与印度公司辖区区分。德里、阿格拉在第二次英马战争后归公司控制；勒克瑙和海得拉巴继续由当地政权控制。 [英印测量局史料，1805 政治地图](https://archivenepal.s3.amazonaws.com/digitalhimalaya/collections/rarebooks/downloads/HRSA_02.pdf) |
| 奥地利 | 8 → 22 | 253 / 41 / 95 | 73 | 按奥地利本部、波希米亚、匈牙利、特兰西瓦尼亚及亚得里亚海沿岸选点。威尼斯在 12 月和约以前归奥地利。布达和佩斯在此比例尺合为一格。 [Arrowsmith 与 Lewis，1804 奥地利图](https://www.davidrumsey.com/maps1150088-31612.html) |
| 西班牙 | 26 → 34 | 322 / 40 / 95 | 82 | 西班牙本土与新西班牙、安第斯、拉普拉塔等财政区分开。保留当地的招募点，对海外财政汇入国库的能力分级；波托西采矿另设生产格。 [洪堡对新西班牙经济、城镇与矿业的当时调查](https://darwin-online.org.uk/converted/Ancillary/BeagleLibrary/1811_Humboldt_A787.02.html) |
| 俄国 | 12 → 28 | 269 / 38 / 135 | 86 | 增加伏尔加、乌拉尔、西伯利亚与黑海诸行政、贸易据点，俄国纵深延伸至托博尔斯克和伊尔库茨克。芬兰西部与南部的瑞典城市单列。 [美国国会图书馆馆藏俄帝国行政地图](https://www.loc.gov/item/2018693890/) |
| 巴达维亚 | 6 → 8 | 158 / 19 / 70 | 65 | 荷兰本土、爪哇直属据点与开普均有收入。日惹苏丹的宫廷独立于直属征税点，开普仍处于 1803—1806 年巴达维亚管治期。 [巴达维亚治下的开普，1803—1806](https://sahistory.org.za/article/batavian-republic-1803-1806) |
| 普鲁士 | 5 → 13 | 174 / 26 / 95 | 54 | 补入西里西亚、波森和波兰瓜分之后的若干辖区；华沙、波森、托恩和但泽均按 1807 年以前的格局处理。 [同期波兰与普鲁士地图](https://www.davidrumsey.com/luna/servlet/detail/RUMSEY~8~1~31554~1150033) |
| 奥斯曼 | 9 → 27 | 270 / 33 / 135 | 98 | 沿巴尔干、安纳托利亚、叙利亚和两河流域补城。巴格达、约阿尼纳及阿卡等地方中心按有限财力上解处理。埃及和阿尔及尔在剧本中各有席位。 [奥斯曼地区、市场与城市网络](https://www.metmuseum.org/essays/the-greater-ottoman-empire-1600-1800) |
| 美国 | 6 → 12 | 130 / 14 / 80 | 54 | 从五大东岸港市延伸到内陆的匹兹堡、路易维尔，另计路易斯安那移交后的圣路易斯与新奥尔良。没有将整个割让区按等密度铺城。 [美国国家公园管理局，路易斯安那领地移交](https://www.nps.gov/articles/u-s-takes-possession-of-louisiana.htm) |
| 葡萄牙 | 6 → 11 | 99 / 6 / 80 | 54 | 葡萄牙本土补科英布拉、埃武拉；巴西沿大西洋和亚马孙河口补圣保罗、圣路易斯、贝伦。保留 1808 年王室迁驻里约以前的里斯本首都格局。 [Carey 巴西图，1814，校核既有城址](https://www.davidrumsey.com/maps3359.html) |
| 瑞典 | 3 → 9 | 97 / 17 / 80 | 54 | 补入奥布、瓦萨、乌莱奥堡及瑞典本土城市。此时芬兰仍属瑞典；维堡一带有更早的边界变迁，不能把今天的整个芬兰一并归入。 [芬兰外交部历史概述](https://finland.fi/life-society/main-outlines-of-finnish-history/) |
| 大清 | 18 → 42 | 419 / 51 / 150 | 64 | 江南的水运与丝织、内陆省城、台湾府、东北和西北驻防分别选点。西北驻防限制初始城市税级，保留在当地征募和争夺据点的价值。 [复旦与哈佛中国历史地理信息系统，时序及 1820 年断面](https://gis.harvard.edu/china-historical-gis) |
| 马拉塔 | 4 → 6 | 58 / 20 / 95 | 72 | 把浦那、印多尔、马赫什瓦尔与那格浦尔视作不同权力中心，织造和粮区落在相应地区。移走原来位于割让区的贝拉尔粮区。 [英印测量局史料，1805 政治地图](https://archivenepal.s3.amazonaws.com/digitalhimalaya/collections/rarebooks/downloads/HRSA_02.pdf) |
| 意大利王国 | 4 → 7 | 74 / 16 / 80 | 54 | 加入帕维亚、贝加莫、费拉拉和克雷莫纳。佛罗伦萨归伊特鲁里亚，威尼斯仍属奥地利；游戏保留真正由米兰政府管辖的城市。 [意大利国家档案，1801—1807 年伊特鲁里亚王国](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto) |
| 巴伐利亚 | 3 → 6 | 48 / 8 / 55 | 34 | 慕尼黑外纳入 1803 年教会领地世俗化以后取得的班贝格、帕绍和维尔茨堡。维尔茨堡的再转让发生在年末。 [1804 年世界地图集，可按地区查阅](https://www.davidrumsey.com/luna/servlet/view/all/what/World%2BAtlas/when/1804) |
| 丹麦—挪威 | 3 → 8 | 94 / 14 / 80 | 40 | 丹麦和挪威共用政权但各有城镇网络。卑尔根、特隆赫姆、克里斯蒂安桑与丹麦本土分别布点。 [de Vries 欧洲城市观测数据整理版](https://mdlincoln.r-universe.dev/europop) |
| 那不勒斯王国 | 4 → 7 | 93 / 8 / 80 | 40 | 大陆与西西里同时由同一波旁王室统治。加入半岛的萨莱诺、莱切和海峡的墨西拿。没有提前套用 1806 年法国占领那不勒斯的局面。 [意大利国家档案，1801—1807 年伊特鲁里亚王国](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto) |
| 瑞士邦联 | 3 → 5 | 56 / 10 / 55 | 30 | 保留调停体制下的伯尔尼、苏黎世、洛桑和巴塞尔等。日内瓦归法国；纳沙泰尔当时由普鲁士君主统治，原瑞士工坊改到有实据的巴塞尔丝带产区。 [瑞士联邦档案，调停体制与各州](https://www.bar.admin.ch/en/era-of-change-switzerland-between-1798-and-1848) |
| 恺加波斯 | 5 → 10 | 72 / 16 / 80 | 44 | 除德黑兰、伊斯法罕及大不里士外，补设西部和高原商路上的哈马丹、加兹温、亚兹德等。亚兹德织造另设工业点。 [伊朗百科，恺加时期的商贸与地区专门化](https://www.iranicaonline.org/articles/commerce-vi/) |
| 摩洛哥 | 4 → 6 | 48 / 2 / 55 | 44 | 内陆的非斯、梅克内斯、马拉喀什同大西洋一侧的索维拉分开。城市和港区税收、造舰能力在棋盘上有不同作用。 [索维拉历史港市及其 18 世纪规划](https://whc.unesco.org/en/list/753/) |
| 德川幕府 | 7 → 17 | 180 / 22 / 110 | 40 | 保留江户、大坂、京都和长崎；地方城下町按藩级收入计入。四国岛格数不足，高知和松山只保留地图位置。 [德川大名的收支与财务安排](https://www.jstage.jst.go.jp/article/jrbh/41/0/41_3/_html/-char/en) |
| 朝鲜王朝 | 3 → 7 | 74 / 4 / 80 | 40 | 除汉城、平壤、釜山外，纳入开城、全州、大邱、咸兴。用地方行政和市场据点补足历史人口表的缺项。 [韩国国立中央图书馆，朝鲜地志和郡县图志](https://www.nl.go.kr/EN/contents/EN31201000000.do) |
| 暹罗 | 3 → 5 | 48 / 2 / 80 | 44 | 补彭世洛与南部洛坤。清迈沿用剧本对兰纳属邦的合并处理；现实的朝贡或从属关系无法直接等价为中央财政。已毁的阿瑜陀耶旧都不按盛时规模计税。 [阿瑜陀耶于 1767 年被毁，作年代反例](https://whc.unesco.org/en/list/576/) |
| 萨克森 | 3 → 5 | 46 / 13 / 55 | 34 | 补选侯国的维滕贝格与包岑，保留原有德累斯顿、莱比锡与开姆尼茨。此时萨克森尚未成为王国。 [1804 年世界地图集，可按地区查阅](https://www.davidrumsey.com/luna/servlet/view/all/what/World%2BAtlas/when/1804) |
| 撒丁王国 | 3 → 4 | 58 / 4 / 55 | 40 | 只在撒丁岛补阿尔盖罗。都灵已经属于法国，旧王朝的大陆首都不能作为撒丁开局税源。 [意大利国家档案，1801—1807 年伊特鲁里亚王国](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto) |
| 埃及行省 | 4 → 8 | 80 / 4 / 120 | 44 | 开罗、亚历山大与达米埃塔之外，补罗塞塔、苏伊士、基纳、阿斯旺。埃及行省本身可选，不向奥斯曼玩家重复计税。 [法国考察队《埃及志》地形地图集](https://www.loc.gov/resource/gdcwdl.wdl_02404/?sp=1&st=list) |
| 阿尔及尔摄政 | 3 → 5 | 57 / 3 / 55 | 40 | 补西部的特莱姆森与东部的安纳巴，保持阿尔及尔摄政与突尼斯的区别。 [奥斯曼地区、市场与城市网络](https://www.metmuseum.org/essays/the-greater-ottoman-empire-1600-1800) |
| 锡克帝国 | 3 → 3 | 48 / 10 / 80 | 44 | 保留拉合尔、阿姆利则、古杰兰瓦拉三个核心点。未将后来扩张取得的木尔坦、克什米尔或白沙瓦提前计入 1805 年；保留已有骑兵招募能力。 [旁遮普政权与扩张时序](https://en.unesco.org/silkroad/sites/default/files/knowledge-bank-article/vol_V%20silk%20road_the%20mughal%20empire%20and%20its%20sucessors.pdf) |
| 阮朝越南 | 3 → 6 | 57 / 2 / 95 | 40 | 顺化、升龙和嘉定之间加入会安、归仁及南部美湫。以 1802 年统一后的阮朝为开局，港市功能与河口农业分开。 [会安古城与区域贸易](https://whc.unesco.org/en/list/948/) |
| 教皇国 | 3 → 5 | 59 / 4 / 55 | 30 | 补斯波莱托、维泰博。博洛尼亚和费拉拉在意大利王国，不计入教皇国。 [意大利国家档案，1801—1807 年伊特鲁里亚王国](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto) |
| 缅甸贡榜王朝 | 4 → 7 | 68 / 4 / 95 | 44 | 把上缅甸的王都一带、伊洛瓦底河三角洲和已经征服的若开海岸分别呈现。妙乌沿用历史位置，不按昔日独立王都的政治地位处理。 [东南亚历史区域图，缅甸、暹罗及群岛](https://www.davidrumsey.com/luna/servlet/detail/RUMSEY~8~1~359689~90126535) |
| 海地 | 3 → 4 | 53 / 4 / 55 | 40 | 保留西部独立政权，加上宣告独立的戈纳伊夫。圣多明各城没有并入海地财政。小国仍能在存钱造舰和先招步兵之间选择。 [海地独立宣言原件与誊本](https://haitidoi.com/doi/) |

## 同一地图上的对照

移除城市等级上限、保留整个地图和生产设施，英国每回合收入为 554 金、95 工；采用公司辖区与北美财政分级后为 455 金、79 工。保持地方税级与全部地块，用原模板倍率的大清每回合 542 金、66 工；采用 0.85 后为 419 金、51 工。两组对照均从 C++ 规则取得。城市数、地图投影及资源留用是不同变量。

32 国各取一座没有驻军的税城。以相同种子设置持有和易手两条路线，让所有部队待命，正常结算四轮，并核对双方收入和国库。另用首回合购买与农田易手实验验证可招兵种和净粮。[以资源流和反馈观察规则效果](https://cdn.aaai.org/ojs/12477/12477-52-16005-1-2-20201228.pdf) · [Jaffe 等，用受限行为与标准玩法比较机制的作用](https://ojs.aaai.org/index.php/AIIDE/article/view/12513)

| 势力 | 易手的城市 | 每回合少收金 | 保有四次结算后 | 易手四次结算后 |
|---|---|---:|---:|---:|
| 法国 | 巴黎 | 79 | 1454 | 1138 |
| 奥地利 | 威尼斯 | 22 | 1172 | 1084 |
| 瑞典 | 奥布 | 13 | 523 | 471 |
| 大清 | 杭州 | 26 | 1871 | 1767 |
| 德川幕府 | 江户 | 30 | 885 | 765 |
| 海地 | 莱凯 | 12 | 297 | 249 |

## 双方实际行动的前 12 回合

所有 32 国使用种子 1805，另对法国、英国、奥地利、俄国、奥斯曼、大清、日本和海地使用种子 1812，并补跑旧版这八国的两种种子。交付版共 40 盘，旧版 16 盘。双方均按增强 AI 行动。双方部队会行军、购买和开战；可在提前终局时记录终局。这里观察开局战果与库存，长期胜率和真人操作体验仍需另外测量。

| 势力（种子 1805） | 第 12 回合旧/新城市 | 旧/新国库 | 旧/新部队 |
|---|---:|---:|---:|
| 法国 | 24 / 31 | 1099 / 515 | 23 / 31 |
| 英国 | 17 / 27 | 2136 / 2693 | 20 / 16 |
| 奥地利 | 5 / 18 | 276 / 375 | 6 / 9 |
| 俄国 | 12 / 31 | 187 / 556 | 20 / 26 |
| 奥斯曼 | 9 / 27 | 210 / 328 | 12 / 14 |
| 大清 | 18 / 42 | 1445 / 2058 | 23 / 22 |
| 德川幕府 | 7 / 17 | 170 / 212 | 10 / 13 |
| 海地 | 3 / 4 | 500 / 249 | 4 / 7 |

## 数据与空间边界

全球棋盘为 216 × 150 格，在欧美部分战区外压缩较大。城镇有时代表近郊或一个片区。高知和松山只在地图资料中保存，不计入日本的 17 个城市格。公司、总督区、藩和清迈等属邦不能分别建库，现行数值折入对应剧本席位。不同地区的城市观测样本密度和城址偏移见逐格表。

## 使用的区域资料

- [拿破仑基金会整理的 1805 敕令与时间表](https://www.napoleon.org/en/history-of-the-two-empires/timelines/napoleons-consecration-and-coronation-in-milan-26-may-1805/)
- [意大利国家档案，1801—1807 年伊特鲁里亚王国](https://sias-archivi.cultura.gov.it/cgi-bin/pagina.pl?Chiave=81&RicProgetto=as&TipoPag=contesto)
- [Arrowsmith 与 Lewis，1804 奥地利图](https://www.davidrumsey.com/maps1150088-31612.html)
- [同期波兰与普鲁士地图](https://www.davidrumsey.com/luna/servlet/detail/RUMSEY~8~1~31554~1150033)
- [1804 年世界地图集，可按地区查阅](https://www.davidrumsey.com/luna/servlet/view/all/what/World%2BAtlas/when/1804)
- [巴伐利亚下弗兰肯政府辖区历史年表](https://www.regierung-unterfranken.bayern.de/mam/regierungsbezirk/chronologie_zur_geschichte_der_regierung_von_unterfranken_stand_januar_2019.pdf)
- [瑞士联邦档案，调停体制与各州](https://www.bar.admin.ch/en/era-of-change-switzerland-between-1798-and-1848)
- [瑞士联邦活态传统名录，巴塞尔丝带织造](https://www.lebendige-traditionen.ch/en/silk-ribbon-and-ribbon-weaving)
- [纳沙泰尔州档案，普鲁士统治时期](https://www.ne.ch/autorites/DESC/SCNE/archives-etat/Documents/Guide%20des%20fonds%20concernant%20le%20r%C3%A9gime%20prussien_VV_20150702.pdf)
- [日内瓦州档案，终结法国统治的过程](https://archives-etat-ge.ch/page_de_base/9-la-restauration/)
- [美国国会图书馆馆藏俄帝国行政地图](https://www.loc.gov/item/2018693890/)
- [芬兰外交部历史概述](https://finland.fi/life-society/main-outlines-of-finnish-history/)
- [de Vries 欧洲城市观测数据整理版](https://mdlincoln.r-universe.dev/europop)
- [复旦与哈佛中国历史地理信息系统，时序及 1820 年断面](https://gis.harvard.edu/china-historical-gis)
- [霍城县公布的惠远城历史资料](https://www.xjhc.gov.cn/xjhc/c116857/202306/209afeb65fc74d10b3f8ba1c8dd2695a.shtml)
- [苏州市政府，苏州织造署旧址](https://english.suzhou.gov.cn/szsenglish/szgshg/201611/21f8ff31146443c8bb796eb3017bfc29.shtml)
- [大运河与漕粮运输](https://whc.unesco.org/en/list/1443/)
- [德川大名的收支与财务安排](https://www.jstage.jst.go.jp/article/jrbh/41/0/41_3/_html/-char/en)
- [日本遗产，备前等古窑区](https://www.japan.travel/japan-heritage/popular/six-ancient-kilns-ceramics-echizen-seto-tokoname-shigaraki-tanba-bizen)
- [新潟市关于越后平原和稻作的资料](https://www.city.niigata.lg.jp/business/shoku_hana/niigatafood/leaflet.files/A_english.pdf)
- [韩国国立中央图书馆，朝鲜地志和郡县图志](https://www.nl.go.kr/EN/contents/EN31201000000.do)
- [英印测量局史料，1805 政治地图](https://archivenepal.s3.amazonaws.com/digitalhimalaya/collections/rarebooks/downloads/HRSA_02.pdf)
- [马哈拉施特拉邦地志，德奥冈条约后的贝拉尔边界](https://gazetteers.maharashtra.gov.in/cultural.maharashtra.gov.in/english/gazetteer/BULDHANA/his_nizams.html)
- [东印度公司与英国国际收支 1757—1812](https://www.sciencedirect.com/science/article/pii/S0014498305000859)
- [旁遮普政权与扩张时序](https://en.unesco.org/silkroad/sites/default/files/knowledge-bank-article/vol_V%20silk%20road_the%20mughal%20empire%20and%20its%20sucessors.pdf)
- [印度人口普查局，马赫什瓦尔手工业调查](https://censusindia.gov.in/nada/index.php/catalog/30618/download/33799/48828_1961_MAH.pdf)
- [印度人口普查局，穆尔希达巴德地区手册](https://censusindia.gov.in/nada/index.php/catalog/30076/download/33257/41833_1951_MUR.pdf)
- [奥斯曼地区、市场与城市网络](https://www.metmuseum.org/essays/the-greater-ottoman-empire-1600-1800)
- [伊斯坦布尔铸炮厂的建筑与修缮研究](https://dergipark.org.tr/en/pub/tasarimkuram/article/240845)
- [法国考察队《埃及志》地形地图集](https://www.loc.gov/resource/gdcwdl.wdl_02404/?sp=1&st=list)
- [伊朗百科，恺加时期的商贸与地区专门化](https://www.iranicaonline.org/articles/commerce-vi/)
- [索维拉历史港市及其 18 世纪规划](https://whc.unesco.org/en/list/753/)
- [会安古城与区域贸易](https://whc.unesco.org/en/list/948/)
- [阿瑜陀耶于 1767 年被毁，作年代反例](https://whc.unesco.org/en/list/576/)
- [东南亚历史区域图，缅甸、暹罗及群岛](https://www.davidrumsey.com/luna/servlet/detail/RUMSEY~8~1~359689~90126535)
- [巴达维亚治下的开普，1803—1806](https://sahistory.org.za/article/batavian-republic-1803-1806)
- [日惹市文化部门，《吉扬蒂条约》及宫廷统治](https://kebudayaan.jogjakota.go.id/page/index/perjanjian-giyanti)
- [美国国家公园管理局，路易斯安那领地移交](https://www.nps.gov/articles/u-s-takes-possession-of-louisiana.htm)
- [海地独立宣言原件与誊本](https://haitidoi.com/doi/)
- [洪堡对新西班牙经济、城镇与矿业的当时调查](https://darwin-online.org.uk/converted/Ancillary/BeagleLibrary/1811_Humboldt_A787.02.html)
- [波托西矿山与冶炼城](https://whc.unesco.org/en/list/420)
- [Carey 巴西图，1814，校核既有城址](https://www.davidrumsey.com/maps3359.html)
- [图拉兵器博物馆，兵工厂沿革](https://museum-arms.ru/about/history)
- [利贝雷茨市，历史纺织产区](https://www.visitliberec.eu/wp-content/uploads/2026/01/visit_brozura_EN.pdf)
- [Reba 等对 Chandler 的约 1800 年人口观测与坐标的公开数据](https://figshare.com/articles/dataset/Chandler_Population_Data/2059494)
- [Reba 等论文，地域收录及观测年份的缺口](https://pmc.ncbi.nlm.nih.gov/articles/PMC4896125/)
- [以资源流和反馈观察规则效果](https://cdn.aaai.org/ojs/12477/12477-52-16005-1-2-20201228.pdf)
- [Jaffe 等，用受限行为与标准玩法比较机制的作用](https://ojs.aaai.org/index.php/AIIDE/article/view/12513)

## 从国力差异到可玩的选择

海地可以先征步兵争夺邻近据点，也可以为港口留钱，较早造船。英国可以先保卫伦敦，也可追踪加的斯；战区夺旗和全图灭国各有自己的终局。购买前给出结余与短缺，战区图和回合报告反映已结算的归属。玩家能在下一道命令前看见上一步的代价。机制、局势变化和玩家感受应逐层检验。先记录决策造成的局势差异，再观察人类玩家能否读懂、预判与反制。[Hunicke、LeBlanc 与 Zubek，MDA](https://users.cs.northwestern.edu/~hunicke/pubs/MDA.pdf) · [Sweetser 与 Wyeth，GameFlow](https://doi.org/10.1145/1077246.1077253)

同局面对照可以交换双方电脑策略，记录同一城市多次易手、各国所余兵力和财政、连续没有城池失守的回合数。此前的海地实验还限制了前三回合的购买次序。这两种比较能回答不同问题，仍需由真人尝试相同开局来检验可读性与可玩性。[Jaffe 等，分析限制策略对游戏平衡的影响](https://ojs.aaai.org/index.php/AIIDE/article/view/12513)
