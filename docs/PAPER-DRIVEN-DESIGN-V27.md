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

---

## 四、V3.3 游戏 AI 顶会算法全栈精炼与全球长对局均衡（2026-11-25）

为弥补复杂多战区长对局（全球五大洲 32 国、`32,400` 格、`120` 回合）中的跨海死锁、火力溢出、战区囤金饥荒、无市场内陆马尔萨斯断粮及均势外交停滞，V3.3 引入 **IEEE CoG/CIG、AAAI AIIDE、IEEE ToG/TCIAIG、ICAPS、ACM TOG** 等游戏 AI 与计算制图顶会机理，完成从微观战术到全球战略的全算法闭环：

| 层级 | 顶会与经典文献依据 | 解决的原算法缺陷 | 核心数学模型与落点文件 |
| :--- | :--- | :--- | :--- |
| **微观战术协同 (Tactical PGS / WTA / QSR)** | **Churchill & Buro (2013)** *Portfolio Greedy Search* (IEEE CIG); **Justesen et al. (2017)** *Script- and Cluster-Based UCT for Multi-Action Games* (IEEE TCIAIG); **Hosein & Athans (1990)** *Weapon-Target Assignment (WTA)*; **Forbus et al. (2002)** *Qualitative Spatial Reasoning* | 1) 远程火炮/战舰提前击空可占领城池，或近战未占城先被误调度；<br>2) 重炮对 `<22 HP` 残敌过度倾泻火力；<br>3) 野战炮屏护负向截断、东西环绕边界 (`wrap_east_west`) 漏检与失守重镇空防 | 1) **PGS `Ranged-Clear -> Melee-Occupy` 攻城序列**：己方机动近战可同回合入城时，远程先行清城奖励 `+32`、近战让位先手 `+18`，骑兵连击歼灭留尾收割 `+12` (`ai_combat_forecast.cpp`)；<br>2) **WTA 溢出惩罚**：重炮攻击无工事残血步骑 (`HP <= 22`) 且存在更高价值目标时扣 `-12`；补入第二远程交叉火力 `second_ranged / 3`、对向六角钳形合围 (`+5`) 与 `70%` 城防破档 (`+12`)；<br>3) **环面 QSR 与要冲守备**：`ai_engagement.cpp` / `ai_influence.cpp` 全面打通 `wrap_east_west` 太平洋接缝，正向保留开阔地 `artillery_screen_value`；`ai_garrison.cpp` 限定仅对敌军可踏入且兵力承压的重镇 (`level >= 3`) 或海港 (`type == 3`) 锁定现有非炮兵守军，避免空村劫持野战主力 |
| **战役联合作战树与跨海两栖 (Operational Joint-Tree & Amphibious)** | **Ontañón et al. (2013/2017)** *Combinatorial Multi-Armed Bandits / Hierarchical Adversarial Search* (IEEE TCIAIG / AIIDE); **Botea, Müller & Schaeffer (2004)** *HPA\* Topological Abstraction* (J. Game Dev.); **Lanchester (1916)** *Square Law* | 1) 陆军被分配隔海不可达目标（如法军锁死跨海峡伦敦 20 回合）；<br>2) 跨海预备队多回合航渡估算失真；<br>3) 殖民地/第三战区 (`i >= 2`) 在兵力占优时被动龟缩 `defend`；<br>4) 两栖远征缺乏登陆滩头扩展与玩家战区主权保护 | 1) **$O(\|V\|)$ 陆域连通分量预计算 (`land_comp`)**：`theater_joint_tree.cpp` 与 `ai_front.cpp` (`plan_player_sector_front`) 预先标记全图干陆连通域，根除陆军跨海伪目标并使 1,273 单位联合树延迟保持 `p50 = 4.14 ms`；<br>2) **多段登船海运 BFS (`ReachabilityCache::route`)** 与海军敌舰封锁代价 (`field_supply.cpp` `+3`)；<br>3) **兰彻斯特平方律抽象推演**：`simulate_friendly_action` 按局部平方律比例缩放推进战果，殖民地支线战区 (`local_initiative_or_hold`) 在 `COFM >= 1.2` 时自主出击；<br>4) **跨洋两栖投送 (`ai_coastal.cpp`)**：登陆目标扩展至沿海 `type 0..2` 聚落，严守 `protect_human_sector` 主权边界与 `min_approach = 10` 海上接敌走廊 |
| **全球长局财政、后勤与马尔萨斯均衡 (Global Macro-Logistics)** | **Gintis (2009)** *Game Theory Evolving*; **resource-constrained Markov Decision Process (CMDP)** | 1) 远离前线的殖民地/后方战区无限囤积预算（清朝囤金 `9,934` 而前线与粮市断流）；<br>2) 有粮市帝国余粮耗尽才滞后买粮导致饥荒掉血；<br>3) 无市场内陆国（锡克、波斯、巴伐利亚）超载扩军跌入 `food = 0` 死循环 | 1) **AI 战区闲置资金回收与粮市定向注资 (`country_turn.cpp`)**：非开局回合将 AI 战区超额留存 (`money > 380`, `industry > 170`) 回笼国家总库；当预计余粮低于 `2x~3x` 军饷消耗时，优先向含市场 (`facility == 1`) 战区拨付至多 `180` 金币用于购粮；<br>2) **军粮安全缓冲与马尔萨斯承载上限 (`ai_front.cpp`, `ai_production_plan.cpp`)**：富裕国 (`money >= 600`) 提前维持 `3x` 军粮缓冲；对 `food_inc > 0` 且无市场、无可升级农田的内陆国家实施 `upkeep + u_cons <= food_inc + slack` 硬约束，根除 120 回合长局断粮崩盘 |
| **均势外交与反霸权同盟 (Balance-of-Power Diplomacy)** | **Walt (1987)** *Origins of Alliances*; **Morgenthau** *Balance of Power* | 1) 外交补贴到期/续期早退 (`return;`) 阻断宣战、停火、结盟与终局统一状态机；<br>2) 全球超级霸主坐大时缺乏体系性制衡 | 1) 移除 `theater_diplomacy.cpp` 中 `skip_new_aid` 早退分支，确保财政援助与外交状态转移正交解耦；<br>2) **反霸权均势对齐**：当任一敌对强权控制全球 `>= 40%` 城池时，受威胁国家间自动获得联盟对齐修正并压制内耗，驱动长局动态多极博弈 |
| **8 方位 PFLP 注记 2-Opt 与海陆地名语义化 (Cartography & Motion)** | **Christensen, Marks & Shieber (1995)** *ACM TOG*; **Chang & Ungar (1993)** *ACM UIST* | 1) 城市铭牌缺少正东/正西候选位且双城互锁局部极小；<br>2) 战报出现无名海格/野格编号；<br>3) 陆军多格折线行军折角生硬 | 1) `WorldCityLabels.java` 补齐严格 8 方位 (`S, SE, SW, N, NE, NW, E, W`) 与 Pass 3 成对 `2-opt` 联合逃逸；<br>2) `BattleAtlas.java` 新增 `resolveTargetAreaName` 映射 `<最近名城>近海/外海/近郊`；<br>3) `battle_motion.cpp` 对干陆多格行军 (`hull < 0`) 引入凸六角格安全二次贝塞尔圆角 (`bend = 0.18f`, `roll = 0.f`) |

---

## 五、V3.3 Iteration 5–7：顶会同行评审五维深度攻坚与无混杂因果验证（2026-11-26）

针对顶会级同行评审提出的五项核心方法论质询——① 联合树评分本身是否真实预测多回合引擎战果且 Ply-2/3 非空洞、② 炮步协同是否在同价/同经济/同对手条件下具独立因果贡献、③ 奥地利与列强长局是有效反攻重组还是被动拖延灭亡、④ 四层决策是否满足单信念状态有限视野零泄漏、⑤ 历史骰子保底是否经受长期动态评分与联合树筛选存活——在 `feature/v33-game-ai-topconf-excellence` 完成三轮迭代（Iter 5–7）与全链路实证：

| 评审维度 | 核心学术机理与算法落点 | 关键工程修复与符号 | 无混杂量化实证（`r7-research/`） |
| :--- | :--- | :--- | :--- |
| **1. 联合树估值保真度与海陆分域 3-Ply 极小极大** | **Stanescu, Barriga & Buro (2015)** *Hierarchical Adversarial Search* (AAAI AIIDE); **Cazenave (2015)** *SHOT*; **Danihelka et al. (2022)** *Gumbel Planning / Sequential Halving* (ICLR); **CALL 20-06** Action-Reaction-Counteraction | 1) `theater_joint_tree.cpp`：`SectorActor` 保留每战区最多 `4` 陆 + `2` 海可见敌军与未投入预备队，修复沿海高血量战列舰致盲内陆 Ply-2 反应与 `land_enemy_strength` 海陆兵力分离；<br>2) 修复 `deepen_candidate_adversarial` 中 `worst_final_eval` 初值漏洞（`post_action_eval -> INT_MAX`）并约束 `counter_mitigation_bonus <= adversary_penalty`，恢复真极小极大 `counter_reinforce`；<br>3) 修复 `COA 5` 刷新已占目标时丢空预备队缺陷，并以 `is_target_known_non_hostile` 保证零迷雾泄漏；<br>4) `playthrough.cpp:joint-rollout-eval` 固定初态交战集合 $E_0$ 隔离第三方外交噪声 | **19 状态 5 回合真实引擎展开**：总收益 `calibrated (-189.74) > ply1 (-197.74) > legacy (-199.16)`，纯己方军事收益 `calibrated (+20.42) > legacy (+13.42) > ply1 (+7.68)`（较 Ply-1 提升 `+166%`），奥地利 `R21_04_c02` 达 0 遗憾最优（$\rho = +0.6108$）、`R21_00_c02` 达 $\rho = +0.8909$。<br>**47 状态 / 303 COA 活性与 SH 曲线**：`'uncontested'` 由 `69.6%` 降至 `48.51%`，对抗分差态翻倍（`9 -> 18/47`），Ply-2/3 翻转率升 `4.0×`（`2.13% -> 8.51%`），`counter_reinforce` 从 `0` 激活至 `13`，4 类 Ply-3 反制全活（`39` 次）；`96` 节点默认预算达 `97.87%` 一致率（遗憾 `0.19`） |
| **2. 同价同对手非对称兵种协同消融** | **Churchill & Buro (2013)** *PGS*; **Jaffe et al. (2012)** *Evaluating Move Choice*; 单体控制变量设计 (*Ceteris Paribus Asymmetric Ablation*) | 在 `combat_inputs.hpp` 新增 `AiResearchAblation::only_country` 与按国过滤谓词（`breach_disabled(c)` / `combined_disabled(c)` / `joint_tree_disabled(c)` / `legacy_eval(c)`），并在 `tools/duel_record.hpp` 增加 `seat-ablate-*=<seat>`，仅消融被测国而保持其余 `31` 国对手、价格、属性、经济与 RNG 100% 恒定，根除全局对称零和混杂 | **$N = 24$ 组单国非对称配对（法/英/奥 × 8 种子 × 20 回合）**：<br>• `standard` vs 去联合树：城池 `+4.333`（$p=0.00564$）、兵力 `+852.4`（$p=0.00102$）、夺城 `+4.333`（$p=0.00028$）<br>• `standard` vs 旧评分：三强城池与兵力同步提升，汇总兵力 `+263.5`（$p=0.04550$）<br>• `standard` vs 去兵种协同：三强 K/D 全面领先（法 `1.11 vs 0.94`、英 `0.97 vs 0.87`、奥 `0.42 vs 0.28`），汇总城池 `+1.417`、兵力 `+374.8`、击杀 `+3.250`（`16胜6负`），奥地利单独保城 `+3.88`、保兵 `+133%` |
| **3. 120 回合长期战争演化与弹性反攻** | **Clausewitz** 顶点效应（Culminating Point）；**Liddell Hart** 间接路线；相图弹性防御—重组—反攻模型 | 1) `theater_joint_tree.cpp` 引入接近感知停滞旋转（`stall_threshold = clamp(3 + min_d/2, 4, 9)` + `actively_closing` 豁免），打破 75 回合锁死同时不打断跨海航渡；<br>2) 修复人类同盟历史 `-50%` 惩罚与占城募兵死锁；<br>3) 修复大清/西班牙失港断粮马尔萨斯危机 | **10 大强权 × 120 回合全球矩阵（`longgame-global-120r/`）**：奥地利 AI 在 9 局独立长局存活 **`8/9` (`88.9%`)**，呈现典型「低谷→反攻」相图（`06-1805` 19→32 城、17 次夺城；`11-1805` R35 低谷 18→25 城，R81–R120 仍持续反攻）；全图最长目标停滞由 `75` 回合降至中位数 `4.5` 回合；大清 R121 扩至 56 城 / 69 支部队 / 粮食 1384，西班牙 31 城 / 45 支部队 / 29 次夺城 |
| **4. 四层单信念状态有限视野零泄漏** | Imperfect-Information Single-Belief-State Architecture (`compute_theater_visibility` + `observed_contacts` + 未知城防先验 `epistemic_unobserved_site_threat`) | 统一国家外交（`theater_diplomacy.cpp`）、国家联合树（`theater_joint_tree.cpp`）、战区前沿/募兵（`ai_front.cpp`）与单位战略/战术（`ai_strategy.cpp` / `ai_engagement.cpp`）共享唯一侦察视野与衰减接触记忆；空原敌国回退至公开国境侦察，绝不偷读 `cell.unit` | **36 组跨纪元（R1/R21/R121 × 12 国）三类隐藏单位扰动审计（P1 兵力→1、P2 擦除野外敌军、P3 注入 300-HP 幻影）**：共扰动 **`2,172`** 个视野外敌军单位，四层决策输出差异 **`0 / 36`**（`0.00%` 全知泄漏） |
| **5. 历史骰子有界保底长期存活** | `StrategyRandom::choose_with_bounded_floor`；$\epsilon$-无差异带主攻战区保留 + 首都危急硬覆盖 | 在 `theater_joint_tree.cpp` 对无濒危首都且紧迫度差 `<= 15` 的均衡战线允许 `strategic_bias_sector` 主导主攻，并为多战区帝国保留 `doctrine_axis_focus`；首都遭围攻时强制切换 `defend` 压过历史倾向 | **10 种子（1805..1814）× 36 回合 32 国实测**：`R36` 时开局方针熵保持 **`1.599 bits`**（`32/32` 国多样），活跃主攻战区熵由 `0.0 -> 0.836 bits`（`24/32` 国），作战目标熵达 **`2.336 bits`**（`31/32` 国） |

---

## 六、V3.4 顶会论文全栈深度实现与 9 维玩法闭环（2026-11-26，Waves 1–6）

围绕 Owner 确立的 **「战区指挥官 + 非对称多国历史战棋（简单操作、深层算法、开放战局、可重复游玩）」** 设计意图，在 `feature/v33-game-ai-topconf-excellence`（Wave 1 `e44ad74` → Wave 6 `3097d97`，本地未推送）完成 11 篇游戏 AI / C++20 求解器顶会论文与 11 篇游戏设计 / 玩家体验论文及 Sid Meier *Interesting Decisions* 框架的深度落地，并通过独立对抗审查（Wave 5C 全部 6 项 P1 + 6 项 P2 闭环加固）：

| 论文与理论体系 | 深度实现的 C++20 / 离线求解器模块 | 关键工程机理与边界守卫 | 可复核实证数据（`D:/Codex-EW4/20261110/v34-paper-research/`） |
| :--- | :--- | :--- | :--- |
| **1. 零泄密战争迷雾 + 耦合分层 DBN + 主动侦察** (`Hostetler et al. 2012`; `Cowling et al. 2012` SO-ISMCTS) | `src/rules/theater_belief.{hpp,cpp}`, `src/rules/theater_ismcts.{hpp,cpp}`, `src/rules/ai_plan.cpp`, `src/rules/ai_strategy.cpp`, `src/rules/ai_engagement.cpp`, `src/rules/field_supply.cpp`, `src/rules/movement.cpp`, `src/persistence/game_save.{hpp,cpp}` (`v26/v31`) | 1) 封堵 23+ 处隐蔽敌军/隐藏野战工事/公海归属/路径阻塞迷雾泄密；<br>2) 消失敌军沿公开地貌 Dijkstra 机动包络传播，按观测反事实贝叶斯重加权（负向侦察压低空区后验）与多步态势转移矩阵推断 `EnemyPosture`；<br>3) `theater_ismcts.cpp` 实施严格受 `max_node_budget` 约束的迭代确定化 SO-ISMCTS + 多战区预备队仲裁；<br>4) `ai_plan.cpp` 在 `city_industry` 下隔离战术规划局部 RNG（绝不污染已存档 `PlatformRandom`），并对大图 (`>4096` 格) 完整哈希 `prev_tile` / `prev_strength` / `prev_seen_round` / 可见工事与敌对边框 | • `fog-turn-audit` 33/33 组 **`0` 泄漏** + Wave 5C 隐藏工事反例双方向 (`ind-objective-a/b`) `70 ticks / 46 settlements` **`0` 差异**<br>• `belief-eval-world` 20R：Brier **`-36.0%`**、L1 **`-42.5%`**<br>• 1,000 单位 `216×108` DBN+SO-ISMCTS（`budget=96`）：无争抢 **`median = 3.67–3.86 ms`、`p95 = 5.50–6.30 ms`**（远低于 `15 ms` 门禁）<br>• `player_counterplay_test`：隐蔽集结影响 `19 -> 65`、侦察触发预备队 #3 改派 `0 -> 1`、零实体辎重 (`consignments.empty()`) 隐性断补触发 `restore_supply` 至断链格 `44` |
| **2. SCSA 空间聚类子战线 + 贝叶斯攻城/守线/撤退模型** (`Stanescu & Buro 2013` AAAI AIIDE; `MacKay 1992` Laplace Probit; `Ontañón et al.`) | `src/rules/theater_scsa.{hpp,cpp}`, `src/rules/theater_forward_model.{hpp,cpp}`, `src/rules/theater_reachability.hpp`, `src/rules/calibrated_combat_model.{hpp,cpp}`, `src/rules/calibrated_combat_weights.inl`, `tools/calibrate_combat_model.py` | 1) 拆分 `theater_joint_tree.cpp`（由 `4,429` 行模块化精简至 `~1,846` 行），按陆域连通分量与地理聚簇进行 `K <= 2` 子战线拆分（SCSA），提取隘口评分、战略退路纵深、防线宽度、炮兵破城与兵种协同等 `26` 维特征；<br>2) 严格限定 `siege_capture` 仅采样敌对聚落格（`target_was_hostile_city`），跨 18 种子零泄漏留种切分与 5 折跨大洲留区交叉验证拟合 5 头拉普拉斯/经验贝叶斯模型；<br>3) 以 `withdrawal_survival` 校准真实有序撤退存活率，消除拍脑袋公式 | • 干净纯聚落 `horizon=4` 校准集（`combat-calibration-v2/`, **`20,569`** 行 / 18 种子 `1801..1818`）：<br>  - `siege_capture` Holdout Brier **`0.2724 -> 0.1803` (`-33.8%`)**, AUROC `0.6239 -> 0.7329`, ECE `0.0417`<br>  - `front_hold` Holdout Brier **`0.0598 -> 0.0471` (`-21.2%`)**, AUROC `0.5851 -> 0.8862`, ECE `0.0111`<br>  - `friendly_attrition` $R^2$ `0.0109 -> +0.2969` (PI90 **`0.9009`**)<br>  - `enemy_attrition` $R^2$ `0.0802 -> +0.2094`<br>  - `withdrawal_survival` $R^2$ `-0.1626 -> +0.3259` |
| **3. 多单位进化规划 OEP + 弹性时域 FH-EMCTS + 非对称抽象 A3N** (`Justesen et al. 2016/2017`; `Baier & Cowling 2018`; `Barriga et al. 2017`) | `src/rules/ai_oep_tactics.{hpp,cpp}`, `src/rules/battle_outcome.{hpp,cpp}`, `src/rules/theater_diplomacy.cpp` | 1) 局部多单位联合动作基因组评估协同炮步破城、骑兵侧击与残血撤离；<br>2) 结合 `country_is_defeated_unchecked` 单源快速存活判断（修复流亡客军国在地区解盟复核中被误判灭亡的 11 月 23 日规则缺陷，同时消除热路径全图重复校验）与跨区两栖登/抢滩协同；<br>3) 补充多子战线防劫持与活跃目标黏滞（`+18`）避免南法弱线劫持多瑙河主力 | • 全图 32 国 10 回合无争抢总耗时 **`23.66 s`**（较 R7 `108.7 s` 提速 **`4.59×`**，R1 全图 `1.646 s`，R10 `2.900 s`，`replay-observation` 三 RNG 逐比特一致）<br>• 普鲁士 R121 续玩恢复主动交战且来回震荡下降 **`-74.5%`**<br>• 未知种子 `1830..1832`（`fra/gbr/aus` × 16R，`9/9` 零失败）：非循环论证战术适当性 **`0.815–0.852`**、战术熵 **`0.874–0.900`**；`s1823` 阶梯验证 `T4_full (31 城) > T2 (30 城) > T3 (28 城)` |
| **4. MAP-Elites 质量-多样性方略库与 α-Rank / Hodge 非传递性反制平衡** (`Mouret & Clune 2015`; `Omidshafiei et al. 2019` α-Rank; `Balduzzi et al. 2018`; `Hernandez et al. 2020`) | `tools/map_elites_doctrines.py`, `tools/metagame_alpha_rank.py`, `src/rules/combat_inputs.cpp` (`default_doctrine_profile`) | 1) 离线在真实 1805 Headless 对局上演化 `8×8` MAP-Elites 方略档案库（4 类非陷阱军事原型）并嵌入校准默认参数；<br>2) 双种群（法 vs 反法同盟）相对优势矩阵计算 α-Rank 稳态分布、Tarjan 汇强连通分量与 Hodge 环流非传递指标 NTI | • 242 局真实 Headless 实验（`qd-and-metagame/`）：<br>  - MAP-Elites（`138×16R`）：QD-Score 单调提升 **`20.26 -> 40.09`**、`23/64` 格覆盖（`35.94%`，诚实低于 `50%` 理想线）、`min_BD_sep = 0.276`、零陷阱方略<br>  - α-Rank（`50×20R`）：法 `N_eff = 4.46/5`（`max π = 0.4034 <= 0.45`、`min π = 0.1177 >= 0.05`）、同盟 `N_eff = 4.21/5`（`0.0840..0.3890`）、**25/25 汇 SCC 循环**、Hodge **`NTI = 0.7750`**<br>  - 9 强两栖与平衡（`54×25R`）：Hernandez 损失降 **`-9.5%`**、普鲁士均城由 `3.22 -> 6.39`、海地 R6/R25 存活 **`36/36`**、直接跨海夺城 `406` 次 |
| **5. 9 维玩法体验与涌现叙事评估体系** (`Sid Meier`; `Browne & Maire 2010` Ludii; `Gomme & Bartle`; `van Lent & Riedl`; `Burgess & Jones 2023`) | `tools/world_endgame.py`, `tools/duel_record.hpp`, `android/native_game.cpp` (`VisualTile[40]`), `android/java/org/ew4/rebuild/BattleAtlas.java`, `v34_gameplay_eval.py` | 1) 非循环论证独立物理盘面标记（`obs_low_hp` / `obs_outnumbered` / `obs_fortified_site` / `obs_geometric_pincer`）与 `embark_card` / 实抢滩 `amphibious_landing` 分离；<br>2) `v26` 存档记录因果战功链（`causal_parent_index`）、将领生涯晋升与老兵团战史；<br>3) `BattleAtlas` 通过权威 `VisualTile[39] = command_sector` 精确归属友军客军战区指令（修复非对称跨海/盟国客军归属漂移） | • 9 维报告（`final-v34-eval/report/v34_9dim_gameplay_report.md`）：`37 PASS / 9 FAIL / 0 PENDING`<br>  - Dim 5 战略能动性 PASS（`CDD=0.2907`, `Pareto=0.7500`, `no_brainer=0.0`）<br>  - Dim 6 反制与容错 PASS（`NTI=0.7750`, `R_rec=2.2557`）<br>  - Dim 7 重玩分歧 PASS（10 种子 36R `J_foc=0.7010`, `J_glob=0.5165`, `Lev=0.8988`, `doc_ret=0.9879`）<br>  - Dim 8 涌现叙事 PASS（`arc_cont=1.0`, `125` 将领弧线, `19` 保力事件, `3,690` 老兵团）<br>  - Audit A/B/C 全 PASS（迷雾 `33/33` 零泄漏、规则对称 `842` 格 `0` 违例且不伪造镜像 `abs_seat_bias`、贝叶斯校准全胜） |



