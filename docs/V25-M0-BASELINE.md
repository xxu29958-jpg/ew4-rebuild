# 《1805》地图一体化与全动态战场系统 V2.5 — M0 工程与管线基线锁定文档

> **状态**：已锁死（Owner 审查与工程执行基准）  
> **基准分支**：`feature/v25-dynamic-battlefield`（基于 `main` `5581750`）  
> **实机基线环境**：`emulator-5608` (`EW4_delivery`, Android API 36 `x86_64`, `1080×1920`, `org.ew4.rebuild`)

---

## 1. 六角格坐标与视角/光照锁死参数

| 参数项 | 锁定基准 | 代码与资源依据 |
| :--- | :--- | :--- |
| 六角格世界像素步进 | `widthStep = 64px`（偶行 X 偏移 `-32px`），`rowStep = 54px` | `BattlefieldBackground.java`, `BattlefieldArt.java` (`worldX`/`worldY`) |
| 邻接 6 向顺序 (bit `0..5`) | `0=E (+32, -18→+18 edge)`, `1=SE`, `2=SW`, `3=W`, `4=NW`, `5=NE` | `BattlefieldBackground.neighbor(id, side, width)`, `DX`/`DY` |
| 统一斜俯角 | **38°** 固定斜俯角视角（全图实体偏差严格 **≤ ±5°**） | M0 审定锁定，对应地形山脉/建筑/兵模统一透视 |
| 主光源方向 | **西北 315°（左上）** 主光照射，向 **东南（右下）** 投射接触阴影 | M0 审定锁定 |
| 统一接触阴影 | 椭圆柔边阴影，东南偏移 `(+3.0px, +4.5px)`，透明度 **38%** (`alpha = 97/255`) | `UniversalDecals` 基准（30%–45% 合同区间中值） |
| 建筑与设施尺寸红线 | 主体包围盒 `≤ 48×40px`（`≤ 75%` 六角格 `64px` 内接圆），不遮挡邻格点击区 | Contract §2.2 / A02 |
| 植被避让半径 | 建筑中心 **28px** 避让遮罩（印刷冠层+动态散布树木/仙人掌零穿透） | `board_surface.py` + `BattlefieldBackground` L2 + `BattlefieldArt.terrain()` |
| 港口与海岸设施规范 | 对齐海岸法线向量 `[dx, dy, nx_milli, ny_milli]`，码头向海延伸 `≤ 19px`（`≤ 30%` 海格） | `structure-anchors.json` + Contract §2.2 |
| 战壕与工事规范 | 38° 地表贴合 + **6-bit 邻接位掩码** 自动拼接；沟槽与土堤/沙袋严格分属 L3/L5 | `TrenchRenderer` + `fortification_trench.json` |
| 兵模尺寸与接地规范 | 单兵/火炮/舰船有效高度 **29–38px**（占六角格直径 **45%–60%**），全兵种统一比例尺；逐个体带 SE 38% 接触阴影 | Contract §2.2 / A04 |

---

## 2. 严格 8 层渲染序 (`L1 -> L8`)

全图 `BattlefieldBackground` 与 `MainActivity.MapView.onDraw` 严格遵守以下 8 层：

1. **L1 地形底层**：基础地貌、海域、海岸线、国家疆域底色 (`PoliticalMap.wash`)。
2. **L2 地表修饰与压地层**：建筑地基压暗 (`foundation_darkening`)、道路/桥梁 (`drawCrossings`)、植被避让遮罩、地表散点、弹坑 (`crater`) 与焦土 (`scorched`) 贴花。
3. **L3 地表工事底层**：6 向连通的挖开战壕沟槽、平铺土堤、基础阵地。
4. **L4 建筑与设施主体层**：结构化底座 (`plinth`)、SE 38% 接触阴影、港口海岸码头 (`≤ 19px`)、3 档繁荣度外围建筑组件、城池/要塞/工坊主体（`≤ 48×40px`）。
5. **L5 凸起工事与战损叠加层**：战壕外侧沙袋/木桩/炮位掩体、建筑破损裂痕、残破废墟与动态烟尘/火焰贴花。
6. **L6 单位主体层**：按 **Y 轴（行号升序、列号升序）严格从上到下** 排序；绘制单兵/战马/炮架/舰船接地接触阴影、新军集结营帐贴花与 4 档动态编队兵模。
7. **L7 状态与信息标记层**：城池/港口感属国旗、占领印记、繁荣/耐久状态徽章、部队兵力/士气/将领头像标记、目标旗标、城名 (`WorldCityLabels`) 与国名 (`PoliticalMap.drawPlacedTitles`)。
8. **L8 交互反馈层**：六角格选中框、可移动/可攻击范围高亮 (`orders.drawReach`)、攻击准星、行军路线、战区命令叠加 (`theaterOverlay`)、战斗结算动画及交互按钮。

---

## 3. 防爆炸状态档位锁死

1. **城市繁荣度外观（锁死 3 档）**：
   - `0 = depressed`（萧条）：`prosperity ∈ [0, 29]`
   - `1 = standard`（常规）：`prosperity ∈ [30, 69]`（非首都初值 `50`，对应中性 `100%` 税收倍率）
   - `2 = thriving`（繁华）：`prosperity ∈ [70, 100]`（大城市/首都初值 `68` 或随发展升入繁华）
2. **建筑与工事耐久外观（锁死 3 档）**：
   - `2 = intact`（完好）：`durability ∈ [70, 100]`
   - `1 = damaged`（受损）：`durability ∈ [30, 69]`
   - `0 = ruined`（废墟）：`durability ∈ [0, 29]`（建筑停用；工事 `0` 清除或 `1..29` 残破）
3. **兵模兵力编队外观（锁死 4 档）**：
   - `full`（满编）：`75%–100%`
   - `light_loss`（轻损）：`50%–74%`
   - `heavy_loss`（重损）：`25%–49%`
   - `remnant`（残部）：`1%–24%`

---

## 4. C++ 权威规则与数值公式（M3–M4 启用边界：`dynamic_battlefield`）

- **模式隔离边界**：仅在 `assign_theater_commands`（1805 战区全球剧本 `world1805-theater.btl`）启用 `position.dynamic_battlefield = true`；经典战役与冻结测试 `world1805-v3.btl` (`world_front_replay.py`) 保持 `false` 零改动；独立存档版本号升级至 `current_game_format = 25`（保留 `v1–v24` 读取兼容）。
- **城市模拟公式 (`city_simulation`)**：
  - 税收倍率 = `prosperity_permille(prosperity) * durability_permille(durability) / 1000`；其中完好 `1000‰`、受损 `650‰`、废墟 `0‰`（停产且禁征兵/禁升级）。
  - 征兵消耗人力（步 `35`、骑 `45`、炮 `40`、舰 `50`，城市人口下限 `80`）并标记 `fresh_muster` 集结状态。
  - 修复费用：`money = 25 + level * 10`，`industry = 15 + level * 6`，每次恢复 `+35` 耐久（上限 `100`），严禁同步恢复人口与繁荣度。
  - 强制解耦铁律（A09）：驻军全灭不自动摧毁建筑；城市易主不重置耐久度或繁荣度（仅施加 `-8` 占领冲击与 `-3%` 人口外流）；繁荣下降不导致物理废墟；修复建筑不直接回满人口/繁荣度。
- **战壕与工事机制 (`fortification_mechanics`)**：
  - 完好战壕 (`70–100`)：远程/炮兵减伤 **-25%**，近战减伤 **-12%**，城防等效防御加成 **+4**，敌方进入机动阻滞 **+3 行动点**，外部强攻减益 **-10%**。
  - 受损战壕 (`30–69`)：减伤减半（`-12% / -6%`，防御 `+2`，阻滞 `+1`）；残破战壕 (`1–29`)：加成失效 (`0%`)。
  - **连贯防线判定**：6 向邻接中存在 **≥ 2 条** 友方完好/受损战壕连通时，豁免 `has_opposed_enemies` 侧翼包抄惩罚并额外获得 **-5% 防御减伤**。
  - **破坏规则**：启用 `dynamic_battlefield` 时取消旧版 34% 随机秒拆，改由炮火 (`-35` 耐久)、工兵/爆破步兵 (`-40` 耐久)、常规强攻 (`-12` 耐久) 权威扣减并同步切换 L3/L5 残破表现与弹坑贴花。

---

## 5. 32 参战国与 7 大文化圈（M2 数据化驱动映射）

32 国来自 `assets/theater/opening.json`（ID `0..31`）：
`fra`, `gbr`, `aus`, `spa`, `rus`, `ned`, `pru`, `tur`, `usa`, `por`, `swe`, `chi`, `mhr`, `koi`, `bav`, `den`, `nap`, `che`, `per`, `mar`, `jap`, `kor`, `sia`, `sax`, `pie`, `egy`, `alg`, `sik`, `vnm`, `pap`, `bur`, `hai`。

统一归属 7 大文化圈建筑风格：
1. `western_europe` (`fra`, `gbr`, `ned`, `usa`, `hai`)
2. `central_europe` (`aus`, `pru`, `bav`, `che`, `sax`)
3. `eastern_europe` (`rus`)
4. `mediterranean_ottoman` (`spa`, `por`, `koi`, `nap`, `pie`, `pap`, `tur`, `per`, `mar`, `egy`, `alg`)
5. `nordic` (`swe`, `den`)
6. `east_asia` (`chi`, `jap`, `kor`, `vnm`)
7. `south_southeast_asia` (`mhr`, `sik`, `sia`, `bur`)

---

## 6. M0 实机性能与视觉诊断基线

### 实机采集指标（`m0-france-opening` on `emulator-5608`）

| 指标类别 | M0 基线实测值 | 数据来源文件 |
| :--- | :--- | :--- |
| 宿主 C++ 测试基线 | **92 / 92 通过** (`CheckSourceDependencies.cmake` 通过) | `host` CTest |
| `dumpsys gfxinfo` 帧耗时 | 42 frames，50th: `300ms`，90th: `800ms` (Skia OpenGL / SwiftShader) | `m0-gfxinfo.txt` |
| GPU Texture 内存 | **82.01 MB** (17 entries), Total GPU `84.69 MB`, RenderNode `71.39 kB` | `m0-gfxinfo.txt` |
| `dumpsys meminfo` 进程内存 | **TOTAL PSS: 306,268 KB** (Native `184,420 KB`, Java `64,712 KB`, Bitmap `62 / 153,179 KB`) | `m0-meminfo.txt` |
| `EW4Perf` 背景重建耗时 | `bg_rebuild ms=1239` (visible `273`)；`bg_rebuild ms=804` (visible `266`) | `m0-ew4perf.txt` |

### M0 四大代表场景视觉缺陷清单（已通过 `m0-vienna.png` / `m0-cadiz.png` / `m0-moscow.png` / `m0-innsbruck.png` 实拍确认）

1. **8 层渲染错序**：`MapView.onDraw` 中 `orders.drawReach` 与 `PoliticalMap.drawPlacedTitles` 落在单位/标注之前，国名与范围框被单位和 UI 元素压盖。
2. **城池底座/植被穿透/超限**：`维也纳`、`布尔诺`、`莫斯科`、`下诺夫哥罗德` 等建筑周围树冠/散布树木与屋顶相交，缺少统一岩石底座、底缘压暗与 SE 38% 接触阴影，大城主体宽度超 `48px`。
3. **港口岸线法线与战壕拼接缺失**：`加的斯` 码头未校验海岸法线方向与海格 30% 上限；旧版 `installation == 2` 仅单格贴片，缺乏 6 向连通沟槽与 L3/L5 分离结构。
4. **兵模缺阴影与编队/国家硬编码**：`因斯布鲁克`、`塞维利亚`、`加的斯` 周边步/炮/舰缺少 SE 接触阴影，战损与满编队列无 4 档编制区分；国家色彩/军服/城池风味分散在多个 Java `switch` 硬编码中。
