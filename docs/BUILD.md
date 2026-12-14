# 构建与取证工具

## 局面测试与直接试玩

在下例中，`$ASSETS` 指本次 APK 暂存的 assets 目录，`$HOST` 是配置了 `EW4_TACTICAL_ASSETS` 的 CMake 构建目录，`$APK` 是签名开发包。使用 Android 时指定名为 EW4_delivery 的隔离模拟器序列号，adb 需在 PATH 中。主机需要 Python 3.11 以上。平台规则和 AI 回归仍可直接通过 CTest 运行。

```sh
cmake --build "$HOST" --target ew4-playthrough world-force-review
python tools/check_game.py field-rules --assets "$ASSETS" --host "$HOST" --out review
python tools/check_game.py losses --assets "$ASSETS" --host "$HOST" --out review --apk "$APK" --serial emulator-5554
python tools/check_game.py play --save /path/to/approaching.ew4save --apk "$APK" --serial emulator-5554 --out review
```

观察特定部队时，可以直接在合法存档的当前回合定位镜头。以下令前的清军存档为例，先运行 `ew4-playthrough focus-checkpoint ASSETS r108.ew4save 2953 view-r108`，再将 `view-r108/checkpoint.ew4save` 传给上面的 `play --save`。输入可以是玩家或 AI 的回合。工具复制原局面、命令队列、随机状态、存档代次与缩放，在新目录中保存指定格的镜头。

| 改动 | 入口 | 观察结果 |
| --- | --- | --- |
| 军械、物流 | `field-rules` | 用正常 AI 和玩家命令生成库存、发运、在途与装备快照。从第 4 回合冷读重放到第 5 回合，再比对整份存档。 |
| 装备显示 | `field-view` | 直接打开到货前后存档，在军需页面读取状态。保存后冷启动一次，核对完整规则状态和两路随机源。 |
| 炮击动作 | `python tests/field_delivery_scene.py CHECKPOINTS --part shot --device SERIAL APK OUT HOST_EXE ASSETS` | 只需射击前的 `ordered.ew4save`。向乌尔姆提交真实炮击，核对新绘制的弹道、命中、战果和两路随机源。 |
| 各国单位、船舰、要塞 | `forces --countries chi hai --inspect 7 11 15` | 在同一海岸逐国取图，可点开指定兵种的真实详情页。选择需要的国家。 |
| 战损、补员 | `losses` | 同一城镇的满编民兵、受控残部、按实际驻城规则补满的部队。在棋格上半部取样，检查人物轮廓消失及恢复。 |
| 地形与城市 | `city` | 同一地形、镜头与城址，执行真实城市升级卡，对照前后的建筑和屋顶画面。 |
| 招募界面 | `cavalry-ui` | 直接进入豪恩斯洛，读取骑兵报价，点击购买，核对扣款、部队和完整命令结果。 |
| 试玩或观察 AI | `play --save <合法存档>` | 将控制交给操作者，可直接下令、看动画、结束回合观察 AI。体验验收另记所见行为。 |

主机生成局面一次后，入口按主机程序、剧本、目录数据及命令文件的摘要复用有效结果。输出列出存档和证据目录。日常换页、换局面使用同一个游戏进程和既有安装。开发入口只在 debuggable 构建中消费应用私有目录里的单次请求，经过正常存档解码、地图和 HUD。包的 SHA 不同时采用保留数据的覆盖安装。

独立命令也可直接调用。例：`ew4-playthrough resume-world-scene ASSETS approaching.ew4save tests/scenes/receive-carriage.txt OUTPUT`。受控伤势是视觉刺激，驻城恢复、城市升级和军械发运使用游戏规则。自然开局的英国、法国、大清、海地和骑兵流程仍可从 `tests/android_delivery_opening.py` 单独选择；只有显式的法国长局选项会从头在设备上等待粮秣及到货。

## 多瑙河战区新图的合法局面

构建带全球扩展的 APK 后，`ASSETS` 同时包含旧 `global/` 与新 `theater/`。主菜单的“1805 全球征服”直接进入新版选国页，法国默认选中，可选“霸权目标”或“全球征服”。点“返回旧地图”可以切换。多瑙河受控局面用本版宿主程序运行。

```sh
python tests/theater_danube_depth.py HOST_EXE ASSETS NEW_OUTPUT
python tools/check_game.py play --scenario world1805-theater.btl --save NEW_OUTPUT/retreat/innsbruck.ew4save --apk APK --serial SERIAL
```

用 `python tests/android_global_theater.py SERIAL APK HOST_EXE NEW_OUTPUT` 在 EW4_delivery 核对新版入口、法国全球征服开局、推进回合与冷启动续玩。脚本保留菜单和棋局截图、两份设备存档及主机对比结果。

打开旧世界存档时使用原来的剧本。两张图宽高相同，城市、河岸与部队坐标随地图版本变化；新旧地图的存档槽有独立前缀。

## 合并与私有 APK 交付

规则核、局面装载、存档或 Headless 重放入口变更时，Game CI 用本次编译的 C++ 执行 `python tests/world_front_replay.py build/ew4-playthrough tests/fixtures/world-front-1805`。该对局要求英国护航舰支援原登陆部队夺取哈瓦那、法国守住乌尔姆，并验证命令篡改会使重放失败。固定输入为项目生成的世界地图、基础与英国开局、战区中心、数值目录和内容标识六个文件，取自已通过私有交付的 `871455f` 签名包（SHA-256 `e2f417983e0a330940b4bf56d7a921a8ef37bf625b98d7e7b3ebac471bd0e26c`）。PR 从仓库读取这些输入，设备交付使用本次候选包。

向 main 提交 PR 时，Game CI 在干净的 Ubuntu 运行器上执行不带私有样本的整套 CTest，并独立编译 Android 的 arm64-v8a、x86_64 和 Java/DEX。两国两城的测试通过实际剧本加载器选国，分别启动新进程从磁盘续玩，两国资金逐回合核对。原版对照和实机体验使用项目已有的独立验收流程。合并前核对最新 PR 提交的两项检查和目标 main，使用 `python .github/scripts/merge_green.py <PR号> --merge`。该命令验证同一 PR、head、main 基线及两项成功作业，合并后回读父提交与文件树；去掉 `--merge` 可只读检查。main 收到合并后重新构建和运行。

两城小剧本还会在敌方市场下单、尝试超预算采购、在本国成交，随后重启读档，核对货物、扣款和第二回合税收。模块依赖由独立 lint 步骤检查。实际 32 国的选国菜单、计税城数、开局库存及持城/失城四次结算的国库使用 `tests/fixtures/1805-openings.tsv` 比对。该表抄录自 2026-11-21 已交付的《32国经济与失城对照.csv》及对应地图地块；平衡设计调整时随设计依据更新。

1805 开发 APK 在本地用下文的正式打包入口和开发签名生成。先完成安装与玩法验收，记下本次源码的完整提交号及构建收据中的 APK SHA-256。在私有仓库把已验收文件作为草稿附件，以该源码提交为目标，并保留文件名 `ew4-independent-dev.apk`。

```sh
gh release create candidate-<源码提交> --draft --target <源码提交> --title "1805 Android candidate" --notes-file <本次验收说明> <目录>/ew4-independent-dev.apk
gh workflow run delivery.yml --ref main -f candidate=candidate-<源码提交> -f apk_sha256=<收据中的SHA256>
```

私有交付核对 main、候选草稿、签名、两种 ABI 和 APK 摘要。主机运行 32 国开局及军械命令回放。设备保留英国航行与保存、指定局面的法国军械与炮击、从末回合进入终局三个入口。提供 previous_candidate 时，在同一英国存档上覆盖安装候选，核对安装前后存档字节及恢复后的权威状态。诊断和交付记录见当次 Actions。

如果仅法国设备入口失败，且英国覆盖升级与终局恢复已经通过，可在同一对签名包的交付命令中加入 `-f reuse_journeys_run=原运行号`。流程检查原作业、两个 APK 的摘要、游戏和自然对局测试的源码，再以当前 C++ 重验原设备留下的航行与恢复存档。交付收据记录原运行与尝试号，设备只执行法国局面。诊断附件已过期或版本不匹配时，使用常规交付命令。

当前可构建独立 Android 开发 APK 和 C++ 规则/持久化工具，未达到最终发行资格。游戏逻辑使用 C++20，Android展示使用系统API，没有链接原厂库。最新目录为v7；下文各历史阶段的测试数量和旧输入版本只适用于其对应记录。

当前目录格式为v7。旧文内v3/v4及48项CTest属于当时国家经济阶段；当前phase104配置为36项CTest，另有真实资产、Android界面和完整生涯检查。国家测试入口与历史资格见[COUNTRY-TURN.md](COUNTRY-TURN.md)。当前交付和证据版本见[交付审阅](DELIVERY-REVIEW.md)，不要把某一配置的测试数量当作全游戏完成度。

国家回合：`country-turn-test [原版矩阵]`；自然查询：`country-turn-test <自然经济夹具> <v4目录> <europe.bin> <round8.sav>`。配置`EW4_COUNTRY_TURN_MATRIX`与`EW4_COUNTRY_ECONOMY_NATURAL`，复用世界图和`EW4_MOVEMENT_SAVE`。本轮文件位于instrumented-17。Android构建不配置宿主私有夹具时，目录参数也留空；运行设备ELF时显式传入推送并核对哈希的输入，不能把构建成功当作设备测试通过。

## 独立 Android 开发 APK

需要已安装的 NDK 26.3.11579264、SDK build-tools 36.0.0、platform android-36、JDK17及Python3。脚本自动配置并构建x86_64和arm64-v8a两个CMake目录，支持从空原生缓存开始；只使用本机工具，不下载Gradle或新依赖。默认使用下文列出的Visual Studio附带CMake/Ninja，也可显式传入`--cmake`和`--ninja`。新的构建、临时文件和证据均写入D盘，历史章节的C盘构建路径不再用作新输出。

在仓库目录执行（输出必须为新目录）：

```powershell
$env:TEMP = 'D:/Codex-EW4/20261110/runtime51/temp'
$env:TMP = $env:TEMP
$env:PYTHONPATH = 'D:/Codex-EW4/20261110/player-decisions-20261121/recovery-production-20261122/build-packages;D:/Codex-EW4/20261110/world-historical-cities-20261119/vector-tools'
& 'D:/Codex-EW4/art-isolation-20261111/venv/Scripts/python.exe' tools/build_android.py `
  --assets ../../work/ew4-analysis/phone-20261110-01/assets `
  --catalog 'D:/Codex-EW4/20261110/runtime93/build-v4/assets/combat-catalog.txt' `
  --output 'D:/Codex-EW4/20261110/<新的输出目录>' `
  --build-root 'D:/Codex-EW4/20261110/<原生缓存目录>' `
  --keystore ../../work/ew4-android-signing/rebuild-dev.jks `
  --art-production 'D:/Codex-EW4/meishu' `
  --art-manifest 'D:/Codex-EW4/meishu/samples/manifest.json'
```

生成 `ew4-independent-dev.apk` 和 `build-manifest.json`；素材仅从数据白名单打包，最终ZIP、两个自研SO依赖及签名均检查。开发签名不作为生产密钥。目标包为 `org.ew4.rebuild`，只向核对过的本项目AVD安装；不能覆盖 `com.easytech.ew4`。含原素材的开发APK只留本地，不自动公开分发。操作与验收范围见[Android接入](ANDROID-INTEGRATION.md)。

当前phase104 v1与build-repeat使用同一工具链与原生缓存，签名APK逐字节相等，SHA256为`2ffc1db8e9e793034e25b4ac302fa3a1738f6f45008e62008df7c41902d59f39`。143份生产来源已核对；phase104的主安装升级、继续和进程库映射是构建后的运行资格，见[视野升级收据](../evidence/baseline/viewport-save-validation.json)。不能从构建清单默认的“仍需安装验证”文案误判为尚未运行。此处没有新增跨机器或当前版本空缓存复现的声明。

上例可选原创技术样例使用本地meishu的`55173961dcc1071a9d4461021ad5e887bbae9765`，制作方仓库独立维护，不为构建强行切换其工作树。phase77两次空缓存的最终签名APK字节相同，准确输入、源文件哈希与工具配置见[空缓存构建收据](../evidence/baseline/clean-native-build-validation.json)；没有声明跨机器复现或正式美术交付完成。

额外内容运行工具：`cmake --build <build> --target ew4-play-scenarios`。在宿主或对应Android ABI运行 `ew4-play-scenarios <APK暂存assets目录> <全新输出.tsv> <launch|round|finish> [单个场景.btl]`。`round`覆盖一次完整AI周期，`finish`使用玩家持续等待的确定输入推进至规则终局；失败显式非零，拒绝购买保留快照和不变性断言。这些运行不等于玩家通关、UI资格或原版对照。

## Windows

在项目目录执行，CMake 3.22+、Visual Studio 2022 C++ 与 Windows SDK 已在本机验证：

```powershell
cmake -S . -B D:/Codex-EW4/20261110/review-host -G "Visual Studio 17 2022" -A x64
cmake --build D:/Codex-EW4/20261110/review-host --config Release
ctest --test-dir D:/Codex-EW4/20261110/review-host -C Release --output-on-failure
D:/Codex-EW4/20261110/review-host/Release/ew4-inspect.exe <保存的原版.sav>
D:/Codex-EW4/20261110/review-host/Release/ew4-data.exe btl <保存的原版.btl>
D:/Codex-EW4/20261110/review-host/Release/ew4-data.exe save <保存的局面.sav>
D:/Codex-EW4/20261110/review-host/Release/ew4-data.exe map <europe.bin或america.bin>
```

当前未配置私有夹具的宿主CTest包含36项内嵌回归，覆盖规则、AI提交/结算、总部与生涯、战役进度、存档编解码/提交、重新入场、事件和字体等；不是完整原版语料资格。私有原函数矩阵、真实资产和Android界面另按各领域收据配置或直接运行。下例是早期基础语料配置，增加101份BTL、两份初始存档、两张地图以及加载/移动/攻击样本，不会自动加载后来所有领域矩阵；已指定但不全或缺失的输入会失败，不静默跳过：

```powershell
cmake -S . -B D:/Codex-EW4/20261110/review-host `
  -DEW4_REFERENCE_ASSETS=../../work/ew4-analysis/phone-20261110-01/assets `
  -DEW4_REFERENCE_RUNTIME=../../work/ew4-runtime/original-01 `
  -DEW4_REFERENCE_EXPERIMENTS=../../work/ew4-runtime/original-02 `
  -DEW4_REFERENCE_ATTACKS=../../work/ew4-runtime/original-03 `
  -DEW4_REFERENCE_TRACE=../../work/ew4-runtime/instrumented-01
cmake --build D:/Codex-EW4/20261110/review-host --config Release
ctest --test-dir D:/Codex-EW4/20261110/review-host -C Release --output-on-failure
```

独立执行语料测试：`reference-corpus-test <assets> <original-01>`；控制实验测试：`controlled-samples-test <assets> <original-01> <original-02>`。测试需使用冻结样本，不能用随意另一关存档代替。`ew4-data`的工具文件读取上限为64 MiB，只是取证输入防护，不是原版格式或未来游戏限制。

本机 CMake 不在 PATH，实际可执行文件为 `C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe`，ctest 同目录。

## Android 原生测试工具

用 NDK 26.3.11579264 的 `build/cmake/android.toolchain.cmake`、Ninja、C++ 静态标准库，已分别编译 x86_64 与 arm64-v8a，暂用 API 26 作为取证工具目标，不等于独立游戏最低兼容版本已裁决。

```powershell
cmake -S . -B D:/Codex-EW4/20261110/review-android-x86_64 -G Ninja `
  -DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake `
  -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=android-26 `
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release
cmake --build D:/Codex-EW4/20261110/review-android-x86_64
```

本机 Ninja 为 `C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe`，不在 PATH 时传 `-DCMAKE_MAKE_PROGRAM=...`。将 ABI 改为 `arm64-v8a` 并使用另一 build 目录可编译物理手机测试。

`ew4-inspect`、`ew4-data`及测试程序都是命令行 ELF，显式选定 adb 序列号后可推到专用 `/data/local/tmp` 目录运行。模拟器上已经执行内嵌边界测试及完整私有语料测试；物理手机只执行内嵌合成/头部样本测试，不访问原游戏私有目录。不要借此 root 手机或替换原版。

## Python 取证

使用 Python 3.11 标准库，无第三方包：

```powershell
python tools/capture_baseline.py --adb <adb.exe> --serial <明确序列号> --output <全新目录>
python tools/inventory_content.py <原始base.apk> <全新inventory.json>
```

工具保留失败并拒绝覆盖已有目标。内容清点只表示包内数据，不替代运行时可访问性核验。地区名称编译边界检查使用 `python tests/test_area_names.py`；真实101份BTL映射与Android显示资格另见地图名称收据。

可选原版动态观察器及其精确目标、依赖和失败限制见 [COMBAT-EVIDENCE.md](COMBAT-EVIDENCE.md)。Frida不参与C++构建或独立发行。攻击存档测试可单独运行 `attack-samples-test <original-03> <instrumented-01>`；纯随机重放运行 `battle-random-test`。

伤害计算单独执行 `damage-test`；函数边界输入观察加 `--damage-inputs`。运行证据与当前输入提供者边界见 [DAMAGE-FORMULA.md](DAMAGE-FORMULA.md)。

## 战斗输入与地图查询对照

`combat-inputs-test`默认验证五组从定义/局面到伤害的真实案例及合成例外；配置 `EW4_REFERENCE_COMBAT_INPUTS=<绝对夹具路径>` 后增加原版输入查询测试。该查询验证独立于局面加载对照。私有夹具生成、证据级别和未接通的运行链见 [COMBAT-INPUTS.md](COMBAT-INPUTS.md)。此生成器仅为测试适配，不是发行内容流水线。

最新查询夹具要求v2（区分国家身份与关系分组），旧v1明确拒绝。独立XML战斗目录使用 `tools/compile_combat_catalog.py` 构建、`ew4_content`运行时加载。配置 `EW4_COMBAT_CATALOG`、`EW4_ARMY_LOOKUPS` 和上述查询夹具后加入加载定义的集成验证；目录当前为v7，累积地形variant n、建筑supply/收入/招募、首都税、对白和卡牌定义，旧目录需从保留源重新导出。再配置EW4_POSITION_WORLD、EW4_POSITION_SAVE、EW4_POSITION_OBSERVATION及EW4_ATTACK_OBSERVATION后，连同下述经验、士气、火焰、单位回合、移动/抵达/国家矩阵与自然夹具及既有私有语料，该历史配置的Windows共42项CTest（包括下述死亡与平台随机对照）。测试列表以`ctest -N`与实际配置为准；未配置私有输入的内嵌测试不能取得原版对照资格。局面初始化及原版完整地图对照见 [POSITION-LOADING.md](POSITION-LOADING.md)。命令、格式与资格边界见 [CONTENT-LOADING.md](CONTENT-LOADING.md)。

攻击目标夹具用`python tools/export_attack_observation.py <原版查询.jsonl> <全新输出.txt>`导出；`attack-targets-test <目录> <世界地图> <冻结存档> <夹具>`执行完整比较。只运行无参数测试不证明原版列表一致。攻击标记、UI/AI消费者、异常与未接通的命令结算见[ATTACK-TARGETS.md](ATTACK-TARGETS.md)。

单位战斗经验夹具用`python tools/export_progression_observation.py <自然结算.jsonl> <全新输出.txt>`导出。配置`EW4_PROGRESSION_OBSERVATION`和`EW4_PROGRESSION_SAVE`后增加原版调用/保存比较，复用既有目录、世界地图和EW4_POSITION_SAVE初始源档。直接运行`unit-progression-test <目录> <世界地图> <初始档> <攻击后档> <夹具>`；无参数运行内嵌案例。必须先确认构建进程成功完成再运行CTest。边界与原版重新读取证据见[UNIT-PROGRESSION.md](UNIT-PROGRESSION.md)。

士气矩阵夹具用`python tools/export_morale_observation.py <原版查询.jsonl> <全新输出.txt>`导出；配置`EW4_MORALE_OBSERVATION`及`EW4_MORALE_SAVE`，复用目录和世界地图。直接执行`morale-test <夹具> <目录> <世界地图> <源档>`。自然回合日志使用同一导出器追加`--turns`，执行`morale-test --turns <自然回合夹具>`；CMake的`EW4_MORALE_TURN_OBSERVATIONS`接受用分号分隔的夹具路径列表，每份增加一个测试。本轮为回合3→4及4→6两份。没有私有输入时`morale-test`仅执行内嵌案例。证据分层、原版缓存行为、隔离查询与自然到期边界见[MORALE.md](MORALE.md)。

火焰内嵌测试为`fire-test`；原版隔离矩阵为`fire-test <矩阵>`，配置`EW4_FIRE_OBSERVATION`加入CTest。自然记录用`python tools/export_fire_observation.py <自然跟踪.jsonl> <全新夹具>`导出格式2；执行`fire-test <自然夹具> <目录> <世界地图> <初始存档>`。CMake配置`EW4_FIRE_NATURAL`和`EW4_FIRE_SAVE`，复用目录及世界地图；本轮分别为instrumented-09/natural-fire-v3.txt和instrumented-08/round6.sav。原厂SO只在独立的私有取证进程中生成预期结果，C++测试程序不加载它。最新Windows资格为Debug构建，使用`--config Debug`和`ctest -C Debug`；旧Release文件不是本次资格对象。详细证据见[FIRE.md](FIRE.md)。

单位回合内嵌测试为`unit-turn-test`；配置`EW4_TURN_MATRIX`执行`unit-turn-test <原版矩阵>`（格式EW4-TURN 2）。自然记录用`python tools/export_turn_observation.py <自然turn.jsonl> <全新夹具>`导出，配置`EW4_TURN_NATURAL`并复用v3目录、世界地图，执行`unit-turn-test <自然夹具> <目录> <世界地图>`。当前输入为instrumented-10/turn-matrix-v3.txt、natural-turn-v2.txt、combat-catalog-v3.txt；文件名v2/v3是本地取证迭代，不同于夹具格式版本。规则、探针边界、失败记录及三平台资格见[UNIT-TURN.md](UNIT-TURN.md)。

移动内嵌测试为`movement-test`；配置`EW4_MOVEMENT_MATRIX`加入原函数矩阵，另配`EW4_MOVEMENT_NATURAL`、`EW4_MOVEMENT_SAVE`加入真实地图/存档加载查询对照。输入分别为instrumented-11/movement-matrix-v1.txt、natural-movement-v2.txt、instrumented-10/round8.sav。当前加载器要求 `instrumented-22/combat-catalog-v7.txt`，地图沿用 `europe.bin`。原始规划查询不代替行动授权；导出及直接运行命令见[MOVEMENT.md](MOVEMENT.md)。

完整移动配置`EW4_MOVEMENT_ACTION`，当前自然夹具为instrumented-15/movement-actions-v5.txt（格式2，增加死亡事件编号）；另配`EW4_OUTCOME_NATURAL`与`EW4_ARRIVAL_NATURAL`检查行动后的国家/结果及事件/警告。国家原矩阵配置`EW4_OUTCOME_MATRIX`，完整即时抵达原矩阵配置`EW4_ARRIVAL_MATRIX`（格式EW4-ARRIVAL 2，instrumented-14/arrival-matrix-v2.txt）。完整参数和资格边界见[BATTLE-OUTCOME.md](BATTLE-OUTCOME.md)与[MOVEMENT-ARRIVAL.md](MOVEMENT-ARRIVAL.md)。

死亡测试为`tile-damage-test [原版矩阵]`，CMake配置`EW4_DEATH_MATRIX=<绝对路径>/instrumented-15/death-matrix-v2.txt`；平台随机测试为`platform-random-test [Android libc输出]`，配置`EW4_PLATFORM_RANDOM=<绝对路径>/instrumented-15/platform-random-x86_64.txt`。均默认执行内嵌状态/异常检查，只有配置私有输入才执行原输出对照。原始探针、二次种子覆盖修正和资格边界见[TILE-DAMAGE.md](TILE-DAMAGE.md)。

攻击集成为`attack-action-test [原版矩阵]`，配置`EW4_ATTACK_MATRIX=<绝对路径>/instrumented-16/attack-matrix-v6.txt`；无参数只验证拒绝/原子性。自然链用`python tools/export_attack_chain.py <instrumented-07/natural-settlement.jsonl> <全新输出>`导出，配置`EW4_ATTACK_CHAIN=<绝对路径>/instrumented-16/natural-attack-v3.txt`，复用目录、世界地图和EW4_POSITION_SAVE。直接运行`natural-attack-test <目录> <世界地图> <after-ai-turn.sav> <自然夹具>`。本轮在原42项基础上新增3项，Windows共45项CTest通过；Android x86_64运行矩阵与自然链通过，ARM64仅完成构建、因手机离线尚未执行。具体覆盖/限制见[COMBAT-SETTLEMENT.md](COMBAT-SETTLEMENT.md)。


国家与整轮最新构建输入：`EW4_COUNTRY_TURN_MATRIX`、`EW4_COUNTRY_ECONOMY_NATURAL`见COUNTRY-TURN；`EW4_BATTLE_TURN_MATRIX`与`EW4_ROUND_EVENTS_MATRIX`必须同时配置，分别指向instrumented-18/battle-turn-matrix-v1.txt和round-events-matrix-v3.txt。`EW4_BATTLE_TURN_NATURAL`指向同目录natural-battle-turn-v1.txt，另需v5目录、EW4_POSITION_WORLD和EW4_MOVEMENT_SAVE。当前全部私有输入配置下Windows有51项CTest；历史段落计数仅对应各自阶段。具体测试列表仍以本地配置为准。

直接执行：`battle-turn-test`验证内嵌提示/原子性；`battle-turn-test <外层矩阵> <事件矩阵>`对照原库；`battle-turn-test <自然夹具> <v5目录> <europe.bin> <round8.sav>`核对加载定义与游标。三个运行方式的证据范围不同，不能互相代替。Android不配置主机私有测试路径时应将上述三个变量留空，构建独立ELF后显式推送专用AVD运行。ARM64本轮未运行，详见[BATTLE-TURN.md](BATTLE-TURN.md)。

AI 战术对照配置 `EW4_AI_TACTICS_MATRIX=<绝对路径>/instrumented-19/ai-tactics-v1.txt`，执行 `ai-tactics-test <矩阵>`；无参数执行类别/选择边界和规划后实际移动/攻击结算。全部已有私有输入加这两项时为 53 项 CTest。Android 构建把该变量留空，另将独立 ELF 和矩阵推到本项目专用目录。该程序不加载原库；战略/生产及完整 AI 回合不在当前资格内，详见 [AI-TACTICS.md](AI-TACTICS.md)。


战略及完整单位计划对照配置 `EW4_AI_STRATEGY_MATRIX=<绝对路径>/instrumented-20/ai-strategy-v2.txt`，复用 `ai-tactics-test <矩阵>`；格式版本2增加国家资源/冷却、生产上下文、全行为、全部国家领土顺序与随机状态。保留格式1战术矩阵回归，当前完整私有配置为54项CTest。Android构建此变量留空，推送独立ELF和矩阵后运行。无参数测试同时验证战略计划实际提交到移动结算；仍不证明生产与完整AI回合。最新范围见 [AI-STRATEGY.md](AI-STRATEGY.md)。


卡牌与生产输入：先重新执行 `tools/compile_combat_catalog.py` 生成v6目录（旧目录不能冒充新增定义），本次为instrumented-21/combat-catalog-v6.txt。配置 `EW4_PRODUCTION_MATRIX=<绝对路径>/instrumented-21/production-v2.txt` 和 `EW4_PRODUCTION_CONTENT=<绝对路径>/instrumented-21/production-content-v1.txt`，两者均需 `EW4_COMBAT_CATALOG`。执行 `production-test` 为内嵌边界；`production-test <v6目录> <矩阵>` 对照成本/可用量/计划；`production-test --content <v6目录> <内容观察>` 对照真实初始化定义。完整私有配置为57项CTest，Android两个观察变量留空后单独推送运行。详见 [PRODUCTION-INPUTS.md](PRODUCTION-INPUTS.md)。


即时卡牌购买：重新导出v7目录，含明确建筑上限（不能用等级行数代替）。配置 `EW4_CARD_ACTION_MATRIX=<绝对路径>/instrumented-22/card-action-v5.txt` 和 `EW4_COMBAT_CATALOG=<绝对路径>/instrumented-22/combat-catalog-v7.txt`，既有私有输入继续保留。`card-action-test`验证购买失败原子性、招募和后续国家回合；`card-action-test <v7目录> <原版矩阵>`逐项核对放置/结算。当前Windows完整私有配置59项CTest通过；Android构建矩阵变量留空后推送运行，ARM64本次只有构建。范围与失败证据见 [CARD-PURCHASES.md](CARD-PURCHASES.md)。此前v1–v6资格是各自历史记录，不是当前加载器支持的输入版本。

生产计划：复用v7目录，增加 `EW4_PRODUCTION_PLAN_MATRIX=<绝对路径>/instrumented-23/production-plan-v2.txt`。`production-plan-test`执行计划→实际购买→后续计划的内嵌集成；`production-plan-test <v7目录> <原版矩阵>`对照六类计划和真实原入口的生产分派。完整私有配置61项CTest；Android构建该变量留空，再推送独立程序、目录与矩阵运行。取证脚本、受控原对象、构建命令及日志冻结于对应私有现场的harnesses/与收据，不把原库加入CMake依赖。范围见 [AI-PRODUCTION.md](AI-PRODUCTION.md)。

酒馆/场景将领验证：`tavern-test`执行内嵌加载、失败原子性和规划/购买集成；`tavern-test <原观察矩阵>`执行EW4-TAVERN 1格式对照，CMake变量`EW4_TAVERN_MATRIX`。当前私有输入为instrumented-24/tavern-v1.txt，完整Windows配置为63项CTest。共享将领加载改动复用既有真实整图夹具；Android独立程序不加载原厂SO。证据和剩余边界见[TAVERN-COMMANDERS.md](TAVERN-COMMANDERS.md)。

AI分步执行：`ai-execution-test`验证排队/单次结算及失败保留；`ai-execution-test <v7目录> <原矩阵>`核对原外层更新并续接正常移动/攻击至玩家回合。配置`EW4_AI_EXECUTION_MATRIX=<绝对路径>/instrumented-25/ai-execution-v5.txt`并保留`EW4_COMBAT_CATALOG`；完整Windows配置65项CTest通过。Android构建该矩阵变量留空，推送独立ELF、目录与矩阵运行。当前完整命令、日志和工具冻结于instrumented-25；范围见[AI-EXECUTION.md](AI-EXECUTION.md)。

独立保存：新增无第三方依赖的`ew4_persistence`。`save-game-test`检查字段/损坏/AI续行；`save-game-test --store <本项目新测试目录>`检查磁盘提交/恢复；`--map <v7目录> <europe.bin> <round8.sav>`检查冻结真实地图保存续行。当前完整Windows配置67项CTest。进程异常退出与跨平台记录见instrumented-26/工具和收据，ARM64仅构建；已通过的未变化验证复用，不因文档或新增独立案例重复整套测试。详见[INDEPENDENT-SAVES.md](INDEPENDENT-SAVES.md)。

总部增量：`commander-lifecycle-test`检查上阵/成长/死亡/归属/保存；`--reference <growth-reference-v2.txt>`复用16例原函数观测；`<staged-assets> <冻结HQ样本> <新独立保存目录>`重放真实土伦与AI续行。当前配置68项测试，本轮只执行受影响范围。最新Android开发构建与运行边界见[HEADQUARTERS-INTEGRATION](HEADQUARTERS-INTEGRATION.md)。


跨关卡总部：`career-test <新证据目录>`检查招募/部署/保存/中断/换关；`career-test --assets <staged-assets>`检查真实目录与土伦→征服携带。构建工具另生成`recruitment.txt`和独立profile内容哈希，保持battle content ID不变，并绑定全部src源码。最新APK、实装范围与未还原的军校候选规则见[CAREER-INTEGRATION](CAREER-INTEGRATION.md)。

## 1805 战区实验与回放

在已生成的私有 APK 资源目录上执行。输出选用新目录。实验以新进场的随机状态起步，观察到指定回合或终局。多国对照中的 `local` 使用既有局部增强 AI，`enhanced` 启用国家战区计划。

```text
ew4-playthrough observe ASSETS world1805-v3.btl 1 1805 enhanced local steady domination 30 RUN
ew4-playthrough replay-observation ASSETS RUN
ew4-playthrough replay-observation ASSETS RUN --before-step 4381 NEW_DIRECTORY
python tools/compare_world_fronts.py EXE ASSETS BATCH --seats 0 1 11 31 10 2 --seeds 1805 1812 --policies enhanced:local local:enhanced --rounds 180
```

复现战区新版长局时指定 `--scenario world1805-theater.btl`。例如以下命令使用地图 3205 的四个开局、两组种子和双方增强策略。

```text
python tools/compare_world_fronts.py EXE ASSETS NEW_BATCH --scenario world1805-theater.btl --victory domination --seats 1 0 2 31 --seeds 1805 1814 --policies enhanced:enhanced --rounds 120
```

`batch.json` 记录地图、各席位开局、数值目录和可执行文件的哈希。各局保留 `endgame-window50.json` 和原始输入、命令及存档。受控局面的 `world-scene` 与 `resume-world-scene` 另写 `joint-forecasts.tsv` 和 `joint-command-results.tsv`，用预测编号匹配单位、预计路径与实际结算。预测编号没有对应命令表示观察期内未记录到匹配命令。

`--before-step` 的步号从 1 开始，包含电脑结算和提示推进等无玩家指令的步骤。完整回放与终局相符后，`NEW_DIRECTORY/checkpoint.ew4save` 保存指定步骤执行前的局面，可用作 Android 世界征服存档或 `resume-world` 的起点。

`experiment.tsv` 保留输入，`commands.tsv` 记录结算的电脑命令与玩家输入，`rounds.tsv` 记录回合边界观察，`timing.tsv` 单列规划与结算耗时。首尾存档分别保存战斗、平台与战略随机状态。战略骰子参与国家开局方略、战区偏向及后续外交选择。回放比较这三项状态。回放从起始存档重放玩家输入，电脑逐次重新规划，最后比较完整局面。执行失败保留现场和原因。设备存档比较命令 `compare-world-saves ASSETS SAVED LOADED` 核实冷启动后的新一代存档。设备行动可使用 `compare-world-command ASSETS BEFORE AFTER move|attack SOURCE TARGET` 重放整条已提交命令，比较结算及随机流。`tests/android_delivery_opening.py SERIAL APK EVIDENCE --supply --field-report --expect-motion` 单独从法国开局验证制造、炮击、配发和冷恢复。英国航行单独执行。可用 `--turning` 选择三步转舵航线，`--record` 保存乌尔姆炮击录屏。`--development` 单独从大清开局在广州投资海运，冷启动后核对国库与路线等级。主机可以用 `compare-world-command ASSETS BEFORE AFTER reform CITY TRACK` 将同一笔投资与设备完整状态比较。

同一局面的实验可在 `observe` 的输出目录参数后指定 `recruit-gold=125`、`farm-food=125` 或 `city-tax=125`。数值为原目录值的百分比，只在该推演进程生效。城市税也包括目录中的首都税。回放时使用原始资源目录，按实验记录重建候选值，并核对 `catalog-changes.tsv` 的原值、候选值与完整战果。现行价格使用 `standard`。

```text
python tools/compare_world_fronts.py EXECUTABLE ASSETS OUTPUT --seats 0 31 --seeds 1805 1812 --policies enhanced:local local:enhanced --trials standard recruit-gold=125 --rounds 8
```

`batch.json` 记录实际可执行文件和数值目录的摘要。逐回合表列出真实新增部队与离开棋盘的部队，后者包括灭国移除。营垒也占用一个部队位置。汇总按玩家席位记录国库、生产、损失和改令次数，超过观察窗口的对局保留为进行中。

每场批量试验的 `endgame.json` 列出最后 50 个实际推演回合中哪些城市反复易手、多少城最后更换了控制国，以及终局没有城市的部队所属国家在此期间实际行军和攻击的次数。可以对已结束的观察目录重新选取窗口，例如 `python tools/world_endgame.py OBSERVATION --window 65`。终局快照可能属于下一回合。缺少灭国标记的早期记录会将存活国数标为 `null`。

私有设备验收在同一份签名 APK 上分别新开英国、法国、大清和海地四盘棋。各国独立记录玩家命令、国库、操作前后存档和冷启动结果。一场失败时继续执行具备条件的其余对局，各国诊断保存在对应目录。全部通过后生成私有交付附件。海地征兵可用 `compare-world-command ASSETS BEFORE AFTER card CITY CARD` 在真实规则上复核。
