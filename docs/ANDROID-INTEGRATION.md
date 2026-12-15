# 独立 Android 游戏接入

2026-12-16 研究分支[地图展示试验](../evidence/ai-coordination-20261212/grid211.md)将 74,352 格展示数据按实际场景分别读取。新构建使用独立表，旧十字段包可读。两个宽 216 的场景分开验证。运行 `python -B -I -S tests/visual_grid_test.py`，有旧包和新包时追加 `--apk-pair <旧包> <新包>`。原生规则和 7fefbbf 试玩不变。

当前交付已到phase104，版本、安装升级、实际继续与剩余资格见[交付审阅](DELIVERY-REVIEW.md)及[STATUS](STATUS.md)。phase105已完成相同交付载荷的20次普通可见回合，P95 125.734秒，通过D018的130秒判据；完整生涯、日志和保护恢复核对通过。下文为最初Android切片的历史证据，其中的“未完成能力”和旧包身份不作为当前状态。

2026-11-10，现场 `work/ew4-runtime/integrated-01`。执行 Owner“先让完整游戏跑起来，再针对实际差异补充逆向”的最新要求，复用已有规则与保存资格。本阶段没有扩展原函数矩阵。缺陷仍记录于 [Issue #2](https://github.com/xxu29958-jpg/ew4-rebuild/issues/2) 和 [Issue #3](https://github.com/xxu29958-jpg/ew4-rebuild/issues/3)。

后续总部战斗与格式升级已接入，相关边界见 [HEADQUARTERS-INTEGRATION](HEADQUARTERS-INTEGRATION.md)。原版战场素材见 [BATTLEFIELD-ART](BATTLEFIELD-ART.md)，资源栏、操作按钮与肖像见 [BATTLE-HUD](BATTLE-HUD.md)，动作及暂停恢复见 [BATTLE-PRESENTATION](BATTLE-PRESENTATION.md)，开火特效及真实声音验证见 [BATTLE-EFFECTS](BATTLE-EFFECTS.md)，战役/征服选关见 [SCENARIO-MENUS](SCENARIO-MENUS.md)，启动/主菜单/首战见 [STARTUP-FLOW](STARTUP-FLOW.md)，C++字体见 [CPP-TEXT](CPP-TEXT.md)，总部付费晋升见 [PROMOTION-INTEGRATION](PROMOTION-INTEGRATION.md)，军校招募/刷新见 [ACADEMY-INTEGRATION](ACADEMY-INTEGRATION.md)，总部将领/装备页见 [HEADQUARTERS-MENUS](HEADQUARTERS-MENUS.md)，物品库/商店/公主见 [STORE-PRINCESS-MENUS](STORE-PRINCESS-MENUS.md)，将领整编见 [REGROUP-INTEGRATION](REGROUP-INTEGRATION.md)，战役科技见 [TECHNOLOGY-INTEGRATION](TECHNOLOGY-INTEGRATION.md)，设置/音频控制见 [OPTIONS-INTEGRATION](OPTIONS-INTEGRATION.md)，音乐共享随机见 [MUSIC-ENTRY](MUSIC-ENTRY.md)，移动撤销/启动绘制及最新构建见 [MOVEMENT-UNDO](MOVEMENT-UNDO.md)。以下操作记录保留其原构建身份。

## 可操作结果

独立包名 `org.ew4.rebuild`，开发版 `0.1-dev`。本阶段 APK 为 `work/ew4-runtime/integrated-01/build-v6/ew4-independent-dev.apk`，SHA-256 `24dee8ae9590bc3c1ce6e78c42b2d304b3426f72e97f82967fb98e6e113ebe11`。仅在 EW4M0_20261110 / emulator-5582 / Android API36 x86_64 安装运行；ARM64 已构建，未借用旧实机资格。它是可玩的开发切片，未作为最终发行交付。

Android 原生界面提供关卡/国家选择、地图平移缩放、地块选择、合法移动/攻击提示、购买及酒馆入口、敌军行动、对白/回合确认、胜败显示、保存/继续及历史存档选择。显示暂用自绘六角格和兵种标记，未完成原版美术、动画和完整菜单。

`runtime::new_game` 由 Android 与内容运行工具共用，载入关卡、地图和 v7 目录后创建唯一 `GameState`。JNI 单一串行工作队列调用现有规则；Java 只消费快照，不维护另一份兵力或经济事实。进度保存在本包私有 `files/independent-saves`，每次开局新建目录；新旧局均可从关卡→载入存档进入。内容 ID 绑定规则数据；新增展示名称不会使已有规则快照失效。

## 实际操作与复用边界

| 证据 | 观察到的结果 |
| --- | --- |
| v3 土伦港 UI | 三段开场对白；步兵 2786→2943；舰队 2703→2780 后攻击 2779，造成61、反击59；全部敌国行动后进入玩家第2回合。 |
| v3 招募/重启 | 在2782招募轻炮，金币297→207、工业114→74；保存后强制结束PID6548，新PID7471读回相同回合/资源和已购单位，两个快照文件哈希保持。 |
| v3 欧洲1798 UI | 选择法国，完整各国行动后进入第2回合；不是完整征服胜利证明。 |
| v5 生命周期 | 从第2回合AI国家3退到后台并保存，再结束PID7892；PID8119恢复同一国家、单位总数/兵力和随机状态，继续至玩家第3回合。 |
| v5 土伦终局 UI | 从正常新开局连续结束玩家回合，实际显示第23回合战败；没有修改兵力、回合或胜负条件。此轨迹证明终局消费者，不是玩家获胜攻略。 |
| v6 安装升级/历史存档 | 更新保留 v3/v5 的独立进度；历史存档列表可选，内容 ID 保持。 |
| v6 拒绝购买恢复 | 载入从独立长局捕获的曼图亚第9回合受控快照；运输购买被规则拒绝，正常继续到玩家第10回合，未报致命故障。该输入是诊断快照，不冒充原版存档迁移或自然UI开局。 |

v6 复用未改变的攻击、移动、购买、保存、回合与显示行为的 v3/v5 运行结果；只追加受改动影响的拒绝购买、存档选择及最终包验证。原规则/存档实现未改，继续沿用 instrumented-22/25/26 的资格，没有重跑67项旧CTest。完整构建与证据哈希见 `evidence/baseline/android-integration-validation.json`。

95个单机数据入口（87战役、6征服、2教程）通过同一开局链、首轮AI和完整模型保存/读回。`ew4-play-scenarios` 在Android上使用固定种子1729、普通排队/结算，并实际推进规则；它不是原厂核心或模拟成功返回。长局模式让玩家一直等待，AI正常执行，逐轮核对保存恢复，并要求真实胜败才能通过。它只能发现这条输入轨迹的挂起/异常/终局问题，不能代替各关目标完成、原版差异对照或完整征服胜利验收。

长局最终结果：95个场景均到达规则终局，复用87项未受影响的通过结果，仅补跑8项受到购买拒绝处理影响的轨迹。六张征服分别在113/55/243/65/273/120回合以玩家战败结束，最长教程等待轨迹309回合。结果索引为 `combined-scenarios.json`；不把持续等待导致的战败称为完整征服获胜。

## 本轮发现与修复

- 首次 Java 编译误用 Android stub 作为引导类库，导致 LambdaMetafactory 缺失；改为 Java8 release + Android classpath，D8承担 Android 脱糖。
- Windows生成的关卡索引含CRLF，JNI未去除CR导致所有关卡被判未知；修复读取，失败的v2现场保留。
- 前后台与普通点击可能打断AI调度；改为一个可撤销的调度任务和进程级串行规则队列，返回前台读取最新状态再继续。
- 长局暴露适配层把“AI购买被拒绝”一律当成致命错误。既有 `AI-EXECUTION.md` 已记录原版可再次规划被拒绝的卡牌；既有购买证据覆盖拒绝。修复仅移除适配层的额外暂停，保留实际拒绝及日志；没有让购买强行成功，也没有删候选或改变随机选择。验证器改为断言拒绝不会修改局面/经济/总部/随机状态，记录次数并继续原规划。旧失败报告保留，已通过且未受影响的长局直接复用。

## 未完成的游戏能力

总部将领获得、配置、成长与跨战役档案，原版进度解锁/奖励/成就、物品操作、完整教程、多人模式及离线裁决、设置和最终美术尚未交付。选择任意关卡的开发入口不等于原版解锁流程；征服可选国家范围、选定国家的开局顺序和初始随机种子生命周期仍待真实流程对照。现有战斗规则使用将领/装备效果，但没有总部用户流程。完整原版玩家存档迁移没有承诺。

M1 所需安装、操作、双方回合、攻击/将领效果、胜败显示和退出恢复现已有实际证据；M0范围核实、M2–M4全内容和原版等价验收继续进行，未宣布完整游戏完成或Owner签收。接下来优先补完整游戏中的总部/进度消费者，并从实际关卡差异决定逆向范围。


总部入口与当前/历史进度已于instrumented-28接入，最新开发APK为build-v2。原阶段的95入口/长局结果只复用于未改变的战斗规则；全局进度、真实招募与换关恢复采用新的定向实操证据，见[CAREER-INTEGRATION](CAREER-INTEGRATION.md)。

## phase74：可重复打包与实际升级

2026-11-11。`tools/apk_archive.py`将AAPT资源与自研库、DEX按固定顺序和时间组合，保留各资源压缩类型，之后沿用zipalign与原开发签名。相同载荷不再受编译文件时间影响；重复路径、与追加文件重名及已存在目标均明确拒绝。三个归档测试包含不同顺序/时间/权限的相同输入、重复项和目标保护的正反例。

完整候选位于 `D:/Codex-EW4/20261110/runtime74/build-c/ew4-independent-dev.apk`，SHA256 `c6376697a8c1bd9ffdd29b5340eff3491ba904b61d7f40bb3b76d3620d64602a`。`build-d`重复构建的最终签名字节完全相同；签名v2/v3通过。390个非签名条目（包括DEX、两ABI自研库、数据和原创技术样例）与phase68完全相同，15个音频文件保持存储模式，既有规则资格直接复用。初次build-a/b未传可选美术参数，仅用于定位打包行为，没有安装；完整候选使用下列参数。

```powershell
$env:TEMP = 'D:/Codex-EW4/20261110/runtime51/temp'
$env:TMP = $env:TEMP
& 'D:/Codex-EW4/art-isolation-20261111/venv/Scripts/python.exe' tools/build_android.py `
  --assets 'C:/Users/Xy172/Documents/Codex/2026-11-10/4-c-v0-1-owner-2026-2/work/ew4-analysis/phone-20261110-01/assets' `
  --catalog 'D:/Codex-EW4/20261110/runtime68/build-v1/assets/combat-catalog.txt' `
  --output '<新的D盘输出目录>' `
  --build-root 'D:/Codex-EW4/20261110/runtime51/android-build' `
  --keystore 'C:/Users/Xy172/Documents/Codex/2026-11-10/4-c-v0-1-owner-2026-2/work/ew4-android-signing/rebuild-dev.jks' `
  --art-production 'D:/Codex-EW4/meishu' `
  --art-manifest 'D:/Codex-EW4/meishu/samples/manifest.json'
```

实际安装对象为专用 `emulator-5586 / EW4AudioQA_20261110 / API36 x86_64` 中既有 `org.ew4.rebuild`，不是5582主安装；升级前后两份生涯、锁文件和偏好原字节保持。实际点击说明→主菜单→继续，恢复旧QA生涯的敌军中途进度，完成30步AI行动并显示法国第2回合；确认回合提示后297/114/239资源，冷启动继续全状态一致。菜单、地图、音乐以及十个音效样本加载，真实战斗音效流启动，相关进程日志无解码或崩溃错误。无声模拟器不据此宣称扬声器实听通过。检查结束应用已停止，5586的`aiperf68`阿尔及利亚长局未操作。

最初仅以音乐抽样和AI推进进行比较时失败，进一步定位到旧QA生涯缺少学院/科技状态。Android原有初始化会补齐学院报价并使用共享随机流；宿主`verify-resumed`漏算此步骤。按生产冷启动/恢复顺序修正宿主对照后，30步与冷重入0步均整份相等；缺少音乐抽样和多确认一次提示两个负例仍明确失败。保留初始失败记录，不修改游戏行为来迁就测试。

收据：[reproducible-apk-validation.json](../evidence/baseline/reproducible-apk-validation.json)。两次构建使用同一工具链和原生缓存，不等同跨机器/全清洁构建复现；ARM64本轮构建未上实体设备。该增量不代表完整自然征服、商业离线方案、正式发行或M4签收完成。

## phase77：空原生缓存构建

`tools/build_android.py`现在先配置两种ABI的CMake工程，再构建自研库；`--build-root`可以指定尚不存在的D盘目录。固定NDK26.3.11579264、API26、静态C++库及原Release参数，实际编译命令仍包含`-g -O3 -DNDEBUG`。调试路径统一映射为固定目录，不改变源码中的`__FILE__`或规则算法。自定义CMake/Ninja可通过`--cmake`与`--ninja`指定；构建收据记录配置及工具路径。

从两个互不复用的空缓存`runtime77/native-a2`和`runtime77/native-b`分别构建，两份最终签名APK逐字节一致，SHA256为`8ee074e1144b47d0e56b088927efe879eaf0507bfb1b27b036cce43b68d6fb61`。385资源条目与phase76相同；两种ABI均重新编译，最终包仍只有自研SO及自研Java生成的DEX。首次配置因Ninja路径多一级目录失败，已修复，失败日志保留。

产物：`D:/Codex-EW4/20261110/runtime77/build-a2/ew4-independent-dev.apk`；收据：[clean-native-build-validation.json](../evidence/baseline/clean-native-build-validation.json)。此结果证明同机、同工具链、同源文件及数据输入下的空缓存复现，尚非跨机器或实体ARM64资格。此包的离线玩家入口另见[商品发放](PRODUCT-GRANTS.md)。

## phase79：主模拟器迁往D盘

C盘再次只剩约9MB时，停止并同步主模拟器5582，将本项目完整AVD迁至 `D:/Codex-EW4/20261110/main-avd/EW4M0.avd`。25个文件、7,090,091,182字节在复制后及经旧路径联接读取时均通过逐文件SHA256比较；随后删除C盘原副本，保留唯一D盘数据。原AVD配置和启动参数未变，已有快照也完整保留；C可用空间实测由8,798,208升至7,022,579,712字节。

同一AVD冷启动后，phase78精确APK仍在，原版3份存档与独立版数据合计46文件字节一致。实际进入菜单→总部→原版样式本地领取页，105勋章/1徽章/4栏位保持，无崩溃或绘制错误。未启动原版应用，未领取测试奖励。5586的phase75征服驱动继续运行，未重启或改动其状态；游戏源码/APK未变，规则与既有UI交易验证复用。

同时更正phase78清理归属：12个旧PDB位于C盘；另一批224个object/链接中间文件实际经祖先目录联接落在D盘runtime49当前宿主缓存，未释放C空间。先前“当前D缓存未动”的描述不准确，已修订原收据；宿主可执行文件、库、最终APK、原样本、数据和证据未删，下一次必要编译按需生成中间文件。原清理预览及结果保留。收据：[main-avd-relocation-validation.json](../evidence/baseline/main-avd-relocation-validation.json)。
