# 《欧陆战争4》代码职责与验证

本次检查涵盖经典战役、征服、可选的 1805 世界征服、两套安卓界面、资源生成和构建。维护时可以从下表找到实际拥有某项行为的代码。

| 改什么 | 去哪里改 | 哪一层使用结果 |
| --- | --- | --- |
| 原始地图、战役和存档格式的读取 | `src/reference` 解析输入，`src/content` 将战斗目录和开局资料转换为规则使用的数据 | `src/runtime` 创建战局 |
| 交火怎么算 | `src/rules/damage.cpp` 管抽取与反击顺序，`damage_formula.cpp` 管加成、减免与取整，`steady_attack.cpp` 管求稳的分布和取样 | 进攻执行、预览、电脑预测共用计算结果 |
| 电脑为什么选这个动作 | `src/rules/ai_engagement.cpp` 比较可行动作，`ai_combat_forecast.cpp` 推算交火和集火顺序，`ai_garrison.cpp` 衡量驻守收入与据点威胁 | `ai_execution.cpp` 提交和执行指令 |
| 生涯中的将领、装备和存档 | `src/runtime` 管业务状态，查询装备资格和可操作将领可用只读生涯数据。 `src/persistence/game_save.cpp` 负责编解码，`save_validation.cpp` 检查战局和生涯状态，`save_store.cpp` 管磁盘提交与恢复 | 安卓入口和命令行走同一套规则 |
| 经典版显示什么 | `android/career_snapshot.cpp` 从显式传入的生涯及配置生成总部、战役、征服和商店数据。 `BattlefieldBackground.java` 管地形与地名缓存，`BattlefieldAccessibility.java` 管可见地块和可执行操作的无障碍表示 | `android/native_game.cpp` 连接原生调用，`MainActivity.java` 协调界面与输入 |
| 世界征服怎样推进一回合 | 安卓主战场调用与经典征服相同的 C++ 回合、战斗、移动和生产规则。剧本编成见 `tools/world_tactical_1805.py`，`tools/world_formations.py` 读取原剧本将领并布置军队，`tools/compile_tactical_world.py` 编译战场地形和目标，`tools/world_overview.py` 生成选国预览，`tools/world_coast.py` 从可走地块生成海岸。安卓的 `WorldAtlasArt` 绘制世界征服选国界面的文字与控件，`WorldObjectiveMap` 排布攻守地名，`WorldCityLabels` 在战场绘制城市名 | 每次行动写入当前世界战局的独立进度 |
| 世界地图如何显示和操作 | `src/gles/map_camera.cpp` 管镜头，`gles_scene.cpp` 管场景。`android/world_*json.cpp` 与 `world_snapshot.cpp` 生成选区、覆盖层、详细资料和操作结果。扩展界面位于 `android/expansion/java`，外交与军需弹窗共用主题，通过回调向活动页报告实际操作 | 构建时按 `EW4_WITH_GLOBAL_EXPANSION` 和安卓构建选项纳入扩展 |
| 构建与生成数据 | `tools/profile_assets.py` 生成生涯表及内容标识。`world_geography.py` 管投影和地形运算，`world_1805_setup.py` 管开局设定，`world_binary.py` 编码地图。`tools/build_android.py` 负责组装和签名 | 根 `CMakeLists.txt` 定义生产目标，`cmake/Tests.cmake` 注册测试 |

**状态由业务层持有。** 显示代码读取快照，规则层决定伤害、收入和兵力，存档层在编解码边界复验状态。早期省份版的 `src/global`、GLES 和独立 Activity 保留在源码中，用于读取旧实现和运行旧回归。当前发行的世界扩展使用经典战场。

**依赖可检查。** `cmake -P cmake/CheckSourceDependencies.cmake` 核对 C++ 模块的直接包含关系，例如运行时可以使用规则，而规则不能反向包含生涯运行时或安卓头文件。该检查也在 CTest 中执行。

## 本次验证

- 本地含参考样本并开启世界扩展的构建通过 81 项检查，包含原版行为对照、世界征服不变量、存档和模块依赖。
- 86 个战役按重构前同一随机种子运行，胜负、结束回合、执行步数完全相同。95 个开局的状态、步数和结算记录也相同。土伦和美洲的 5 组整轮对照逐字节比较了指令、交火、前后局面及随机数记录。
- 在相同地理输入和 256 × 128 尺寸下，旧、新生成器产出的 EWG3 地图、地形贴图及预览图逐字节一致。
- 在专用 x86_64 安卓模拟器上，从旧版本覆盖安装后，经实际界面完成普通攻击、求稳、反击和重启读档。扩展版从主菜单进入世界地图，打开外交和军改界面，结束首回合后读到第二回合及新资源余额。两版安装包都包含 arm64-v8a，实体手机未在本轮验证。



1805 补给结算与登陆冷读。战局 29、生涯 34，兼容旧档读取。扩展海上补给成本随单位跨地形保留，移动不结算。协议和测试入口见 [登陆后立即保存](../evidence/ai-coordination-20261212/landing.md)。
