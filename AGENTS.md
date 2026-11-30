# EW4 独立重建执行入口

按本次任务查对应依据。原版还原和验收以[交付合同](docs/CONTRACT-v0.1.md)为准。查看当前实现、待办或验证进度时，从 [STATUS](docs/STATUS.md) 最新条目定位证据。Owner 的裁决记录在 [DECISIONS](docs/DECISIONS.md)。

## 玩法、研究与美术

改动《1805》玩法时，以[战区指挥官合同 V3.2](docs/THEATER-COMMAND-V3.2.md)及其 [D021–D022 裁决](docs/DECISIONS.md#d021)核对玩法与施工依赖。求解器、Headless 与 Android 的交付约束见 [V2.0](docs/ENGINE-SOLVERS-V2.md)。终局与盟军驻留由 [D023](docs/DECISIONS.md#d023)裁定。

1805 论文与设计参考库在 Owner 本机 `D:/Codex-EW4/ew4-1805-knowledge-base`。按任务从 `TOPICS.md` 选题，在库根执行 `python search_kb.py "关键词" --full`，用 `text/` 页码核对原文。设计结论注明文献编号、页码及改变了哪项玩家选择。参考价格、历史开局和真实对局结果各自注明来源。源码构建与 CI 均可脱离本机资料库运行。

游戏测试按正在验证的行为选最小有效范围。规则、战斗、AI、财政和运输用权威 C++ 与可重放命令；画面用受控存档和真实 Android 渲染器；按钮用实际界面操作、报价及结算；整盘自然对局留给必要的端到端和体验验收。保留受影响消费者、失败与恢复断言。日常从 [局面测试与直接试玩](docs/BUILD.md) 进入，达到目标即停。机器评审意见须落实到可复现的真实阻塞。

美术交接依 [D012、D013 及后续裁决](docs/DECISIONS.md)、[美术隔离合同](docs/ART-ISOLATION-CONTRACT-v1.0.md)和[交接入口](docs/ART-HANDOFF.md)。独立美术仓库 `xxu29958-jpg/meishu` 接收自研接口、原创规格、工具与样例，新对话隔离交接。Claude 制作美术，Codex 维护游戏适配。历史提取包、原厂可执行核心、签名和玩家存档不得上传至美术仓库。

## 原始材料、设备和构建

工作目录为本文件所在的 ew4-rebuild。仅本项目文件可改；旧 EW4 研究材料在 `E:/ShuHanPcTools/research/ew4-re-20261024`，只读取证，不往蜀汉项目写入。

原始包及分析工作区在本目录上两级的 `work/ew4-reference` 与 `work/ew4-analysis`。它们不进入 Git、发行 APK 或公开附件。用户手机上的 `com.easytech.ew4` 不得卸载、覆盖或清空数据。独立应用使用独立包名及存档空间。

取证工具：`python tools/capture_baseline.py --help`。目标序列号必须显式传入，不能凭默认 adb 设备操作。原始取证模拟器为 emulator-5582 / AVD EW4M0_20261110；桥接资格模拟器为 emulator-5584 / AVD EW4BridgeQA_20261110。每次启动、安装前核实，不复用其他项目 AVD。

音频展示 QA 使用专用的 emulator-5586 / EW4AudioQA_20261110，并验证实际音频输出。数据位置、声音与暂停证据见[音效验证记录](docs/BATTLE-EFFECTS.md)。EW4FxQA_20261110 是未启动的失败配置。

机制证据须区分原始数据、反编译、运行实测、推断、已实现及未验证。不能从 XML 数量认定可访问功能数，也不能把研究版发放或既有报告直接当原版行为。

## 缺陷与交付

缺陷只在[私有仓库 Issues](https://github.com/xxu29958-jpg/ew4-rebuild/issues)维护。STATUS 记录里程碑、证据、下一步及 issue 链接。独立 Android 开发版见[集成说明](docs/ANDROID-INTEGRATION.md)。PR 和 main 的 Game CI、私有 APK 交付见[构建说明](docs/BUILD.md)。声明完整游戏交付前，核对本次候选的完整运行验收结果和 Owner 签收。

不启用周期扫描、自动合并、自动公开发布或子代理。M4 完成及 Owner 签收前不得宣布项目完成。

新构建、临时文件和运行证据写入 `D:/Codex-EW4/20261110`。保留原始样本、存档、最终 APK、日志和当前构建缓存。由 `tools/build_android.py` 在签名、ZIP 检查和收据写入成功后清理本次打包中间文件，失败构建保留诊断文件。旧 C 盘副本的清理记录在 `D:/Codex-EW4/20261110/cleanup-20261111`。

主 AVD 的旧路径和 runtime49 的构建目录均经过目录联接。清理前先解析每一级祖先目录的联接，确认实际卷和数据归属。迁移路径和逐文件核验见[主模拟器迁移记录](docs/ANDROID-INTEGRATION.md#phase79主模拟器迁往d盘)及[归属更正](evidence/baseline/main-avd-relocation-validation.json)。
