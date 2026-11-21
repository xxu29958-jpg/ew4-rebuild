# EW4 C++ 独立重建

经典欧洲、经典美洲与 1805 世界征服已使用连续地貌。世界征服可选 32 个势力、查看 19 个战区，开局有 392 个由可选势力控制的计税城市格。行政归属、地方财政和城镇资料见[1805 年秋的城市与财政](docs/HISTORICAL-CITIES-1805.md)，战场操作见[战场地貌与开局作战图](docs/GAME-MAPS.md)。

模块职责、依赖检查与整库重构验证见[代码职责与验证](docs/CODE-STRUCTURE.md)。

1805 扩展的 25 份可编辑美术稿在 `artwork/print`，城址、历史来源和制版命令见[世界征服的城镇与地图](docs/HISTORICAL-CITIES-1805.md)。解压矢量美术包后，运行 `python tools/trace_campaign_print.py <美术包>/originals <新目录>` 可从六张原画重建全部 25 份图稿。制版使用 Pillow 12.3.0 和 vtracer 0.6.15。安装包构建完成后，运行 `python tools/export_world_chart.py <构建目录>/assets/global World-Cities-1805.svg` 可导出含城名、河流和地形图层的整幅地图。

以 Owner 提供的《欧陆战争4：拿破仑》Android 1.4.50 (27) 为调查起点，按冻结合同还原原版机制并交付不依赖原厂可执行业务核心的完整 C++ 游戏。

当前已运行独立 Android 开发版，包含战役、征服、教程、总部与成长；实际地图操作、玩家/敌军回合、胜败和独立保存恢复见[当前状态](docs/STATUS.md)。全游戏还原与 M2–M4 尚未验收；原版安装及存档保持原状。

经典包默认只带原版欧洲、美洲地图，按关卡地图编号开局和读档。战场分别标注需要占领的地块与需要击败的部队，两类目标可以出现在同一格。战役目录遵循原版关卡表，不把额外数据文件当作新的主线关卡。自制全球地图不进入默认安装包；打包时传入 `--with-global-expansion` 可加入 1805 世界征服。32 个势力各有独立开局，使用经典战场的移动、反击、征兵和回合规则。暂停菜单的“视野”可定位各城及港口。从原版样式的国家列表选国，按确认键直接进入全图征服（999 回合，消灭全部敌对国家）。“战区目标”可另开 180 回合的目标旗剧本。世界扩展从原关卡读取指定将领的编队、军衔、装备和出动回合。开局运输船载有可登陆的本国陆军。每次开局单独保存，可在世界征服选国界面继续。旧省份版存档保留原格式。

独立版按Owner批准的离线方案运行：主菜单→指挥部右上角“＋”→本地领取，复用原版横向商品卡片，可领取勋章、徽章或增加将领栏位（最多12个），无需付款并自动保存；点击锁定栏位可直接进入扩栏卡。广告关闭，成就与统治记录保存在本地。具体行为和验证见[商品发放](docs/PRODUCT-GRANTS.md)。

既存桥接包已完成八类本地发放、消费和代表性战役/征服保存恢复验证；本地包位于相邻 `ew4-bridge-verified-20261110/`，详见[桥接资格报告](docs/BRIDGE-QUALIFICATION.md)。它仍使用原厂核心，不计入独立版完成。

私有源码仓库：[xxu29958-jpg/ew4-rebuild](https://github.com/xxu29958-jpg/ew4-rebuild)。[GitHub Issues](https://github.com/xxu29958-jpg/ew4-rebuild/issues) 是唯一缺陷与调查工作账本。

- [合同](docs/CONTRACT-v0.1.md)
- [裁决与授权](docs/DECISIONS.md)
- [进度与证据入口](docs/STATUS.md)
- [完整验收矩阵](docs/ACCEPTANCE.md)
- [当前交付审阅与资格边界](docs/DELIVERY-REVIEW.md)
- [构建说明](docs/BUILD.md)
- [执行入口](AGENTS.md)
- [Claude 美术素材与接入说明](docs/ART-HANDOFF.md)

原厂 APK、SO、DEX 和玩家数据不进入本仓库。按 Owner 最新 D013，Claude 从独立 [meishu/CLAUDE.md](https://github.com/xxu29958-jpg/meishu/blob/main/CLAUDE.md) 取得项目自研接口、原创制作规格、工具和技术样例。旧 `art-handoff-20261111` 分支仅留作内部历史，不是 Claude 的素材入口。源码与内部适配在本仓库维护，原始取证留在隔离的本地工作区。
