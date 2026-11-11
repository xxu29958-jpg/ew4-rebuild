# 独立美术工程与内部接收端

2026-11-11。生产工程：[meishu](https://github.com/xxu29958-jpg/meishu)，主分支 `f963ab5438c1d0402106fd17d76e2cb52d82cfec`；[数据驱动修正 PR #2](https://github.com/xxu29958-jpg/meishu/pull/2)。Claude 入口为该仓库的 `CLAUDE.md`。题材为拿破仑时代，成品风格由 Claude 自由设计。

## 边界与实际交付

meishu 提供项目自行编写的资源接口、五份 JSON Schema、六大美术领域及全球视觉规格、来源声明、校验/封装/预览工具和技术样例。它有独立 Git 历史，不含本仓库代码、原版 APK、关卡、提取图集、内部映射和逆向合同。逐文件检查格式/签名、来源登记、私有路径依赖，并与内部保留的 283 个原输入哈希对比；没有相同字节。该检查不替代对未来作品来源的人工复核。

Claude 交付 `manifest.json`、`theme.json`、`sources.json`、PNG 与可选源文件，只修改素材和数据。可选 `preview.json` 描述预览场景。工具不枚举样例 ID；清单决定资源列表、帧序列、速度、方向、尺寸和锚点。错误批次先由同一 Python 校验器拒绝，浏览器清空旧画面并显示具体错误，加载 PNG 时再校验哈希。既有几何样例源码仅留在 `validation/fixture_source.py` 作为来源，不是正式绘图流程；一次性转换脚本及中间数据留在内部，不扩张为生产工具。

本仓库的 `artwork/bindings.json` 独占旧资源槽与中性 ID 的映射，并以数据声明 ready/move/attack/reload/finish 到中性动作的转换。`tools/art_assets.py` 调用经审查 meishu 检出的同一校验器，仅打包声明的运行文件，并记录校验器、schema、映射和图片哈希。缺少对应 ID 的部分批次在收据中列入 `deferred`，已有素材仍可独立预览，不伪造替换成功。

`OriginalArt` 负责通用 PNG 帧动画、锚点、镜像和九宫格绘制。`BattlefieldArt`、`BattleHud`、`BattlePresentation` 与 `BattleEffects` 接现有显示消费者；单位动作、按钮状态、肖像、建筑、地面和命中特效使用私有映射。旧主题默认保留；带素材包时可在暂停→视野中选择主题。规则、关卡身份、坐标命中、随机流和存档格式没有迁移。全球视觉接口是制作接口，尚未实现新的全球游戏模式。

## 可重现入口

内部检出位于 `D:/Codex-EW4/art-isolation-20261111/integration`，生产检出位于 `D:/Codex-EW4/meishu`。Python 环境为 `D:/Codex-EW4/art-isolation-20261111/venv/Scripts/python.exe`，依赖 Pillow 12.3.0、jsonschema 4.23.0。验证命令：

```powershell
# meishu 工作目录
python tools/validate.py samples/manifest.json
python tools/validate.py submissions/interface-test-b/manifest.json
python -m unittest discover -s validation -v
python tools/check_isolation.py
python tools/preview.py

# 本仓库工作目录
$env:MEISHU_ROOT = 'D:/Codex-EW4/meishu'
python -m unittest discover -s tests -p art_assets_test.py -v
```

在既有 Android 构建参数后增加以下参数即可走同一接收链；其余冻结规则输入及 SDK/NDK 沿用 `ANDROID-INTEGRATION.md` 的内部构建入口：

```powershell
--art-production D:/Codex-EW4/meishu `
--art-manifest D:/Codex-EW4/meishu/samples/manifest.json `
--application-id org.ew4.rebuild.artisolation1111
```

第二批把清单改为 `submissions/interface-test-b/manifest.json`，独立测试包名改为 `org.ew4.rebuild.artbatchb1111`；预览器、校验器、Java 与原生程序源码无需改动。`--art-production` 指向审查过的可信检出，因为其中校验器会在构建时执行。省略两项美术参数仍走原有打包路径。不要覆盖现有安装或清空数据。

## 实际验证与证据

证据根目录：`D:/Codex-EW4/art-isolation-20261111`。公开生产检出的已测树为 `60c8f1047e40fadaddf187c5f3808a5f589843f1`，与 meishu 远端主分支树一致。内部 APK 基于 `a6c262f403cff21f818fea8eb7137216168fd161`；提交前继承 `d479ecf` 的长局工具/文档增量，该增量不改 APK 输入。

| 检查 | 实际结果与证据 |
| --- | --- |
| 独立工具 | 20 项正反例通过；schema、图片损坏/越界、哈希、来源、路径、场景引用、隔离负例与两批 HTTP 校验覆盖。 |
| 浏览器 | A 27 项→B 2 项→无效清单→A；动作、状态、左右向、锚点、暂停/重播与错误恢复通过；截图 `data-driven-batch-a.jpg` / `data-driven-batch-b.jpg`。 |
| 内部打包 | 4 项测试通过：完整批次、部分批次、损坏拒绝、任意新 ID；B 为 0 个映射、15 个明确延后项，仍加载全部两项。 |
| Android 构建 | `build-v4` 与 `build-b2` 均签名并完成最终 ZIP 检查，含 x86_64/arm64-v8a。源码收据、DEX、两 ABI 库逐字节相同；仅资源与应用标识不同，见 `build-comparison.json`。 |
| Android 加载 | emulator-5582 / EW4M0_20261110 / API 36 x86_64，A 加载 27 项/15 映射，解码 10,283,008 bytes；B 加载 2 项/0 映射，实际切换资源、方向、暂停/重播和缺图诊断。`android-evidence/final-a-process.log`、`final-b-process.log`。 |
| 真实消费者 | 新测试生涯从菜单进入土伦，经过回合/剧情窗口显示战场；触摸选中真实地块 2713 步兵，显示部队操作；原创→经典→原创切换后存档三文件哈希不变。截图与 `theme-state-comparison.json`。未把预览按钮当作真实地图验收。 |
| 原数据保护 | 主包、completion63、原版包和既有 artqa 的 files/shared_prefs，共 43/19/7/6 文件。73 文件哈希不变；主包两个活动槽轮转至 generation 216/217，均与原最新 generation 215 的完整状态载荷逐字节相同，CRC 有效。未恢复或改写原档，见 `protected-data-comparison.json`。本任务仅安装两个新的独立测试包。 |
| 规则边界 | 规则/profile 资源与 content identity 保持；Git 原生源内容未改。与旧构建收据相比 36 个源文件的原始哈希差异仅为 LF/CRLF，已单独核对，未冒称原始哈希相同。 |

A APK SHA256：`49bf91b659ddbc281c3d4e54f3509d65d32125912a3d61fbec5e48bfb8f46073`。

B APK SHA256：`644466e599bf02846f98514c605b23c820992b2e2235c11c83d059776ead1e3f`。

最终 v4/b2 只补充已排队特效在主题切换后的资源保持：旧提示完成后，后续提示采用新主题。两包重新构建、安装及加载通过；此前浏览器、地图选兵、主题切换和保护资格按未变消费者复用。最终加载证据为 `android-evidence/final-v4-preview.*` 与 `final-b2-preview.*`。

## 交付边界与下一步

两批是技术接收测试，B 复用既有测试 PNG，不能替代 Claude 两批完全不同的原创成品验收。正式兵模/立绘/地图/全套 UI 等尚未制作；Claude 网页新对话连接超时，未提交委托。拿到真实交付后沿本链校验，Codex 在内部映射后验证实际替换。

上述独立美术线程覆盖模拟器加载、基础显示/交互及数据保护，只安装独立测试包。arm64 只完成构建，未做实体设备、性能/内存峰值或全游戏视觉验收。单个主题解码预算 32 MiB，后续真实作品需按批次控制并实测。旧字体报告缺少“菜”的提示，未当作原创包错误或新已修复问题；问题仍按原有唯一 Issues 账本管理。后续主工程实际接收结果见下文。

## phase66：合并后真实动作与主安装

接收端已由 PR #7 合入 `3dd6d990ddbb5ea65ee234ebeba28d4198665c39`，包含 phase65 的地图缓存改动。当前补丁修复可选素材缺失时的启动：此前请求原创主题会在 HUD、音频和设置初始化前抛错，实际打开设置显示“设置尚未加载”；现在先回退经典主题、清除主题偏好，完成初始化后说明缺失原因。

最终包：`D:/Codex-EW4/20261110/runtime66/build-v2/ew4-independent-dev.apk`，SHA256 `033182b56ce926591c03990d49f0f14db47b9e10c4ed373842408ecb156bc006`。完整来源、操作脚本、画面、日志及哈希见 `evidence/baseline/original-art-consumer-validation.json`，私有证据目录 `D:/Codex-EW4/20261110/runtime66`。

- **真实动作**：独立 `artintegration66` 包使用既有受控局面副本，实际选择1921掷弹兵，对1922执行合法移动/攻击，播放动作及命中特效，出现并确认外交提示。进入、动作及确认后的整份生涯状态均与既有 C++ 比较器一致，包含随机流、事件和奖励；不是新增自然通关。截图为 `move-0-animation.png`、`attack-animation.png`，对应三阶段 `*-match.log`。
- **主题与地图缓存**：攻击结束后按真实暂停/视野菜单完成原创→经典→原创，画面更新，完整状态一致；不计攻击途中切换资格。phase65 的13项缓存检查复用，不重复跑未改路径。
- **无可选包**：`artmissing66` 与最终包的 DEX、两 ABI 库及规则资源相同，仅省去可选 artwork 文件。用 `original_art=true` intent 复现旧错误；v2 实际显示回退说明、设置可用，偏好落为 false，正常重启/继续出现 HUD 且完整进入状态一致。这是同一可用性分支实验，不冒称历史用户偏好的迁移实测。
- **主安装**：最终包更新到 emulator-5582，菜单前后完整状态不变；实际继续法国第2回合，资源237/112/469，仅消费已确定的进入选曲随机值。39保护文件、24历史档、原版三档和设置保持，原版应用仍停止；主包默认经典主题，可选择技术样例。
- **复用与收尾**：与phase65相比，两 ABI 库及全部355个既有资源/库条目逐字节相同，只增加32个可选美术条目，Java展示端有改动。复用此前20项制作工具、4项接收工具及未改原生规则资格。phase66两独立包已停止，专用5586模拟器已关闭；主5582保留运行。

v1失败和操作驱动过早查找地图节点/已消费启动提示的记录保留；节点可用后继续同一输入，不改规则迎合测试。当前仍为27项技术样例接通，Claude正式作品、全部映射、实体arm64、最终性能及全游戏验收尚未完成；没有创建CI或发行附件。
