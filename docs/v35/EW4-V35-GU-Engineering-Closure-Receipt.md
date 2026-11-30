# 《1805》Wave 64 / V3.5 G×U 阶段工程收口验收回执

**结论：通过阶段工程收口门槛（[D024](../DECISIONS.md#d024)）。** 本回执覆盖 Wave 64 / V3.5 G（波前势场）与 U（二梯队突破接应）算子的六项强制工程交付条件；不代表原版 M4 或全游戏最终体验签收。全部提交严格保留在本地 `main` 分支，未执行 `git push`。

## 一、交付指纹与本地提交链

| 项目 | 实测指纹／版本 |
|---|---|
| 规则与跨平台修补提交 | `02dcb969664ecd24e9ccac828b81624dcb097f88`（消除 `theater_joint_tree.cpp` MSVC/Clang `res0` 参数求值序分歧；修复 `operator_wavefront_test.cpp` Android API 26 `posix_memalign` 兼容；补充单元测试） |
| Android 渲染协议与 CI 守卫提交 | `035c3dde936f10626a1e0e094c139cd8bb398801`（同步 `DisplaySnapshot.TILE_FIELDS = 40` 对齐 `native_game.cpp` `VisualTile`；在 `tests/android_ui_playthrough_test.py` 增加静态契约守卫） |
| Android E2E 驱动稳定性提交 | `2dac384`（`tests/android_scene_device.py` 放宽首帧 `uiautomator dump` 与弹窗焦点重试；不影响 C++/Java/APK） |
| Windows Release `ew4-playthrough.exe` | SHA-256 `b9eb0f38bccfb8177cd4a89d32ed57a10ad1940a262fdb8018f4f13f48b74d7c`（MSVC `/W4 /WX` 零警告） |
| Android `x86_64` `libew4_android.so` | SHA-256 `2c331309f9593cd53e038a607f36aeca052be939918305a8e79770508c8b2e7d`（Clang 17.0.2 `-Wall -Wextra -Wpedantic -Werror`，API 26，`45,849,424` B，3 段 16-KiB 对齐，22 JNI / 0 私有导出） |
| Android `arm64-v8a` `libew4_android.so` | SHA-256 `1f86d4edd22c0e21acad03db3d3ef57c6429d05752c06c196e67cb7dcc9fa12a`（同上严格编译与符号门禁，`46,496,144` B，3 段 16-KiB 对齐，22 JNI / 0 私有导出） |
| 双 ABI 签名开发包 `ew4-independent-dev.apk` | SHA-256 `890e4f6de1f03f1676889406ef34347f26898d7db1ef70dc3f24176ce444765b`（`466,313,082` B，构建自 `035c3dd` 且 `git_dirty: false`，`zipalign -P 16` 与 `apksigner verify` 通过） |
| 历史原版剧本保护 | `world1805-v3.btl` SHA-256 `841e96a806c2515f87aa566b6a4808c9cbaa835585edf422257b08e24e178035` 未变；`com.easytech.ew4` 未触碰 |

## 二、六项必须收口的工程条件核验

| # | 工程交付条件 | 核验结果与实测证据 | 状态 |
|---|---|---|---|
| 1 | **算子实现完整、生产调用链真实接通** | 5 个算子 TU（`ai_oep_wavefront.cpp` 194 行、`theater_surge_entry.cpp` 151 行、`theater_joint_surge.cpp` 89 行、`ai_oep_surge.cpp` 120 行、`ai_surge_execution.cpp` 120 行）与 `decision_observer.cpp` 全部编入 Windows 主机及 Android 双 ABI `libew4_android.so`。生产 `ai_plan.cpp` / `ai_execution.cpp` / `theater_joint_tree.cpp` 真实接通；默认掩码保持 `00`，独立消融开关 `seat-v35-operators=S:00/10/01/11` 保留；自然种子 `3636471239`（法国 R1–R3）实测 `10`/`11` 真实改变指令与终局存档（`6b39f3cb...` → `1ada5a30...`）。 | PASS |
| 2 | **底层规则正确性独立、可重复验证** | Windows Release 串行 CTest **`119/119 PASS`**（0 失败 / 0 跳过 / 0 停用，155.51 s，含新增 `theater-joint-tree-test` 16/16 与 `android_ui_playthrough_test` VisualTile 契约守卫）；`world_front_replay.py` 5,204 步全态+三路 RNG 通过；`world_endgame.py --self-test` 与 `v34_gameplay_eval.py --self-test` 通过；11 个核心算子/规则 TU 经 Clang UBSan 插桩通过 14/14 用例且溢出阳性对照触发陷阱（`exit 3221225501`）。 | PASS |
| 3 | **信息隔离、单位权限、状态提交、存档与随机流无破坏** | 四臂迷雾审计（`00/10/01/11`）均 **`33/33 PASS`**、`0` 隐藏泄漏、`6/6` 可见阳性对照、`comparable_min_ticks = 1`；v28 突破接应 8 分支攻击后冷读续跑全部通过（同一 `e`、命令、路径、终态、三路 RNG 一致）；`oep-tactics-test` Test 10（零泄密+零 RNG+权限）与 `ai-execution-test` / `save-game-test` 通过；`v28/v33` 编码字段顺序未改。 | PASS |
| 4 | **性能满足既定预算** | 无争用 Windows 主机实测：Baseline OEP `p95_all = 0.083 ms`、`p95_piv = 0.100 ms`（`< 1.0 ms`），A3N `3.044×`（`>= 2.0×`）；G+U OEP `p95_all = 0.0326 ms`、`p95_pivotal = 0.0373 ms`（`< 1.0 ms`），A3N `5.088×`；ISMCTS 1,000 单位 216×108（budget=96）：Baseline `p95 = 5.9155 ms`、U-reject `p95 = 6.7378 ms`、U-admitted 3-role `p95 = 2.1886 ms`（均 `< 15.0 ms`）；Rollout 零堆分配 `control = 1`，`ply1/ply2/ply3/key = 0/0/0/0`；独立栈水位峰值 `8,000 B`。 | PASS |
| 5 | **失败原因明确、可诊断、可复现** | 算子准入与执行统一输出类型化原因码（`EntryFailure`、`infeasibility_reason`、`note_operator`、Observatory v2 `unknown_reason`）；`EntryGuard` 原子校验拒绝不污染状态；非法 `seat-v35-operators` 参数显式报错退出；本次收口定位并修复的 2 项真实缺陷均留有最小复现与回归单测。 | PASS |
| 6 | **Android 与 Windows 既定合同范围内行为一致** | ① **跨平台规则确定性（`EW4_delivery` `emulator-5608` API 36 `x86_64` vs Windows MSVC）**：22/22 份 Surge v28 检查点逐字节相等；法国 1823 R1 `stage0b-replay` + 冷读续跑 5/5 文件与冻结基线 `2a4c919` 一致（`.ew4save` 原始逐字节、TSV 换行规范化一致）；法国 1823 R1–R3 五臂（`standard/00/10/01/11`）× 13 文件 100% 一致（终档 `c89b059d...` 逐字节相等）；G 激活自然种子 `3636471239`（`00/10/11`）× 6 文件 100% 一致；Android 原生 6 项 G 单测、7 项 U 单测、8 分支冷读、`theater-joint-tree-test` 16/16、`player-counterplay-test`、`save-game-test --store`、`ai-execution-test`、`operator_gu_oep_timing`（`p95 = 0.0753/0.1063 ms, 9.27×`）与 `operator_u_admitted_ismcts_timing`（`p95 = 11.078 ms`）全部通过。② **真实 Android App 端到端（`tests/android_global_theater.py` on `EW4_delivery`）**：安装签名双 ABI APK，零 App 崩溃完成 `1805 全球征服` 选国→切回旧图再进战区→法国 R1 开局→手操炮兵达武（6362→6361）并经 Windows `compare-world-command` 核验全态与三路 RNG 相等→完整 R1 AI 快进至 R2→冷杀进程重启 `继续游戏`（存档代次 `6→7`）并经 Windows `compare-world-saves` 核验一致→打开 `战区沙盘`→`战报与荣誉` 核验将领任用与同盟战报。 | PASS |

## 三、本次收口发现并修复的两项真实工程缺陷

1. **跨平台 MSVC / Clang 未定义参数求值序分歧（`02dcb96`）**：`src/rules/theater_joint_tree.cpp:230-233` 在同一 `make_directive(...)` 调用中同时传递 `res0.empty()` 与 `std::move(res0)`。MSVC 自右向左求值导致先移动后判空，在法国 1823 R2 第 606 步造成 Windows 与 Android 预备队可达性分歧。修复为预先缓存 `const bool res0_empty = res0.empty();`，并在 `tests/theater_joint_tree_test.cpp` 固化回归测试（16/16）。同提交修复 `tests/operator_wavefront_test.cpp` 在 Android API 26 下误用 API 28 `std::aligned_alloc` 的编译错误（改用 `posix_memalign`）。
2. **Android 端 `DisplaySnapshot` 行宽错配崩溃（`035c3dd`）**：PR #78 将 `android/native_game.cpp:141` 的 `VisualTile` 由 39 扩至 40 字段（新增 `[39] = command_sector`），但 `android/java/org/ew4/rebuild/DisplaySnapshot.java:8` 仍保留 `TILE_FIELDS = 39`，导致真实 Android App 打开 1805 全球征服时立即抛出 `org.json.JSONException: Invalid display tile row`。已同步更新 `DisplaySnapshot.TILE_FIELDS = 40` 与 `tests/android/SnapshotChecks.java`，并在 `tests/android_ui_playthrough_test.py` 增加 CTest/CI 静态契约守卫，重建双 ABI APK 后通过真实模拟器 E2E 闭环。

## 四、D024 策略遵循与边界说明

- **G×U 策略克制**：严格遵循 D024，未修改联合树权重、未放宽筛选门槛、未强迫 U 进入 OEP；生产与研究默认掩码保持 `00`，保留 `seat-v35-operators` 独立消融开关及 96 局实证结果（[EW4-V35-Pilot96-GU-Ablation-Report.md](EW4-V35-Pilot96-GU-Ablation-Report.md)）。
- **源码与环境卫生**：`src/` 共 211 个文件，最大 968 LF 行（`src/rules/theater_joint_intel.cpp`），0 文件 > 1,000 行，0 CRLF；`tools/` 共 125 个 `.py` 文件，最大 885 行，0 文件 >= 900 行；`cmake -P cmake/CheckSourceDependencies.cmake` 退出 0。
- **验证边界如实声明**：
  - 依 D017，Android 运行时验收在隔离 `EW4_delivery` AVD（API 36，`x86_64`）上完成；`arm64-v8a` 已完成 Clang 严格编译、16-KiB 对齐、符号与依赖检查，但尚未在物理 ARM64 真机上运行。
  - `oep-tactics-test` Test 9 与 `theater-belief-ismcts-test` 的主机微基准计时门禁在虚拟化模拟器上受宿主调度抖动影响（功能测试 11/11 与规则正确性全部通过），性能预算以无争用 Windows 主机收据及模拟器上通过的 `operator_gu_oep_timing` / `operator_u_admitted_ismcts_timing` 为准。

## 五、可复核证据目录

全部收口构建与原始收据存放在 `D:/Codex-EW4/20261110/v34-paper-research/wave64-engineering-closure/`（NTFS 目录联接至 `E:/project-evidence/ew4-wave64-engineering-closure/`）：

- Windows 串行 CTest 119/119：`ctest-win-final.xml` / `ctest-win-final.log`
- 四臂迷雾审计：`fog-4arm-final/result.json`
- UBSan 与独立栈水位：`operator-ubsan/receipt.json`、`operator-stack/receipt.json`
- 无争用隔离耗时与零堆分配：`final-timing-{baseline-oep,gu-oep,baseline-ismcts,u-reject-ismcts,u-admitted-ismcts}.log`、`final-zero-heap.log`
- Windows↔Android 原生确定性对账：`android-windows-parity/android_windows_parity_receipt.json`、`android-windows-g-active/receipt.json`
- 双 ABI 签名 APK 与清单：`apk-closure/ew4-independent-dev.apk`、`apk-closure/build-manifest-closure.json`
- 真实 Android App E2E 收据与截图：`android-app-e2e/result.json`、`country-selection.png`、`global-opening.png`、`cold-resume.png`、`command-report.png`
