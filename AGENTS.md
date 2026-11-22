# EW4 独立重建执行入口

《1805》新玩法施工与阶段验收从 [战区指挥官合同 V3.2](docs/THEATER-COMMAND-V3.2.md) 进入。先以真实城池、退路和增援时间建立战区纵深，再接玩家战区、地方工业与后台协同，并同步分批推进其余区域纵深重设计。沿用 [V2.0](docs/ENGINE-SOLVERS-V2.md) 的权威规则、三类求解器、Headless 和 Android 交付要求。旧条款与开发校准的适用范围见 [D021–D022](docs/DECISIONS.md#d021)；各项实际依赖与证据见 [STATUS](docs/STATUS.md)。

1805 论文与设计参考库在 Owner 本机 `D:/Codex-EW4/ew4-1805-knowledge-base`。按任务从 `TOPICS.md` 选题，在库根执行 `python search_kb.py "关键词" --full`，用 `text/` 页码核对原文。设计结论注明文献编号、页码及改变了哪项玩家选择。参考价格、历史开局和真实对局结果各自注明来源。源码构建与 CI 均可脱离本机资料库运行。

游戏测试按正在验证的行为选最小有效范围。规则、战斗、AI、财政和运输用权威 C++ 与可重放命令；画面用受控存档和真实 Android 渲染器；按钮用实际界面操作、报价及结算；整盘自然对局留给必要的端到端和体验验收。保留受影响消费者、失败与恢复断言。日常从 [局面测试与直接试玩](docs/BUILD.md) 进入，达到目标即停。机器评审意见须落实到可复现的真实阻塞。

原版还原合同：`docs/CONTRACT-v0.1.md`；授权与裁决：`docs/DECISIONS.md`；当前状态和下一步：`docs/STATUS.md`。用户本次任务及全局 AGENTS 继续有效。

美术协作：Owner D012 放宽原版细节复刻，D013 将新交接改为独立 `xxu29958-jpg/meishu` 的自研接口、原创规格、工具与样例，由新对话实施隔离，Claude 只制作美术，Codex 维护内部适配。执行合同 `docs/ART-ISOLATION-CONTRACT-v1.0.md`，入口 `docs/ART-HANDOFF.md`。历史提取参考包保持原状，不进入新美术仓库；不上传原厂可执行核心、签名或存档。

工作目录为本文件所在的 ew4-rebuild。仅本项目文件可改；旧 EW4 研究材料在 `E:/ShuHanPcTools/research/ew4-re-20261024`，只读取证，不往蜀汉项目写入。

原始包及分析工作区在本目录上两级的 `work/ew4-reference` 与 `work/ew4-analysis`。它们不进入 Git、发行 APK 或公开附件。用户手机上的 `com.easytech.ew4` 不得卸载、覆盖或清空数据。独立应用使用独立包名及存档空间。

取证工具：`python tools/capture_baseline.py --help`。目标序列号必须显式传入，不能凭默认 adb 设备操作。原始取证模拟器为 emulator-5582 / AVD EW4M0_20261110；桥接资格模拟器为 emulator-5584 / AVD EW4BridgeQA_20261110。每次启动、安装前核实，不复用其他项目 AVD。

音频展示QA另使用 emulator-5586 / EW4AudioQA_20261110，专有运行数据位于 `D:/Codex-EW4/20261110/audio-qa36/avddata`；其声音/暂停证据与关闭状态见 `docs/BATTLE-EFFECTS.md`。原取证AVD禁用音频，不能用播放调用成功代替真实声音输出验证。不要把未启动的 EW4FxQA_20261110 失败配置误当成已验收环境。

机制证据须区分原始数据、反编译、运行实测、推断、已实现及未验证。不能从 XML 数量认定可访问功能数，也不能把研究版发放或既有报告直接当原版行为。

私有仓库：https://github.com/xxu29958-jpg/ew4-rebuild 。该仓库 GitHub Issues 是唯一缺陷账本。STATUS 只记录里程碑、证据、下一步及 issue 链接，不建立第二套缺陷状态。独立 Android 开发版入口见 `docs/ANDROID-INTEGRATION.md`。PR 和 main 的 Game CI、私有 APK 交付入口见 `docs/BUILD.md`。完整游戏仍待验收。

不启用周期扫描、自动合并、自动公开发布或子代理。M4 完成及 Owner 签收前不得宣布项目完成。

构建空间：新构建、临时文件和运行证据继续写入 `D:/Codex-EW4/20261110`，不再向 C 盘堆积构建副本。`tools/build_android.py` 在签名、最终 ZIP 检查和构建收据成功写入后删除本次 `base.apk`、`unsigned.apk`、`aligned.apk`；失败构建保留诊断文件。2026-11-11 已按哈希和保留包核对清理旧 C 盘打包副本及停用 `work/ew4-build` 的 `.o/.obj/.ilk` 缓存，记录位于 `D:/Codex-EW4/20261110/cleanup-20261111`。原始样本、存档、最终 APK、日志和当前 D 盘构建缓存保留；历史说明中的中间 APK 路径不再保证存在。

运行空间更新（phase79）：主AVD `work/ew4-emulator/EW4M0.avd` 已逐文件校验迁往 `D:/Codex-EW4/20261110/main-avd/EW4M0.avd`，旧路径为目录联接，仍使用同一AVD名和5582端口。清理时先解析所有祖先目录的联接；`work/ew4-runtime/instrumented-49/artifacts` 实际指向D盘runtime49。phase78曾误将其224个编译中间文件判为旧C缓存，归属已在 `evidence/baseline/main-avd-relocation-validation.json` 更正；最终输出及数据保留，不为重建可再生缓存重跑全部测试。
