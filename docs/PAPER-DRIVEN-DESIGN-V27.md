# 《1805》基于游戏学术论文的全栈架构设计与工程拆解 (V2.7)

> 本文档系统拆解 **游戏算法 (AI)**、**地图制图学 (Cartography)**、**非真实感兵模渲染 (NPR Miniatures)**、**生态化策略 UI/UX** 与 **前端程序化动效/帧率治理** 五大领域的经典学术论文，并将其数学模型与工程约束精确映射到 `ew4-rebuild` 的 C++20 规则内核与 Android Java 8 渲染层。

---

## 一、核心原则：论文机理 → 可量化工程指标

| 领域 | 核心学术文献 | 提取的核心机制 | 工程落点文件与符号 |
| :--- | :--- | :--- | :--- |
| **游戏算法** | **Churchill & Buro (2013)** *Portfolio Greedy Search* (IEEE CIG); **Justesen et al. (2017)** *Multi-Action Adversarial Games* (IEEE TCIAIG); **Forbus et al. (2002)** *Qualitative Spatial Reasoning* (IEEE IS); **Lanchester (1916)** Square Law | 1) 战术角色组合贪心开火序规划 (`SiegeBreach` / `EnvelopPin` / `FireSupport` / `CavalryOverrun`)<br>2) 定性空间推理 (**QSR**) 隘口/桥头堡价值与火炮掩护纵深 (`chokepoint_value`, `artillery_screen_value`)<br>3) 破防阈值预判 `breaches_tier` + 战场热点 `compute_tactical_hotspots` | `src/rules/ai_influence.hpp`, `src/rules/ai_influence.cpp`, `src/rules/ai_combat_forecast.cpp`, `src/rules/ai_engagement.cpp`, `android/native_game.cpp` |
| **地图制图** | **Christensen, Marks & Shieber (1995)** *Point-Feature Label Placement* (ACM TOG 14(3)); **Imhof (1982)** *Cartographic Relief Presentation*; **Jenny et al. (2011/2021)** *Cushion Vignette & Semantic Zoom* | 1) 8 方位 (`S, NE, NW, SE, SW, N, E, W`) 能量最小化城市注记布局 + 双轮局部坐标下降消解拥挤<br>2) 双环领土内部中心性 (`2-ring interior centrality`) 国名重心锚定<br>3) 参谋部形势沙盘海岸线掩膜控制区染色、共边平滑交战前线、弧形锯齿防线与宽幅合围进攻轴 | `android/java/org/ew4/rebuild/WorldCityLabels.java`, `android/java/org/ew4/rebuild/PoliticalMap.java`, `android/java/org/ew4/rebuild/BattleAtlas.java` |
| **兵模表现** | **Mitchell, Francke & Eng (2007)** *Illustrative Rendering in TF2* (SIGGRAPH/NPAR); **Gooch et al. (1998)** *Technical Illustration Lighting*; **Luft, Colditz & Deussen (2006)** *Unsharp Masking the Depth Buffer* (SIGGRAPH) | 1) 切图缓存期零运行开销烘焙 **NW 315° 暖阳轮廓光 (`#FFF4D2`)** 与 SE 冷褐背光分离<br>2) 严格 `1～4` 编固定兵模人数、四段刻度血条与编制金点、驻城前坪 `0.72f` 不挡城布局 | `android/java/org/ew4/rebuild/BattlefieldArt.java`, `android/java/org/ew4/rebuild/CampaignForces.java`, `android/java/org/ew4/rebuild/CampaignInfantry.java`, `android/java/org/ew4/rebuild/UnitInsignia.java` |
| **UI / UX** | **Vicente & Rasmussen (1992)** *Ecological Interface Design* (IEEE T-SMC); **Ayres & Sweller (2005)** *Split-Attention Effect*; **Desurvire & Wiberg (2009)** *PLAY Heuristics* | 1) 地图常驻极简纯伤害浮标 (`-27`) + 长按呼出紧凑「交战详情」战术卡分离<br>2) 3D 斜俯视受击方位实时偏转沙袋胸墙/棱堡火炮垛口（前后半环深度遮挡拆分）<br>3) 顶部军语战区横幅规范化（`第 1 回合 · 法国 · 中欧战区`） | `android/java/org/ew4/rebuild/TrenchRenderer.java`, `android/java/org/ew4/rebuild/FieldOrders.java`, `android/java/org/ew4/rebuild/GameDialog.java`, `android/java/org/ew4/rebuild/BattleHud.java` |
| **前端动效** | **Chang & Ungar (1993)** *Animation: From Cartoons to the UI* (ACM UIST); **Swink (2008)** *Game Feel* | 1) 行军轨迹缓入缓出 (`Slow-in / Slow-out` 三次平滑混合) 与受击沙袋 `380ms` 平滑转向<br>2) 开火 `0–65ms` 炮口炽焰 (`Muzzle Bloom`) 与命中 `0–130ms` 衰减微震 (`<= 2.4px` 冲击反馈)<br>3) 按键物理按压微沉 (`0.8px`) 与 `onDraw` 零堆分配清理 | `android/java/org/ew4/rebuild/FieldMotion.java`, `android/java/org/ew4/rebuild/FieldChrome.java`, `android/java/org/ew4/rebuild/BattlePresentation.java`, `android/java/org/ew4/rebuild/MainActivity.java` |

---

## 二、五大模块核心公式与工程契约

### 1. 游戏算法：PGS + QSR + Lanchester (`dynamic_battlefield` 与野战工事门控)
- **确定性边界与工事交战门控**：所有预测与搜索严格使用独立 6 样本 `forecast_draws` 与局部只读 `CombatSnapshot`，绝不污染实战 `BattleRandom`、`PlatformRandom` 与 `StrategyRandom`；经典战役与历史脚本 AI（非 `dynamic_battlefield`）保持零回归偏差。在 `ai_engagement.cpp` 与 `ai_combat_forecast.cpp` 中，新增 QSR / 夹击 / PGS 角色推迟加权严格门控于野战工事交战（目标或落点具备 `installation` 战壕/木栅/炮位），从而同时确保多瑙河 R1–R4 开局与未筑垒城池（乌尔姆、因斯布鲁克）脚本轨迹一比特不变；而只读态势遥测（`compute_tactical_forecast`、`compute_tactical_hotspots`）在全图动态战场全量生效。
- **局部兰彻斯特火力比**：在攻击者半径 `2` 格与目标半径 `2` 格邻域内累计双方有效战斗力 $P_i = \max\left(1,\; \lfloor \text{strength}_i \cdot (\text{maximum\_attack}_i + 12) / 32 \rfloor\right)$，输出：
  $$\text{lanchester\_pct} = \text{clamp}\left(\text{round}\left(100 \cdot \frac{\sum F}{\max(1, \sum H)} \cdot \sqrt{\frac{\sum F}{\max(1, \sum H)}}\right),\; 25,\; 300\right)$$
  同时预测本次攻击是否跨过 `70%`（完好→受损）或 `30%`（受损→废墟）城防/工事耐久档位门限（`breaches_tier`）。
- **定性空间推理 (QSR)**：
  - `chokepoint_value(pos, defs, tile)`：检查 3 组对向邻边对 $(d, d+3)$ 是否存在水系/高通行代价（`movement_cost >= 4` 或禁用地形）构成双侧钳制且垂直方向畅通，量化隘口与桥头堡控制价值（`0..14`）。
  - `artillery_screen_value(pos, defs, country, landing, category)`：炮兵身前/相邻有友军步骑或完好战壕掩护时奖励 `+8`，孤立贴脸敌方近战且无掩护时惩罚 `-12`。
- **组合贪心开火序 (`better_opening_shot` PGS 扩展)**：在强点/城池交战下评估己方可用支援单位，优先由重炮/工兵击穿耐久门限（`+14`），或在己方骑兵残血收割连击收益最高时（`+10`）让支援单位先行压低敌军血线以触发骑兵满额歼灭再动。

### 2. 地图制图：8 方位能量最小化 PFLP + 双环质心
- **城市注记能量函数**（`WorldCityLabels.java`）：对每个城市评估 8 个标准象限候选位 $k \in [0..7]$：
  $$E(c, k) = 1.8 \cdot \text{pref}(k) + 250 \cdot \text{overlapLabels} + 160 \cdot \text{overlapUnits} + 65 \cdot \text{nearRepulsion}$$
  先按等级降序初始化，再执行 **2 轮局部坐标下降（Local Coordinate Descent）**，逐个重新松弛每个非首都标签与次级首都标签以消除邻近城市（维也纳—普雷斯堡—布尔诺、莱茵诸城）相互挤占。
- **国名重心**（`PoliticalMap.java`）：沿六角邻域两环统计同国有效陆地格比重与障碍避让，避开狭窄国境飞地与水域。

### 3. NPR 兵模：Mitchell/Gooch 轮廓光与纵深明度阶梯
- **切图期烘焙 NW 315° 轮廓光**（`BattlefieldArt.java`）：在 `figureCutout` 首次缓存裁剪时，遍历透明通道内部边缘像素（左上方邻域像素透明但当前像素不透明），按温和比率混合 `#FFF4D2` 暖金边缘高光；零额外 `Canvas.drawBitmap` 调用与显存倍率膨胀。
- **纵深分层着色与微律动**（`CampaignForces.java` / `CampaignInfantry.java`）：前排使用暖调主光画笔 (`0xfffaf4e6`)，后排使用微冷环境光画笔 (`0xffebe8df`)，呈现鲜明队列前后景层次。

### 4. 生态化策略 UI/UX 与前端物理动效
- **态势生态信息直接感知**：`TheaterOverlay` 直接渲染 C++ 返回的 `advisorBrief.hotspots`（前线高张力接触光晕 + QSR `隘口` 标识）及城池微条 `30%/70%` 耐久门限刻痕。
- **炮口炽焰与阻尼微震**：`FieldMotion.Shot` 在 `0–65ms` 绘制双层火光，`130ms` 阻尼震动在空闲态严格归 `0`，兼顾桌面桌游推演打击感与长时读图稳定性。

---

## 三、V3.0 五大核心底座深度重构

1. **核心算法机制层（`src/rules/` + `native_game.cpp`）**
   - **动态补给-耐久联动 (`field_supply.cpp`)**：废墟城池（`durability < 30`）产能归零并失去盟军港口接力能力；受损城池（`30..69`）补给输出按 `65%` 折减；繁荣枢纽（`durability >= 70, prosperity >= 75, level >= 3`）获得 `+1` 补给容量；敌方完好有效工事对陆路补给施加 `+2` 阻塞代价。
   - **动态外交感知生产与 QSR 工事选址 (`ai_production_plan.cpp`, `ai_influence.cpp`)**：通过 `uses_theater_diplomacy` 动态判定盟敌，禁止升级低耐久损毁设施（`durability < 50`）；战区野战筑垒显式纳入 `near_artillery`、`near_cavalry` 与 `chokepoint_value`。
   - **联合作战树与联合火力求解 (`theater_joint_tree.cpp`, `ai_combat_forecast.cpp`)**：`AbstractSectorState` 加入 `key_city_defense_permille`（`0 / 650 / 1000` 随城防耐久折减）；联合火力评估引入孤立回合 `turns_isolated`、`strongpoint_or_isolated` 夹击、`durability < 65` 破城门限加权，并经 `tile[38]` 将孤立回合透传至前端指示器。
2. **核心地图与战棋渲染层级治理（`BattlefieldBackground.java`, `MainActivity.java`, `FieldOrders.java`, `WorldCityLabels.java`）**
   - **零堆分配国界晕渲**：`BattlefieldBackground` 复用每色单例规范渐变与 `Matrix.setPolyToPoly` 映射矩阵，消除热路径 `LinearGradient` 分配。
   - **战棋层级先后修正**：将移动可达高亮（`orders.drawReach`）与选中六角格描边（`selected`）严格下沉至 Layer 6 兵模与将领头像之下，避免网格高亮线切割将领肖像与部队；保持平滑干净的原版地貌底图与树木簇，不绘制多余路网干扰六角格战术判读。
   - **城市注记几何居中与避让 (`WorldCityLabels.java`)**：扩展兵模与将领占用矩形盒（`0.78r` 横向、`[-1.02r, +0.68r]` 纵向）以彻底避让单位胶囊与肖像，并按 `Paint.FontMetrics` 精确计算垂直中线使城市铭牌严格居中，配合零堆分配静态 `RectF` 池复用。
3. **统一兵模脚底胶囊铭牌（`UnitInsignia.java`, `BattlefieldArt.java`, `FieldIllustrations.java`）**
   - 将原三块割裂贴片合并为单一居中黑曜石黄铜体育场胶囊（左端内联国旗与阵营圆徽，右端 `sans-serif` 等宽数字 `tnum` 兵力数值及底部血量细条，右上角统一承载可行动/断粮孤立指示点），紧凑缩小将领肖像框并清晰悬停于六角选框之上。
4. **原生连续矢量排版与全矢量雕刻 UI（`FieldTypography.java`, `ImperialUiKit.java`, `BattlePurchaseMenu.java`, `BattleInspection.java`, `BattleHud.java`, `BattleAtlas.java`, `OptionsMenu.java`）**
   - **HarfBuzz/Minikin 连续排版 (`FieldTypography.java`)**：以 `TextPaint` + `StaticLayout` 原生连续绘制与换行彻底替代 2014 位图字体逐字坐标离散排布，统一中文无衬线字重层级（`Regular / Medium / Bold`）与等宽数字，消除字符间距散裂。
   - **全矢量雕刻 UI 套件 (`ImperialUiKit.java`)**：以高清矢量框体、渐变按钮（深蓝/翡翠/朱红黄铜倒角）、滑块、复选框与六维属性图标替换模糊深色 `infomarker_board.png`，重构招募对比进度条、部队信息 2x3 战技矩阵与固定宽度左侧 HUD + 底部悬浮黑曜石黄铜坞站。
5. **前端 60fps 帧调度与惯性相机（`MainActivity.java`）**
   - **`MapView` 帧调度重构**：拖拽、缩放、动画与 `OverScroller` 惯性滑行期间采用 `postInvalidateOnAnimation()`（60fps VSync 同步）与 `DecelerateInterpolator(2.0f)`，静止后回落 `90ms` 低功耗刷新，聚焦单位自动上避底部指挥坞安全区。
