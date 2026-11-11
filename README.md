# EW4 C++ 独立重建

以 Owner 提供的《欧陆战争4：拿破仑》Android 1.4.50 (27) 为调查起点，按冻结合同还原原版机制并交付不依赖原厂可执行业务核心的完整 C++ 游戏。

当前已运行独立 Android 开发版，包含战役、征服、教程、总部与成长；实际地图操作、玩家/敌军回合、胜败和独立保存恢复见[当前状态](docs/STATUS.md)。全游戏还原与 M2–M4 尚未验收；原版安装及存档保持原状。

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
