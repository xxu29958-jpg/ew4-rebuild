# 《1805》全球征服 V3.5　G 与 U 算子工程蓝图

**基线**　C++20 规则提交 `2a4c9194eedcd65cb71652c3d87d903a5a206b9d`。**交付状态**　设计冻结，尚待实现与候选验收。**适用范围**　战区模式的联合候选、A3N/OEP 局部搜索及其既有命令结算链。

**G（认知波前穿透势，Epistemic Wavefront Penetration Potential）** 给同一根局面的候选增加一个有界的端点分差。**U（第二梯队突进，Second-Echelon Surge）** 让联合树提出一次有物理落点依据的预备队接应，OEP 仍可选择直取、先攻、等待或撤退。两个算子都不能创建单位行动力、授予指挥权或写入战果。开放自然对局可以否决任一算子的玩法收益。

## 1　冻结坐标与实现入口

仓库根 **R** 为 `C:\Users\Xy172\Documents\Codex\2026-11-10\4-c-v0-1-owner-2026-2\outputs\ew4-rebuild`。研究根 **E** 为 `D:\Codex-EW4\20261110\v34-paper-research`。回放根 **P** 为 `D:\Codex-EW4\20261110\paired-ai-strength-20261127-161208-537`。下文不带目录的 C++ 文件均相对 `R/src/rules/`。行号从 1 起，TSV 表头也算一行。“拟设”的文件和接口是施工坐标。

|取证对象|本次磁盘核对结果|
|---|---|
|规则与测试|观察到的 HEAD 为 `f584964e7d15e2f752ef05d4c8a27592f0ce74f6`。两提交的 `src/rules` tree 均为 `8fa4933b48e396882fdad0e8c2da35aae4bd86f8`。Python `pathlib` 读取工作树，按仓库 LF 约定计算 Git blob 身份，核对 67 个 `.cpp`、64 个 `.hpp` 和 1 个 `.inl`。逐文件行数见附录。|
|测试版本差异|递归核对 `tests/` 的 79 个 C++ 源/头文件，工作树与上述 HEAD 匹配。相对 `2a4c919` 有两处差异。现行 `tests/oep_tactics_test.cpp` 为 1,443 行，blob `b84bcdf1116487c86618cb2b8a4fb1628fb17c7c`。现行 `tests/theater_belief_ismcts_test.cpp` 为 2,400 行，blob `b39cfe6fc82ba30dfed212e775e6831e7c92b0e8`。另两份引用的 `tests/ai_execution_test.cpp`、`tests/theater_joint_tree_test.cpp` 分别为 432、1,184 行。下文基准行号取现行文件，回归行为取冻结引擎。|
|历史二进制|`E/wave21-unseen-eval/wave21_unseen_eval_summary.json` 记载 `code_commit=2a4c919…`、`git_dirty=false`。本次重算 `P/inputs/ew4-playthrough.exe` 的 SHA-256 为 `5c3411c504ec29d6f1d5c32ba13f06186eaa35fc0b43512fe099b3a414801981`。配对库所用 `P/inputs/assets/world1805-theater.btl` 为 `567d4dd71a561bf2cf1f1d8b9d8f89ffb19cdc21538b1d61f3bf010ba50db3f9`，两者与 `P/plan.json` 相符。|
|约束|`R/docs/PAPER-DRIVEN-DESIGN-V27.md:109–116` 规定独立规则单元、OEP 时限和机动预备队门槛。`R/docs/DECISIONS.md:121–135` 的 D021、D022 约束后台权限、多预备队和跨区防重。并行观测台的 G/U 定义见 `E/wave57-ablation-observatory-design/EW4-V35-Operator-Ablation-Observatory-Spec.md:594–600`，本次定位版本 SHA-256 为 `91f19f4b6fd439c4ce870c59390df034294c46d30099efe2299f72f31a8d0a85`。|

### 1.1　从国家候选到单位结算

|冻结源码与符号|V3.5 接口所依赖的事实|
|---|---|
|`theater_belief.cpp:110–123,184–215,499–505` 的 `build_theater_belief_state`。`theater_belief_propagation.cpp:12,387–408,429–438` 的 `run_belief_propagation_and_recon`。`theater_visibility.cpp:118–175` 的 `query_epistemic_tile`|可见敌军优先，隐蔽区使用接触后验与公开地块事实。`TileBelief::expected_strength` 已累加概率乘衰减兵力，`presence_prob_permille` 合并在场概率，`entropy_milli` 表示二元熵。|
|`theater_scsa.cpp:21–65,336–363,480–486` 的 `partition_sector_scsa_subfronts`。`theater_scsa_geometry.cpp:378–488,699–741` 的 `compute_subfront_terrain_geometry`、`build_subfront_combat_features`|已有按连通域、可达威胁划分的子战线，以及河桥、狭口、通路宽度和纵深特征。可用于识别机会、分层比较。上层地形分数不能签发移动命令。|
|`theater_joint_intel.cpp:25–42,238–245,529–539,811–815,930–936` 的 `build_sector_summaries`。`theater_joint_internal.hpp:31–64,66–74,105–115`|情报层使用消失接触与射击威胁。联合层已有承诺签名、候选去重、战区解析、身份索引及可行性入口。新代码复用这些边界。|
|`theater_joint_candidates.cpp:104–151,255–319,322–380` 的 `collect_reserve_pool`、`validate_candidate_feasibility`、`pick_reachable_reserves`|全国池按身份、兵种和受保护战区筛人。拣选预备队使用 `arrival_turns`，候选分支使用 `already_committed`，再检查重复身份、预算及既有可达性。U 增加一个更严格的角色谓词。|
|`theater_joint_tree.cpp:34–74,157–169,542–589,597–625,732–782,793–802`。`theater_ismcts.cpp:108–135,175–199,303–309,492–531`|`evaluate_theater_joint_tree` 造候选，`search_theater_actions` 给可行候选分配预算。只有 `commit_theater_joint_candidate` 写入所选指令。`directive_front_order` 按预备队身份优先解析任务，`finalize_candidate_bindings` 的 ETA 是预测。|
|`combat_inputs.hpp:105–137,201–213,235–239,248–262,281–294`|`AiResearchAblation` 有单席作用域。部队真实字段为 `CombatUnitSnapshot::identity`、`command_sector`。`TheaterDirective` 持有 `assigned_reserves/reserve_departures`，`FrontOrder` 是单位任务视图，现有字段没有 Surge 三角色。|
|`ai_plan.cpp:268–334,424–436,550–563,679–687` 的 `plan_ai_action`。`ai_oep_tactics.hpp:34–46,76–106`|委托、顾问和通常 AI 均须覆盖。实际 OEP 门限包含 enhanced、city_industry、dynamic_battlefield。默认种群 12、代数 5、精英 4。一次 `plan_oep_tactical_action` 最多返回一个当前可执行 `AiPlan`。|
|`ai_oep_scan.cpp:108,224–241,271,300–315`。`ai_oep_cluster.cpp:41–76,132,190–198,258–313,380–390,548–563`|`scan_board_tactically` 使用公开/可见及后验情报。`classify_unit_tiers_with_scan` 检查权限、机动、恐慌和行为。`build_cluster_context` 过滤不同指令的同伴，建立局部格映射、可见落点、单位动作表。|
|`ai_oep_internal.hpp:14–22,34–62,115–171,232–243,278–326,345–355`|`kMaxClusterFriendly=8` 在 `ai_oep_internal.hpp:14`，`kMaxClusterTiles=96` 在 `ai_oep_internal.hpp:18`。敌军 12、每单位动作 12、Blitz 选项 4。`SimTile` 携带占用、六邻与有向边掩码。地形/行动上下文叫 `ClusterContext`，可变副本叫 `LocalClusterState`。设计所指的 `SimCluster` 分别由这两个现有类型承接只读表与可变盘面。|
|`ai_oep_portfolio.cpp:107,218–253,255–292,369–386,600–620`。`ai_oep_search.cpp:27–90,92–120,141–153,298–318,386–416,420–467`|`build_unit_portfolio` 已提供直接移动、条件腾空及 Blitz。`repair_genome_choreography`、方略种子、交叉变异已能探索联动。`action_to_live_plan` 单独检查直接可见、空格与当前可达。|
|`ai_oep_sim.cpp:27–76,420–453,506–531,587–683,686–691`。`ai_oep_rollout.cpp:38–108,110–140,205–225,501–539,572–585,723–793`|已有目标、站位、伤亡、反击和续攻估值。`sim_execute_move` 只对传入落点做局部更新，`sim_reachable_vacant_tiles` 则有另外的固定数组搜索。`evaluate_flexible_horizon` 根据局势选择实际叶子。|
|`ai_oep_tactics.cpp:28–57,73–112,130–169,195–221,224–276,344–359,380–413`。`ai_execution.cpp:107–140,153–175,198–209,280–304,319–352,464–512`|OEP 使用自己的 `SplitMix64` 并只取首个可执行动作。`advance_ai_tick` 与 `settle_ai_command` 都在 `ai_execution.cpp`。即时分支现场结算，非即时分支提交后等待，后续单位在新盘面上重新规划。|

### 1.2　Stage 0 已有反证与测量边界

`P/inputs/assets/theater/settlements.json` 将乌尔姆映射到 6797、威尼斯映射到 8314。以下行号相对 `P/trace-runs/行首所列目录/`。对两盘 full 及 `fra-1823-off-O`，分别按 `equivalence.json` 的 original 路径重算初末存档、commands、cities、rounds 和 theater-metrics，六对文件逐盘相同。`unit-actions.tsv` 用 `step/round/seat/source/target` 连到命令后的单位身份，城市所有权以 `cities.tsv` 为准。

|旧盘与观察方|可复核事件|可以推断到哪里|
|---|---|---|
|`fra-1823-full`，法国攻乌尔姆|R1 的 step 4、7、8 是步 u5、炮 u2、步 u11 攻同城。R2 的 549、551、552 再度攻击，554 骑 u3 从 7011 入城，席 2→0。`commands.tsv:4–8,214–218`，`unit-actions.tsv:3–7,179–183`，`cities.tsv:16`。|有步炮协同与后续占领，首发也可以是步兵。命令行没有给出落选基因组或反事实叶分。|
|`fra-1841-full`，法国攻乌尔姆|R1 两次步攻后炮击，R2 有炮、步、骑攻击，R3 step 1158 步 u5 由 7015 入城。`commands.tsv:3–7,217–220,438`，`unit-actions.tsv:356`，`cities.tsv:22`。|另一种行动次序和占领者同样能实现突破。|
|`fra-1823-full`，威尼斯|R4 席 13 炮 u96 从 8745 攻城，R5 step 3038 同席步 u95 从 8529 入城，席 2→13。`commands.tsv:829–832,1097–1102`，`unit-actions.tsv:674,894`，`joint-command-results.tsv:632`，`cities.tsv:44`。|还可解释守方调令。奥方 R1 派 u26 守 8314，预测 ETA 4。R2 所选改为补给 7018，u26 预测 ETA 2。R3 的所选名单已无 u26。`national-decisions.tsv:28,276–277,281,550`。R2 的 `unreachable_reserve` 属于未选候选 1。|
|`fra-1841-full`，威尼斯|R4 步、骑与炮所在的席 13 攻城，step 2254 实际由席 14 的步 u100 经 `7881→8097→8314` 入城，席 2→14。`commands.tsv:816–820,830`，`unit-actions.tsv:659–663,673`，`joint-command-results.tsv:459–460`，`cities.tsv:34`。|跨席动作必须分开归因。两条绑定记录对应同一次实际行军，计一次。|
|`fra-1823-off-O`，法国关闭 OEP|与同种子 full 的初档 SHA-256 同为 `982800e25d5f54295c34de9977cba338fde99e351ddbd9a3483d5edf468ff52a`。炮步仍有行动，乌尔姆 R3 才易手，威尼斯 R7 易手。`experiment.tsv:2`，`commands.tsv:9–11,439–444`，`cities.tsv:24,57`。|这是历史 OEP 对照。法国席的开关不能解释为奥地利也受了同一干预。旧盘没有 G、U 的处理臂。|

**待证伪命题**　在同一指令持续、仍有可行推进选择的河渡或山口，某些 $H\in\{1,2,3\}$ 的 OEP 根可能因叶估值而持续选择净收益较差的停驻或往返。应区分争夺耐久、火力准备、敌方反击、守方改派、根本无路、缺兵和有限视野。上述两城的实际行动已经排除“必然困住”的解释。本蓝图没有把某盘的攻下回合、首发兵种或 G 的采用率定为验收预期。

## 2　G 的冻结势场、实际叶子与排序保证

### 2.1　一次决策只建一张势场

在 `plan_oep_tactical_action` 入口冻结行动国的观测与动态贝叶斯网络（DBN）后验，定义 $I_0=(\mathrm{visible}_0,\mathcal B_0)$。这里 $\mathrm{visible}_0$ 包含该席可用的观察值及掩码，同时以公开地图、规则目录、己方编制和当前有效指令为已知条件。相同已知条件、相同 $I_0$ 必得相同格图、势场、权重及评分。生成端先过 Routine/Active 旁路、建簇、确认有可行动作，再建 G 表。该次调用内不刷新后验，不按基因组重算观察，不用对手确定化世界填图。下一个已结算 tick 取得自己的新根。`ai_oep_tactics.cpp:40–57,73–111`，`ai_plan.cpp:304–324`。

1. **取值边界。** 对簇内每格按世界格号调用 `query_epistemic_tile(..., vis, belief, tile, battle.round)`。可见格读可见敌军兵力，空格为 0。不可见格只从冻结 `tile_beliefs` 取该格的 `expected_strength` 和 `entropy_milli`。不把已按位置概率加权的兵力再乘一次 `presence_prob_permille`。视图中只在概率 ≥150‰ 时设敌军标志，既有 OEP 威胁扫描还有 350‰ 门槛，G 对已存在的稀疏后验直接读其矩，勿把这两道筛选解释为“格上无敌”。`theater_belief.hpp:72–83,160–174`，`theater_belief_propagation.cpp:387–408,429–438`，`theater_visibility.cpp:129–176`，`ai_oep_scan.cpp:224–241`。
2. **未知与失效。** 无该格后验时，使用认知视图已给出的公开据点先验，标明 `prior_only`。对有稀疏后验的格直接取后验，不再叠加同一来源。完全无覆盖的暗格以“无量化兵力、最大未知惩罚”编码。可见空格的未知惩罚为 0。若整份信念缺失或国家/回合不符，本根关闭 G 并给出原因。现有视图的空指针回退会遍历已见接触，G 无须为 96 格分别重复该扫描。绝不查看暗格 `unit/guest_country`、暗海非港的 `country`、暗敌工事耐久、未来揭雾、全局身份分配器。不得从缓存地址或仅凭 `info_set_hash` 复用上一 tick 势场。`theater_visibility.cpp:148–175,176–220`，`ai_oep_cluster.cpp:276–299`，`ai_oep_search.cpp:391–417`。
3. **目标与单位。** 首版在有有效 `advance` 指令的局部陆上攻势测 G。目标必须在当前簇内、地表可识别且属该指令，具备可机动己方陆军。目标被友方实际占领、指令改派、无根目标、簇截断至无通路时，记录缺口并在相应根/分量给零势。防御、集结与恢复补给沿用原目标估值。使用一个参考陆军行动剖面建每格标量场，选根簇中能行动的非运输步/骑，按现有稳定槽序取首个，含其地理技能、有效正整回合预算 $m$（正常输入参照 `ai_oep_scan.cpp:101–105`，极值先宽化再裁剪）。它定义“本簇陆上接近”的共同度量。每个单位能否实际移动仍以自己的类型、剩余 MP 与当前动作验证。在此边界之外扩大兵种或目标投影，须另有配对证据。
4. **有向图。** $V$ 是簇内至多 96 个 active 陆格，$x\to y$ 取 `HexGrid::neighbors` 的方向 $d$，从 $y$ 的 $(d+3)\bmod6$ 读取入边。有向成本与 `movement_entry_cost`、波前精确扩展共用规则语义，含通行许可、地形/地理技能、可知工事及河桥。可见敌占中间格禁止贯穿。敌守目标可作为**条件终点**，只在最后一条边按“该守军被清除”估计进入代价，守军的防御质量仍计费。不得由此穿过目标或授权占领。友占格按现行通行权限处理。求 G 的规划边使用带完整根掩码的 `MovementVisibilityMode::fog_mask_units` 语义。战区掩码为空时先按入口生成，长度不匹配则旁路，不能把空掩码传给代价函数造成全可见。暗格只依公开域和边、认知占用及先验。后验质量表示风险，不能凭一个 ghost 封死路径。`hex_grid.cpp:22–46`，`movement.cpp:22–59,152–183`，`theater_reachability.hpp:200–227,493–504,697–712`。
5. **整数成本。** 以下为可直接实现的首轮研究参数，连同开关写入实验清单。$M_y=\min(200,\max(0,\text{已知或期望防御 HP}))$，$D_y=5M_y\in[0,1000]$。$E_y$ 取冻结熵的千分值，`prior_only` 或未覆盖暗格用 1000 作为未知成本，另存 `known` 位，二者在诊断中有区别。令 $b(x,y)$ 为该参考兵的允许入格成本，负值代表禁止。遇无桥河边取 $b=m$，有桥按原成本。定义 $t=\max(1,\lceil16\min(m,b)/m\rceil)$，$c(x,y)=t+\lceil8D_y/1000\rceil+\lceil4E_y/1000\rceil$。16 个单位对应一个参考行动窗口的行军量，8 与 4 分别是每格防御、未知成本的上限。$1\le c\le28$。G 的标量距离是风险调整的路程；U 的一回合物理判定见 §3，必须保留原版首步例外和路径发现顺序。
6. **反向波前。** 从目标 $T$ 在**反图**上松弛前驱，使用原前向 $c(x,y)$。$d(T)=0$，$d(x)=\min_{x\to y}[c(x,y)+d(y)]$，无路单独编码。令 $Q=1024$，$P(x)=Q-\min(Q,4d(x))$，无路或越出该局部可测分量取 $P=0$，$\Phi_{I_0}(x)=P(x)/Q$。有限路程饱和与无路分别记原因。用 29 个环形 Dial 桶、每格至多一个活动条目、固定前后链索引做 decrease-key。每格处理至多六条边，最大有限最短路 ≤ $28(96-1)$，预计算 $O(|E|+28|V|)$，存储 $O(|V|)$。等距按固定格序选诊断父边，并记所选路的三项成本。不可直接倒用从目标出发的入格成本。
7. **存储与数值。** 拟设 `ClusterContext::root_potential`，主表 `std::array<std::uint16_t,kMaxClusterTiles>` 占 192 字节，固定根槽/权重、已知位及临时桶数组有各自上限。表仅在根上下文持有，不随 `s1/s2/s3` 复制。内环依槽查表，无堆分配、地图查找、地形全图遍历、日志格式化或额外抽样。`-1` 局部索引必须先判定再转 `size_t`。加、乘、减在 `int64_t` 中进行，加上限前先剪裁操作数。现行 `movement_entry_cost` 的地形基数加工事是 `int` 表达式，对极值输入须先宽化对应边适配器或先验证该和可表示，不能溢出后再强转。有限化并夹紧方略浮点权重后方可转整数。缺失/非法输入旁路，`INF` 不参与加法。正常合法边用逐边对拍保证与冻结规则一致。

### 2.2　闭环增益严格为零

令 $\mathcal U_0$ 为 `ctx.initial_state.friendlies[0..friendly_count)` 中根时存活的槽。保存其初始索引和世界格，身份用于核对，评分按固定槽遍历。根时为可参与该陆上任务且所属分量有路的己方机动陆军取 $a_u=1$，不参与者取 0。实现支持冻结的整数 $0\le a_u\le2$，用于非均匀权重检验。令 $W=\sum a_u$、$w_u=a_u/W$，$W=0$ 时整项为零。阵亡映射到吸收状态 $\dagger$，$P(\dagger)=0$。敌军、静态盟军和第三层临时追加的 `spent_friendlies` 均不改变分母。第三层只在数组末尾晋升，根槽可以直接保留。`ai_oep_internal.hpp:232–243`，`ai_oep_rollout.cpp:572–585`。

对候选 $g$ 实际评到的最后阶段 $H(g)\in\{1,2,3\}$，令 $z_u(g)$ 为该槽的终点或 $\dagger$。采用 $\gamma_{\rm pot}=1$：

$$
S_G(g\mid s_0)=\lambda\sum_{u\in\mathcal U_0}w_u
 [\Phi_{I_0}(z_u(g))-\Phi_{I_0}(x_{0u})].
$$

同一个 $I_0$、任务、槽与权重下，沿任意段望远镜求和只剩两端。任意长度闭走（包括纯等待）在所有参与者恢复同一端点时均得 **0**。途中受伤或还击造成的损益仍在基础估值里。**以活格整数势 $P(x)\ge0$（即 $\Phi_{I_0}(x)\ge0$）及 $P(\dagger)=0$ 为前提**，某单位阵亡只贡献 $-\lambda w_u\Phi(x_{0u})\le0$，且从任一活格改为阵亡都不能提高 G 分。若在负势域简单省略死者的叶项却仍减去根和，根势 −10 的死者可凭空贡献 +10。若把死者的根项也一并删去，又会消除它本应承担的差值。两种 alive-only 求和都不能用于本式。

**折扣为何改变结论。** 若用 $F_t=\gamma\Phi(x_{t+1})-\Phi(x_t)$，其折扣和为 $\sum_{t=0}^{H-1}\gamma^tF_t=\gamma^H\Phi(x_H)-\Phi(x_0)$。闭走余项为 $(\gamma^H-1)\Phi(x_0)$。取 $\gamma=0.9,\Phi(x_0)=-10$，两步回来得 **+1.9**。将势整体平移到 $[0,M]$ 仅使该闭走余项位于 $[-(1-\gamma^H)M,0]$。两个候选端点相同仍有 $\lambda(\gamma^{H_1}-\gamma^{H_2})\sum w_u\Phi(z_u)$ 的分差，绝对值至多 $\lambda M|\gamma^{H_1}-\gamma^{H_2}|\sum w_u$。例如同一 +10 端点、同一起点 +10，$H_1=1,H_2=3$ 得 −1 和 −2.71，浅者平白领先 **1.71**。对不同端点与死亡状态，若采用折扣，对每槽两个端点包络分别乘 $\gamma^{H_1}$、$\gamma^{H_2}$，再取两区间最远端点差并按 $\lambda w_u$ 求和，即为折扣版候选对界。平移常数 $c$ 还会在两臂差中引入 $\lambda c(\gamma^{H_1}-\gamma^{H_2})\sum w_u$，因此非负化本身不能恢复深度不变性。上述数值均指未归一的例势。若研究折扣对照，可把较短叶子以原端点吸收补齐到 $H_*=3$，统一端点系数 $\gamma^{H_*}$ 消除同端点深差，仍有共同根偏置。要同时使闭走为零，可显式改用 $\gamma^{H_*}[\Phi(z)-\Phi(x_0)]$。这是重定义的中心化分差。生产候选采用上面的无折扣式。

**与柔性搜索的衔接。** 以 `simulate_ply1_genome` 的 `out_state` 为 $s_1$。若无对手威胁，`s2=s1`；续攻判断仍可能触发第三阶段。$H$ 取实际最后执行的阶段编号，另记 `has_ply2/has_ply3`，不能由调用次数或 `ply3_gain>0` 推断。当 `seat-ablate-flex-horizon` 生效时只取 $s_1$。`simulate_ply3_friendly_continuation` 当前只返回裁成非负的整数并在栈内持有 `s3`，拟在返回和提前返回处一并输出固定根槽的 `LeafEndpoints`。第三层净收益为零时仍取真实端点。不同深度若确实到达不同端点，可以有真实的 G 差；这是额外行动机会的影响，按阶段掩码分层，并用同深度重评分辨认。`ai_oep_rollout.cpp:282–342,572–603,723–793`。

基础总分逐项保持原舍入：$V_{\rm base}=V_1+\mathrm{lround}(0.85\,\Delta_2)+\mathrm{lround}(0.45\,G_3)$，未执行项为零，$G_3$ 在此仅指原续攻收益。先算完整 $V_{\rm base}$，再**替换**该候选上一深度的势分，绝不把 $S_G(s_1)$ 与 $S_G(s_H)$ 累加，也不把势放入 0.85、0.45 或第三层非负裁剪。将基础分、各阶段掩码与势分分子分开。对于有效根，比较键使用精确整数
$$
K(g)=(WQ)V_{\rm base}(g)+\lambda\sum_u a_u[P(z_u(g))-P(x_{0u})].
$$
首版 $\lambda$ 为非负整数，故无二次舍入。$W\le16$，32 位基础分所需乘积小于 $2^{46}$，64 位有余量。未评估的 `INT_MIN` 哨兵在比较键计算前单独处理。基线、初代、子代、代中精英与终排都用同一定义。排序主键相同时沿用原 `ply1_score` 和 `signature` 顺序，锦标赛相等时保留其原有第一亲本规则。`ai_oep_tactics.cpp:134–154,216–239,247–276,344–359`。

### 2.3　完整候选对的支配界与实际标定

固定同一个 $s_0,I_0,\mathcal U_0,w,\lambda$。$H_i=H(g_i)$。对每个根槽，从实际端点或该深度**保守包含全部合法端点**的包络取得 $\Phi$ 区间 $[L_{ui},R_{ui}]$。若在该深度可能阵亡，区间须包含 0。死亡已确定时收缩为 $[0,0]$。未知可达集一律用 $[0,1]$，不要从一条抽样成功路径缩小界。同根基线逐槽抵消后，
$$
\begin{aligned}
|S_G(g_1)-S_G(g_2)|&=\lambda\left|\sum_u w_u[\Phi(z_{u1})-\Phi(z_{u2})]\right|\\
&\le\lambda\sum_{u\in\mathcal U_0}w_u
 \max\{|R_{u1}-L_{u2}|,\;|R_{u2}-L_{u1}|\}
 =\overline{\Delta S}_{\rm pot}(g_1,g_2\mid s_0)\\
&\le\lambda\sum_u w_u=\lambda .
\end{aligned}
$$
该界同时覆盖最多 8 人的协同前移、双方不同的伤亡集合、晋升槽和不同深度。未归一权重时最后一项为 $\lambda\sum w_u\le8\lambda w_{\max}$，不能沿用归一界。若两边实际端点都已知，还可直接记录有符号的精确分子。**只在 $V_{\rm base}(g_1)-V_{\rm base}(g_2)>\overline{\Delta S}_{\rm pot}$ 时保证 G 不能颠倒这一对的名次。** 等号可能打平。此保证针对同根、同基础评法的两个完整基因组，不能推出有限种群仍访问同一批候选、整盘行动相同或一般策略不变。

首轮封顶使用实际根上的 $d=\mathrm{ctx.w\_def}$，有限正值取 $\lambda=\lfloor\min(8,6d)\rfloor$，其余取 0。方略、任务和主将调整完后再冻结 $d$。任何更改写入新清单，用独立留出种子复核。`ai_oep_cluster.cpp:27–36,63–76,93–96,548–555`。

|冻结估值量纲|对 G 的约束与例子|
|---|---|
|Ply 1 敌方每损 1 HP 得 `1.25*w_off`；己方每损 1 HP 扣 `1.20*w_def`，保全任务/濒危还有 1.45/1.30 倍。阵亡另扣 `(unit_kill_value+12)*w_def`。无遮炮邻敌扣 `14*w_def`，无邻敌且有屏护加 `8*w_def`。`ai_oep_rollout.cpp:115–140,205–225`。|在 $d=1$ 时，整簇一对候选最多相差 6 势分；6 分能否翻转选择，看两个完整方案的 $V_{\rm base}$ **净差**。若其余基础项相同、仅白丢 14 分暴露保护（净差 −14），6 分无法翻盘；若暴露炮兵扣 14 分同时换回 10 分破城收益，使两方案基准净差缩至 −4（$<6$），G 仍可能改变选择——这恰解释为何允许有偿牺牲。|
|Ply 2 炮的 HP 损失系数 `1.35*1.35*w_def`；阵亡另扣 `(unit_kill_value+18+55)*w_def`，活炮无护卫受钉再扣 `35*w_def`。`ai_oep_rollout.cpp:501–539,791–793`。价值函数见 `ai_oep_sim.cpp:686–691`。|无将领、非目标炮，最大 HP 100、余 80，`unit_kill_value=48+20+28=96`。在 $d=1$、无额外倍率且其他差额为零的受控比较，免费丢炮的二层损失为 `lround(−145.8−169)=−315`，进入总分为 `lround(0.85×−315)=−268`。6 分的全簇预算无法覆盖。|
|基础估值也计目标控制、守城成本、反夺与友军续攻。`ai_oep_sim.cpp:27–55`，`ai_oep_rollout.cpp:143–178,544–564,723–760`。|前卫屏护的损失若换得确实结算的夺城或高价值友军存活，基础净收益可显著为正。保留该支付代价的基因组与原材料分，按同一双候选界比较。不得加入“任何己方阵亡即淘汰”的硬条件。|

$\lambda=0$ 必须走旧评分/比较/随机抽样路径，跳过建表、可观测副作用和候选重排。在同一 U 配置下，零权重应逐位等价于摘掉 G；与 `2a4c919` 的**整盘**字节对照取 G=0、U=0。U=1 本身可能改变搜索空间。

## 3　U 的一回合物理证书与逐手结算

### 3.1　先辨认 route 的返回合同

`ReachabilityCache::Route` 的缺省值是 `{99,{}}`。`route`、`route_attack`、`route_threat` 分别进入 `route_impl` 的模式 0、1、2。`route_virtual` 可带观察到的最小/最大射程。其中 `in_place_ready` 的短路见 `theater_reachability.hpp:62–68`，实兵分支见 `theater_reachability.hpp:168–173`。它在 `target_occupied && target_hostile && min_range<=d0 && d0<=max_range` 时直接返回 `{1,{source}}`；同格和邻接友占也有原地分支。实兵 `route_impl` 有相应判断，海军威胁模式还可将干岸当作射击目标。多回合解析也可取射程环或相邻落点。`arrival_turns/can_reach` 继承这些语义。`theater_reachability.hpp:27–39,41–68,73–94,136–174,697–712,739–747`。

所以必须检查**实际落点与行军路径**。炮在 $d=2$ 已能射击，当前位置与目标间也可能隔水、缺桥或仅剩不足的机动；舰能炮击有守军的陆城。这些情形的 ETA=1 对火力支援完全有意义。即使路线非空、末格恰为目标，也仍须核实使用的是当回合实际单位、剩余行动力和结算后的占用。`route_impl` 使用军种目录的 `army.movement`，预备队池的 `ReserveUnit` 也以目录机动入池。`theater_reachability.hpp:145–155`，`theater_joint_candidates.cpp:123–149,343–362`。

### 3.2　同一谓词的两个输入视图

拟设 `can_complete_second_echelon_entry(view, intent, actor, landing, phase)`。它是纯查询，成功返回 `{reserve_id,source,landing,path,remaining,eta=1,phase,dependencies}`；失败返回具名原因。`forecast` 只接收认知投影和有限占用覆盖，`settled` 接收最近已结算局面的当前可见移动视图，不能传入覆盖。调用者不能互换两种结果类型。`can_enter` 在本规格中是下列已有规则的组合谓词；冻结源码的通行缓存名为 `can_enter_cache`。

|检查顺序|通过条件|
|---|---|
|1　行动窗与身份|活动席、回合、指令仍相符。`prep_id` 可缺省，`vanguard_id` 与 `reserve_id` 必须为非零真实己方身份，所有出现的角色两两不同。按 `force_country()` 和 `identity` 从现场定位，不把地块所有国、出发格号、ghost 或后来顶替源格的新兵认作当事人。排除阵亡、恐慌、剩余 MP≤0、fort、定义上不可动、行为禁止机动和不能离岗的守备。可移动炮按实际物理条件判断。各角色分别核对所需的 `can_move` 或 `can_attack`，仅进城不要求额外开火资格。`combat_inputs.cpp:43–46,74–86`，`ai_oep_scan.cpp:300–315`。|
|2　主权与承诺|根候选和真实指令同时核对，保护人类国家的玩家指挥战区及其部队。后台不得借顾问入口接管玩家。对同国其他指令、既有有效承诺、已使用身份和当前分支拟占用身份作互斥核对；同一指令的本次指派可按原身份重审。盟军通行权不授予指挥权，友军驻地所有权不替代 `force_country()`。交给 `validate_candidate_feasibility` 二次核对预算及重复承诺。失败撤销分支私有临时选择，让其他 COA 正常选人。`theater_joint_candidates.cpp:255–319`，`theater_joint_tree.cpp:69–87,732–765`，`ai_oep_cluster.cpp:190–198`，`R/docs/DECISIONS.md:121–135,139–143`。|
|3　任务落点|夺城 `landing=T`，目标是实际可变更控制的敌方陆城，局面满足空位与占领条件。舰船无陆域入口。支援 `landing=F`，$F\ne T$，$d(F,T)=1$，须是任务允许、可合法停驻且能提供屏护的空格。选屏护时需有可保护的前锋/据点，并按该任务的陆上域核验。`source!=landing`，路径至少两个格、首格为本单位、末格精确相等，相邻每步有效。仅原地已有掩护可作为已有态势记账。|
|4　路径与剩余预算|通过原有 `query_movement` 语义，限定本次行动、`check_units=true`、当前可见格、`budget_override=-1`。禁止当回合借用下一轮的刷新。每一步检查域、活动格、外交、敌占阻挡及终点空位。友军或有通行权部队可按原规则被穿越；命名为“必须腾空”的格还要兑现该附加前提。权威查询的 `destinations`（不含源格、排除占用）和 `path_to(landing)` 两者都须成立。路径只有可达节点、只到邻格或只能开火均不通过。`movement.hpp:9–24,34–58`，`movement.cpp:22–59,69–85,152–205,208–222`。|
|5　有向边与 ZOC|目的格的入边方向是 `(dir+3)%6`。敌对有效工事按 `fortification_movement_penalty` 加时，耐久 <30、30–69、≥70 分档；无桥河取整个当前预算，有桥读三层桥掩码并集，运输换域依原规则。原版允许有正余额的源格第一步超费，随后不得再作第二步超费，不能用简单的“总成本≤MP”替换。`movement.cpp:52–59,127–135,166–185`，`fortification_mechanics.cpp:98–108`。冻结移动器没有另设“邻敌即停”的 ZOC 硬边。敌占、通行、恐慌等已有实体限制照实检查，邻敌的牵制、夹击、炮兵暴露进入风险/屏护估值。若后续版本引入权威 ZOC 阻断或扣费，规划与结算须共同消费同一移动规则。不得只给 U 增造一条通行规则。|

**条件覆盖的精确含义。** `SurgeIntent` 绑定席、回合、任务/战区、目标 $T$、原守军身份（若有）、前锋 $v$、接应者 $e$、可选预备火力 $p$、需腾空的接近格 $A$ 和期望落点类型。先证明确有能在本窗口合法执行的前置动作，不能靠想象中阵亡或没有行动力的前锋制造空位。覆盖只模拟此次行动列明的身份与格变化，且同时把移动者放入其**新占用格**。例如 $v:A\to T$ 后 $T$ 应被 $v$ 占据，只能为 $e$ 检查 $F$。其他敌军、第三方占用、工事、通行许可与行动力逐项保留。准备攻击对耐久的损耗只有在该私有预测分支模拟发生后才可计入。每个假设输出其角色、动作与未兑现条件，预测 ETA 记为 `eta_if_clear`。

在宏观规划层先按既有池做廉价域/距离筛选，再对有资格者用此占用视图跑一回合查询；不能先让通用 `pick_reachable_reserves` 把不能进城的火炮插入共享 `already_committed`，从而挤掉可机动者。可共用其确定性优先级，以私有 used 集在成功后提交。占用覆盖可由对现有搜索的只读投影实现，避免按每个预备队复制全盘。保持原发现顺序、4000 节点上限及 `capacity_reached` 语义，未获得完整物理见证时报 `unproven/capacity`。只对少数近场候选做此查询。`movement.hpp:34–41`，`movement.cpp:136–152,183–204`，`theater_joint_candidates.cpp:322–380`。

在 OEP 局部模拟内沿该基因组的实际前缀逐手应用 `sim_execute_attack/sim_execute_move`，再以当前 `LocalClusterState` 验证接应者。根构簇时预置域、逐边成本、许可/可见位与有限候选路径，内环用固定数组复核整条路径及当时占用；若某条根见证被堵，有界搜索可找替代合法路径，无法证明则退为 wait/无此收益。`SimTile::move_cost` 在构簇处压到 1..16，U 的物理证书必须沿根时保存的精确整数边成本复核，不能使用被截断的值充当证明。见 `ai_oep_cluster.cpp:306–312`。当前 `OepAction::requires_vacant_landing` 是 `ai_oep_internal.hpp:121` 的布尔位，`BlitzOption` 在 `ai_oep_internal.hpp:130–134` 描述后手目的格和种类。`via_tile_idx` 至多记一个中间敌阻，`sim_execute_move` 的空位检查也不重走全路。U 不得以这些标记单独证明通路。保留冻结模拟的近似属性，不能把确定性期望伤害当成真实击杀。`ai_oep_internal.hpp:115–134`，`ai_oep_portfolio.cpp:245–292`，`ai_oep_rollout.cpp:38–107`，`ai_oep_sim.cpp:420–449,506–531,587–683`。

### 3.3　联合树提案、OEP 种子与跨层传递

1. **生成与去重。** 有实体 $e$ 能在当前己方窗口抵达 $T/F$ 才提出条件 `Surge`。候选通过既有预算/身份检查再进入 `search_theater_actions`；合法只赋予参选资格。`JointSearchConfig` 默认 8 个规范候选、96 节点、通用预备队 4 回合。候选扩宽另有 `canonical_count` 预算语义。U 放在规范集封口前，复用一个可用的有界名额，不能挤掉唯一普通进攻/直取候选，满额且无可用名额记 `no_slot`。保留一个完整的旧基线候选，不改变其他 COA 的资格。`theater_joint_tree.hpp:21–27,67–95`，`theater_joint_tree.cpp:157–170,542–589`。
2. **候选长什么样。** `assigned_reserves` 中的 $e$ 是唯一一份资源承诺，`SurgeIntent` 只标其角色，并引用已获准的 $v/p$。去重签名增加规范化的任务/角色/真实落点语义，同一承诺的不同诊断标签不能重复占搜索名额，真正改变意图的方案不能被旧签名吞掉。只在该 COA 实际改变部署或后续可行行动时改变抽象评估，沿既有 `simulate_friendly_action_on_world` 计入本区来援及原区机会成本。预测已证可入的分支才让接应影响后态；前置条件未证或失败时沿无接应后态计分，保留已投入的代价。没有兑现样本的搜索层只计原有部署价值。禁止无条件加“Surge 分”、预记城权、重复加入预备队战力，禁止从对手 ghost 取真实身份。`theater_joint_internal.hpp:31–64`，`theater_forward_state.cpp:557–585`，`theater_ismcts.cpp:118–135,175–199,303–309,500–515`。
3. **从被选指令到账上单位。** 只有 chosen 的角色约定随所属 `TheaterDirective` 生效。保持 `reserve_departures` 的真实出发语义；不拿 ETA 写成 `arrived`。拟设一个可选 `SurgeIntent` 和只读的战术任务视图，普通 `FrontOrder` 的 `advance/defend/regroup/restore_supply` 继续决定任务。新视图应能在同轮 $T$ 已被绑定前锋取下时继续识别一次屏护机会，即使普通进攻目标的 `mission_weight` 已清零。指令改派、角色死亡/被替换、换国换轮、成功或终局使意图退休，其他战区可继续合法使用未承诺部队。不得把旧意图传播给新目标。`theater_joint_tree.cpp:607–625,732–782,785–802`，`ai_oep_cluster.cpp:69–81,190–198`。
4. **编入动作和基因组。** `build_unit_portfolio` 提供可取的攻、移、空位和合法屏护动作。拟设 `make_surge_seed` 只在当前簇包含绑定身份、动作都有槽位时构造 `OepGenome::{order,action_idx,blitz_idx}`。给有火力且有收益的局面一个 $p_{\rm prep}\prec v_{\rm breach}\prec e_{\rm entry/screen}$ 的初始排列。无须火力而前锋能破口时允许 $v\prec e$。空城可直接 `move_only`，不要求任何前驱。先构造并保护原贪心、普通直取/机会攻击、hold、保全及原有 siege-hold，再用**一个原多样性名额**放有区分度的 U 种子（默认种群可用索引 8）。小种群无可用槽、动作上限已满或角色缺失时可跳过该种子，不删合法直取动作，不增加种群/代数。用固定工作量保证重放，p95 由基准检验，不以墙钟抢断决定基因组能否出手。记录是否真正放入、遇到何种上限。沿用原交叉、变异、修复和排序，后代可以打破初始排列；局部可行性由动作实际前提保证。启用 U 也不赋予该种子先手或胜出权。`ai_oep_portfolio.cpp:218–253,369–389,600–618`，`ai_oep_search.cpp:27–90,92–120,141–153,298–318,386–387`，`ai_oep_tactics.cpp:125–169,169–213,247–276,301–359`。
5. **搜索和承诺的边界。** 默认对照使用 enhanced 的 J、O 已接通。J 关闭时无新国家 Surge 承诺，O 关闭时没有 U 战术种子；普通单位仍沿现行规则规划。实验记录实际受作用的调用点。`SplitMix64` 只用本地可知确定性输入，身份仅作绑定/核验，禁止把全球单位 ID 分配次序混入 OEP 种子。U=0 不增加候选/修复/抽样，G 单独工作。分层动作组合的设计依据是让玩家可同时面对直取和协同威胁，组合搜索保留强候选的思想见本地研究库 [P04, p.1]，`D:/Codex-EW4/ew4-1805-knowledge-base/text/P04_hierarchical_portfolio_search_prismata.md:24–40`。本节的三角色与数值门槛是本项目设计。

### 3.4　实际命令只在已结算局面放行

|边界|必须实现的行为|
|---|---|
|选出首手|沿 `action_to_live_plan` 返回当前可执行的首手，战术建议附带角色与意图键。遇指定依赖尚未兑现的接应者，跳过该项，继续检查当前可执行的其他动作。根处不能把整条基因组写入命令队列。`ai_oep_search.cpp:420–467`，`ai_oep_tactics.cpp:380–413`。|
|准备、破口、移动各自结算|即时路径当场走 `execute_attack/execute_movement`。非即时路径一条 `submitted` 未落定时返回 `awaiting_command`。现有 `AiFollowup::expected_unit` 绑定同一个 move-attack 后续动作。不得借这条字段跨单位预排接应。骑兵击杀后的移动/第二次攻击仍要有真实行动资格，前锋一步进入 $T$ 需要一条独立成功的移动记录。`ai_execution.hpp:15–40,68–80`，`ai_execution.cpp:60–79,114–139,153–175,249–273,319–352,413–417`，`attack_action.cpp:192–197`。|
|下一手重新求解|在 $p$ 或 $v$ 每次实际结算后，重新取得观察、指令、角色位置和剩余 MP，调用 `can_complete_second_echelon_entry(settled,…)`。原守军仍在 $T$ 时取消这次突破接应。必须腾空的 $A$ 需确实已腾空且前锋已合法转移。$T$ 为空且仍可夺时考虑 `capture`；$T$ 已由绑定 $v$ 实际占领时仅考虑合法 $F$；身份、权限、路径、体力或任务任何一项失效就重规划/依法结束。正常战术独立发现的其他合法行动仍可执行。交替结算的前后盘不能共用根势表、落点白名单或覆盖图。|
|提交与提交后复核|`AiCommand` 当前仅有源/目的格等字段，没有普通移动的 expected ID。拟为**一条已提交的 U 动作**携带紧凑 `EntryGuard`（任务键、角色 ID、源/目的、落点类型、必要腾空格）。在即时和排队的权威执行点，先检查当前活动席、提示、同一 ID、权限及已结算条件，再让移动器以现场重建的可见合法路径完成结算。对 U 的受限移动，查询与真正行军/中途触发必须使用**同一条**由移动器重新求出的路径，可在共同移动实现内传入受限查询模式，不能让另一条穿过暗格的捷径替换它。现有移动规则和事务仍为唯一写者。`movement_action.hpp:54–65`，`movement_action.cpp:108–136,148–176`，`ai_execution.cpp:280–304,477–512`。|
|失败、重试、恢复|失效的 U 提案可以退休，只清理这一次挂起的意图/命令，不扣 MP、不改城权、资源、功勋、其他指令或 RNG。正常 wait/结束回合是另一条明确合法的命令，分别对账。核验放在改 `last_command_instant` 等标记之前，异常保持提交事务的一致性，普通拒绝返回可重规划状态，不遗留反复重交的旧项。持久化仅保留已选的角色约定及已提交动作的 guard。预测腾空、势场、模拟 HP/路线、尚未提交的未来动作不入存档。恢复时从实际盘面重新验证。|

目前 `src/persistence/game_save.cpp:255–258,356–361,436–448` 逐字段写指令、队列与三路随机状态，`src/persistence/game_save.hpp:32` 的战局格式是 28。**施工优先保住纯 v28 不增设扩展块**：从同一攻击结算点分别运行“内存连续执行”与“存为 v28 → 冷读档恢复 → 继续执行”，验证已持久化的 `TheaterDirective` 加现场 `can_complete_second_echelon_entry(settled)` 是否让**同一支二梯队身份接着执行同一道接应/护翼令**并得到相同末态与三路 RNG；若两边完全对上，直接省掉扩展块。仅当挂起单步确被实测证明无法由既有 v28 字段还原时，才引入仅在含 U 挂起项时生效的可选版本扩展，且保存过程不得修改对局。本次未改存档格式。

## 4　第一层验收　确定性合同与运行预算

以下均为**候选实现必须新增或复用的验证**。受控摆盘可以固定根、选中的合法候选和一次战斗干预，自然对局保留策略选择。现行 CTest 注册见 `cmake/Tests.cmake:116–119,129–131`。性能时限是规定环境上的硬门槛，记录原始时间分布。它与纯函数相等性使用不同的证据。

### 4.1　必须从同根分叉的执行测试

拟设 `surge_post_settlement_matched_pair`。采用 7×5 不环绕六角棋盘，坐标按 `row*7+col`。接应步兵 $e$ 在 (1,2)=15，前锋 $v$ 在接近格 (2,2)=16，敌城 $T$ 在 (3,2)=17，侧向突破格 $B$ 在 (2,1)=9，预备炮 $p$ 在 (3,0)=3，距城两格。用 `HexGrid::neighbors/distance` 断言几何。该受控夹具给普通地面单步成本 2，$e$ 剩余 MP=4，$v$ 能从 16 移到 9 并在邻城攻击。给四个角色稳定且不同的 ID，同一有效战区指令；令目标为可夺的普通城，另存敌方有效单位/据点，防止一击触发终局。关闭此夹具无关的生产与事件机会。可见性、主权、地形、攻击资格与增援身份都在夹具前置断言中证明。

**共同前缀。** 保存完整根 $R_0$ 的逻辑状态与序列化摘要，含调度、国家、HQ、三路 RNG、提交队列。证明 `can_complete_second_echelon_entry(forecast)` 给出依赖 `defender cleared / 16 vacated` 的 `15→16→17`，此时 `settled` 不能向敌城发出 $e$ 的移动。用真实候选生成/合法性入口和测试用确定性候选选择，将可行方案经 `commit_theater_joint_candidate` 提交。在专用执行夹具中可钉住该**可行候选/种子**来检验其消费者；不得绕过 `plan_ai_action`、提交或战斗/移动结算。取得共同 `p` 动作（若本子例配置）及 $v:16\to9$ 的成功结算，再到同一个待结算的 `v:9→17` 攻击。此刻两份拷贝的敌 HP、城防、单位 ID、位置、队列及三 RNG 状态字节相同。

**唯一外生变量。** 在该次 `settle_ai_command` 的战斗随机输入处分叉。离线夹具制作时，从这一个待击局面的独立副本、使用相同命令种类（含实际是否 steady）与真实 `execute_attack`，在预定有序区间如 `1..4096` 中分别取首个“守军清除、前锋存活”和“守军存活、前锋存活”的战斗 RNG 状态。将共同根摘要、攻击前 HP/命令、两状态和实测结果固化为夹具常量。两种结果没有同时出现则夹具构造失败。回归测试只在攻击结算边界替换这一输入，不在两臂分别改守军 HP、地形、前锋动作、初始信息集或平台/战略随机流。真实伤害、反击与各自依法消费的 RNG 是干预后果。独立裁判用同一分支的命令与 RNG 直接结算核对；不把两个结果不同的战斗强求为同一末态。`attack_action.cpp:88–101,130–143,192–197`。

|分支|通过判定|
|---|---|
|A　守军清除、前锋已离开 16|attack 的真实结果确认守军清除，`T.unit` 为空，16 实际空出，$v$ 在 9，$e$ 仍在 15 且有 4 MP。下一个 `advance_ai_tick` 从新局面验证接应，允许 $e$ 入城。夹具使该接应成为唯一有效的既定接应落子，经 `submitted→settle` 验 `MovementStatus::applied`、`path=[15,16,17]`、最终身份/城权/行动力、预算/出发记录与各自裁判相等。重复 settle 不得重复收税、记功、占领或行动。|
|B　守军幸存|同一前缀、同一攻击已结算，16 仍确实空着，17 仍为同一敌军。再次 tick 必须拒绝按旧预测向 17 移动，也不能穿过 17 去后格。本子例可让其他接应落点不可用。对照独立的不含该接应提案的合法重规划/停手，检查 $e$ 的身份、HP/MP、位置、城权、其他预备队、资源、HQ、指令、队列与各随机流。拒绝本身只退休对应的临时意图；正常战斗已经造成的变化要保留。若普通 AI 另有合法攻击或等待，单列其结算，不当作接应成功。|
|A′　前锋自己占城|另一个同根成功/幸存对子使用可 Blitz 骑兵作 $v$，令其在 16 原地攻击。成功臂须**先**实际结算击杀、确认仍有机动，再经一条真实移动 `16→17`。此时 17 归 $v$，$e$ 只可改选已空且紧邻 17 的 16 等合法屏护格。夹具只开放 16 作屏护，验证 `15→16`、17 的占领者仍是 $v$、无二次夺城。幸存臂无 Blitz 空位，也不触发绑定屏护。另将合法屏护堵死，应允许依法停止。|
|执行窗口与重载|上述对子各走一次正常的排队/结算入口和一次即时入口。排队模式在已提交未结算时再 tick，检查不重复规划、不预写结果；在待攻击、待接应移动两处分别存/读并重放。同一已提交接应如源格换成别的同国 ID、目标再占、MP 用尽、命令改派或出现提示，检验 guard 在权威提交点拦截或按调度等待，不由替身继承。拒绝前后的快照从**该次**尝试取样。|

另设 `surge_guarded_path_rechecks_all_edges`。在 15→16→17 的预测后，保留一个未被列作“已清除”的敌阻，或让前锋停留在标记为必空的格上。即使末格空着，本次 U 见证也过不了。对没有该腾空前提的普通行军，用有通行权友军中间格做正对照。既有 `tests/ai_execution_test.cpp:194–253,349–392` 已覆盖排队、同单位后继和替身，本对子须覆盖**不同身份**的预测接应。既有 `tests/oep_tactics_test.cpp:232–260` 的局部执行助手不能替代此端到端测试。

### 4.2　其余硬断言及独立预期

|拟设/复用测试|夹具、独立预期及失败条件|
|---|---|
|`operators_off_frozen_replay`|同初档/内容 ID、席位、策略配置、种子、观察窗口、序列化 generation/viewport，双进程分别运行身份绑定的 `2a4c919` 与候选 00。比每 tick 的计划、命令、身份/路径与 settled 结果、合法等待/换国、所有三路 RNG 状态、最终存档字节及冻结 schema 的命令/回放文件。两端使用同一记录格式并逐字节比对既有输出，新探针另路输出，不通过丢弃不等的权威字段制造一致。重复跑及中途存读后同样相等。另在相同 U 下比较 `λ=0` 与完全绕过 G。单席外第三方的同一输入应有同一有效配置与输出。应把耗时单列；不得用指针、C++ struct padding 或新版日志额外列冒充游戏字节差。|
|`operator_queries_are_pure`、`hidden_swap`|在 00/10/01/11 上用同根重复调用 build/query/候选模拟/OEP/联合搜索。比较调用前后 `BattleRandom::state()`、`PlatformRandom::State{words,rear}`、`StrategyRandom::state()` 及权威局面。置换相同信息集下的暗敌类别、HP、位置/消失、暗海 guest 标记、暗工事与无关身份计数器，应得到相同可观测势表、可行候选、根槽排序、G 分子、条件 U 证书、首个计划。可见敌移入通路作敏感性正控。真实攻击/换回合本来会抽数，按相同命令的权威 oracle 比对。参照 `tests/oep_tactics_test.cpp:1017–1044` 与 `tests/theater_belief_ismcts_test.cpp:498–508`。|
|`g_directed_field_and_bounds`|小图用独立枚举所有简单路径或 Bellman–Ford 求最小整数成本。反转边方向、同向加桥/毁桥、已知工事、已见守军、不同后验质量/熵分别对照。一个回路、两个不连通分量、无目标、缺失后验、截断簇、恰 96 格和 8 个根槽。分别压入 `INT_MIN/INT_MAX` 成本、极大后验、边掩码、无效索引、非有限权重，验证确定性旁路/饱和，无越界/溢出/NaN/Inf。独立抄算 ΣP 与防御质量，能识别概率被乘两次。UBSan 候选必须覆盖实际参与计算的路径。|
|`g_closed_walk_and_depth`|同一势表上，长为 0、1、2、3 的等待/往返、任意多段拼接到原端点，各根槽之和精确为 0。受控死者的贡献为 `−λwΦ(root)`，死亡后继续评估不反弹。第三层追加已行动友军不入和。分别喂 `s1`、有/无对手响应的 `s2/s3`，含 `ply3_gain=0`、重复深化、flex 关闭，断言使用实际末状态且只加一次 G。负势折扣反例 +1.9、正势变深偏差 1.71 用有理数对照。|
|`g_candidate_pair_dominance`|同一根造两条完整基因组，固定动作/次序、搜索预算和后验，按各自真实 $H_i$ 保存端点，分别算冻结 `V_base` 与独立 64 位公式。枚举小簇的动作排列/合法终态，在 8 人簇覆盖多单位同时推进、不同阵亡集合、异权和三层追加。断言实际差 ≤ 成对包络，基础严格优势越界时排名不变，等号只检查数学允许的结果。数值 oracle 取 $a=(2,1,1,1,1,1,1,0)$，各根 $P=512$、$\lambda=6$。两叶 $P_1=(1024,\dagger,1024,1024,1024,1024,1024,1024)$，$P_2=(\dagger,1024,0,0,0,0,0,1024)$，得 $+2.25,-2.25$，成对绝对差 4.5≤6。基础第二臂领先 7 时仍胜，领先 4 时允许翻转。这个数值子例与真实基因组子例各自断言。|
|`g_material_vs_paid_sacrifice`|同根一对允许全队接近但免费丢失无遮炮，另一对牺牲前卫后确实夺取高价值目标或保住高价值军团。用完整基础评估记录材料、目标、暴露、反夺和实际深度。独立确认第一对安全方案的基础差与第二对有偿牺牲的基础差都严格超过各自界，再验各自排序。用无收益牺牲作为负控。原炮兵保全与两回合攻城夹具见 `tests/oep_tactics_test.cpp:580–697,698–774`。|
|`u_shot_is_not_entry`、`u_move_budget_edges`|分别构造 $d=2$ 在射程但被不可通行边隔开的炮、海舰对干岸城、固守不动单位、`source==landing` 以及邻接友占。直接断言基线射击/原地路线可给 `{1,{source}}` 的适用子例，U 的物理证书失败。加能越桥的步兵和**确实能走到**的机动炮作正控。覆盖 ETA 1/2/99、当前 MP 耗尽但目录 MP>0、首步超费可达但不可续走、跨无桥河后的余量、有桥后可连续行军、工事耐久 29/30/69/70、海阻、运输换域、友军可通过不能落于其格、邻敌可合法走和恐慌不可走。打印路径及拒因。|
|`u_sovereignty_and_conflicts`|同一候选内两个指令争同一真实 ID，现役他区承诺与新提案争人，p/v/e 身份重复，盟军客驻、玩家战区、已改派、他区已承诺、步兵可达但已耗尽、幸存前锋尚未腾空。逐一拒绝 U 见证，原普通候选和所属者资源保持一致；去掉唯一人为冲突后见证恢复。正对照检验互斥的两个候选可以分别假设使用同一人，未选候选的私有选择不能占住资源。跨区合法调动和多支不同预备队仍可并存。`tests/theater_joint_tree_test.cpp:117–228`。|
|`u_direct_capture_without_artillery`|敌方无驻军、无有效工事的邻城，唯一可用己方单位是当回合能进入的步兵，完全没有炮、前置攻击或第二个合格预备队。U 开关两臂均保留直接 `move_only`。在此受控唯一收益局面经普通生产入口与结算实现占领，检查 ID/所有权/步数，Surge 合格数为 0。再用有敌但可被单次合法机会攻击清除的局面验证“无炮也有突破候选”。另造存在可用火炮但直接占空城更优的局面，检验种子不能淘汰普通直取。|
|`zero_heap_in_operator_rollout`|先建表、缓存和预留诊断，再包围 `simulate_ply1_genome`、二层、三层和候选重评分的热段计分配。每段新增/总动态分配都为 0。正控在计数器作用域显式分配验证计数器有效。记录 `sizeof`、栈高水位、每根建表次数（至多一次）、查表次数与实际三层参与数；不得拿全旁路样本作性能证据。|

### 4.3　重放、迷雾和时间门禁

- **全回合迷雾。** 固定 33 个 `fog-turn-audit` 案例、原始存档摘要、席位、查验至首次可见边界和各 control。历史 `E/final-v34-eval/fog_audit_summary.json` 是独立的 `2a4c919` 收据，主机 SHA-256 为 `50a0dd31c09c0f3bb2acec2b311edda46ce9200014b31e6f7972690506fcdc6f`。其中 3 个 compare，加 6 组各 4 个隐藏扰动与 1 个可见正控，共 33/33，隐藏泄漏 0，正控检出 6/6。候选至少逐臂复核同清单，记录作用席、实际 G/U 暴露和相同前缀；正控**应该**发现可见事实改变，不能算作泄漏。比较结束前须确有规划/结算，零可比 tick 报未覆盖。当前 `tools/playthrough.cpp:2137–2146,2245,2457–2460` 的 CLI 没有新掩码入口，施工时将已解析试验定义传到同一审计内核，再收取候选自己的 33/33 收据。
- **联合树时限。** 现行 `tests/theater_belief_ismcts_test.cpp:584–585,640–665` 用 216×108、1,000 单位、96 节点，至少 40 份消失接触，固定核/预热 16 次、实测 20 次。排序样本用 `((n−1)*95)/100` 的整数下标，必须 `p95 < 15.0 ms`，同时有真实选择、确定化与树扩展。复用同一协议，并增加能实际探测、采用/拒绝 U 的负载组。
- **OEP 时限与收益口径。** `tests/oep_tactics_test.cpp:848–850,900–975,975–985` 用 A3N 开/关交替计时 7 对、每块 3 次 sweep，以配对速度比 `no_A3N/A3N` 的中位数验 **≥2.0×**。9 次扫描单列 all 与 pivotal 的 `n*95/100` 下标，两者 **p95 <1.0 ms**。速度比是同一候选的 A3N 相对未抽象搜索。除保留原夹具外，增加带真实目标、$I_0$ 和三角色的一组，用相同预算、相同归类协议验证两种 p95 与速度比。单列 G 建表、U 物理查询、每根 U 种子/节点命中数，确认新增工作算入计时。
- **证据绑定。** 固定编译选项、优化级、CPU/亲和性、时钟协议、内容包和试验顺序，隔离并行负载。保留原始样本与比较程序，精确 SHA 对应候选源码/EXE/输入/输出。UBSan 和耗时分别用合适构建；不可缩减有资格样本或降低节点数换过线。本轮还用独立有理数计算核对了 $+1.9$、$1.71$、8 槽实例的 $4.5$。以三槽权重 (2,1,1)、每槽四种端态（死亡、活且势为 0、1/2、1）穷举 4,096 个有序候选端点对，均符合 §2.3 的界。六角夹具的相邻关系与炮距也已离线复算。以上 C++ 测试、重放、33 项审计与性能门禁均待新候选实测。

## 5　第二层观测　Stage 0 的因果辨别

先复核 §1.2 的旧盘。定点捕获两类根：乌尔姆的同一席攻城、威尼斯的奥方调令与多席进攻。由实际 step 和身份回放到**选择之前**，保存根状态/三 RNG 摘要、国家、回合、战区、可见性及后验、有效指令与地形边。缺少可重建根时，该段只报告事件史。并行观测台收据的相应入口为 `E/wave57-ablation-observatory-design/Stage0-Historical-Replay-Audit.md:12–30,60–89`，本次定位版本 SHA-256 为 `604bad77142e99e303d4eb36a40de1c19269acb84845d29f8d3c0d0c9b515881`。本规格的两城事实直接来自 P 的行动和城权账。

### 5.1　一次机会对应哪些数据

|观察时点|最小字段与口径|
|---|---|
|国家评审|`game,seed,seat,round,review,candidate_id,chosen,directive_key,target,mission,assigned_ids`。同列记录候选生成/不可行/去重/预算截断/入选。分清本国改派、敌方预测和谁实际行动。标准地形分类从真实入边与 SCSA 几何读出，城市名只作索引。|
|OEP 根与叶|`root_digest,info_set_hash,cluster_tiles,root_slots,mask_requested,mask_effective,actual_owner,skip_reason`。对同一完整基因组记基因内容和 signature、阶段掩码、$H$、$V_1,\Delta_2,G_3,V_{\rm base}$、根/叶槽及死亡位、三项路径成本、势差分子/分母、$\lambda$、成对界、前两名排序与最终首手。signature 冲突时按实际基因区分。缓存/旁路、被动收到指令和 OEP 实际返回分别记账。|
|条件预测|`intent_id,review,prep_id?,vanguard_id,echelon_id,source,target,approach,landing_kind,path_if_clear,eta_if_clear,required_vacates,eligibility_reason`。分别统计“产生机会→物理合格→进入候选→被选→种子实际进入种群”。路径只到火力位置单列为 `fire_support`。|
|落子与结果|`round,step,acting_seat,unit_id,submitted,settled,actual_path,settled_defender,settled_vanguard,guard_outcome,landed_tile,owner_before/after,screened_id`。兑现须有真实清除/腾空、该 ID 的 accepted move 及同一目标的实际占领或相邻屏护；记录夺后持续控制、敌反夺、伤亡/火力/城防损耗及资源机会成本。无合格机会、触发但未选、预测失败、失败后合法改策、数据缺失各用独立状态。|

历史 `commands.tsv` 同时出现文字 `move/attack` 和数码 `1/3`，枚举依据见 `ai_execution.hpp:15–25`。以单位行动的 `step+seat+unit_id+source+target` 去重，关联城市易手 step。`joint-command-results.tsv` 没有 step 时，用同轮 ID、命令、起讫、路径和行动顺序匹配到唯一实际行动；多义关联保留未知，不能用多条 forecast ID 凑出多次移动。`national-decisions.tsv` 的 chosen 行只给出评审时点和意向，不能据此推出某步为何由 OEP 选择。根诊断使用旁路观察器或调用后导出固定记录，确认装/卸观察器重放字节相同。

### 5.2　干预、分母与放弃条件

1. **同根两种问题。** 先将相同根、相同可见性、相同动作池和完整候选基因组固定，分别计算 G=0/1。固定 $H$ 验纯估值差，再恢复各自柔性 $H$ 检查深度/剪枝贡献。另让完整搜索在四臂自由采样，观察形成哪些新基因组和首手；后者包含种群选择造成的效应。U 的定点比较固定原来动作可行性，另记所提 COA、额外种子与它们是否进入真实决策。
2. **配对矩阵。** 同一候选二进制、地图、初档、另一侧策略、席位、游戏种子和其他所有研究开关，跑 (G,U)=00、10、01、11。主矩阵固定 `seat-ablate-flex-horizon` 的有效状态，另设开/关分层。新开关提议以 `seat-v35-operators=S:00/10/01/11` 表示四种可取值（每次只填一个，如 `seat-v35-operators=0:10`）。解析后读回每席掩码，使用有歧义或冲突的席定义时报错。拟在 `AiResearchAblation` 内增加独立的正向 `operator_trial{seat,mask}`，复用 `applies_to` 的席位判定语义。不得为启用 G/U 改写旧 `only_country`，以免让已有全局 `disable_*` 意外缩为单席。研究默认 00，其他席保持原配置。现行入口是 `tools/duel_record.hpp:50–67,76–81,269–278`；既有 `seat-ablate-oep-tactics` 和 `seat-ablate-flex-horizon` 均不能充当 G 或 U。
3. **机会窗口。** 在共同根上预登记河/桥入边、山口/通路宽度、指令、实际有资格的己方行动窗及可替代合法推进。以同一把不进入 AI 的公开地形路程度量各臂的净接近；不能在 G 组拿其自选势分自证。连续至少两个同任务的合格己方窗口无接近、无实质火力/耐久/目标收益，记作“疑似迟滞”供回看。敌反攻、资格/视野丧失、恢复补给、撤退、回合截尾及换令单列。分母同时报所有预登记根、实际合格根、已提交和已结算。不同臂分化后的机会率可描述机制；不能仅按“U 最终触发”的赛后子集估总效应。
4. **指标。** 记录同根改选率、叶分改善是否转化成实际接近、每个合格行动窗进展、无效往返长度、推进伤亡、无遮炮暴露、目标控制/反夺、指令变更及守军/支援机会损失。U 报 `实到数/所选承诺数` 与 `实到数/全部机会数`，按夺城/屏护、前置失败/主动放弃分列。缺表、零分母或冲突身份记 `null+reason`。各自然盘按相同观察窗或右删失比较。已知两城主要用于解释，不能当未见验证集。
5. **判定。** 对每个可比 seed/席位计算 $Y_{10}-Y_{00}$、$Y_{01}-Y_{00}$、$Y_{11}-Y_{01}$、$Y_{11}-Y_{10}$ 及交互 $Y_{11}-Y_{10}-Y_{01}+Y_{00}$。同种子的席/时窗相关，按 seed 成组给配对区间与逐盘方向，同时保留多席夺城的实际行动国。预先登记最小有意义改进、允许的伤亡/后续控制代价与留出种子，再揭盲。若基础 OEP 已稳定解决某走廊、有机会而同根评分未改善真实落子，或收益仅来自更高暴露/已改派战区，则可拒绝该走廊的短视解释，将 $\lambda$ 收至 0 或把 G 限缩到有支持的地形/任务。区间仍宽或没有候选机会时报告证据不足。U 若只增加预测次数、持续无法兑现或挤压直取，应缩小其生成域或停用。**自然局中任何固定攻城次序、固定回合战果或指标方向均不构成第一层门禁。**

## 6　施工边界与合入顺序

下表文件均为拟设，名称用于定位职责。新增规则翻译单元必须 **<1,000 行**；既有规则文件不得突破 **≤1,000 行**。只在原入口加入声明、接线和能够独立验证的公共规则适配，不把算法主体追加进 968 行的情报单元。新测试同样拆出文件，避免继续增肥现有性能夹具。

|新单元|负责内容|接入位置|
|---|---|---|
|`src/rules/ai_oep_wavefront.cpp`|认知取样、有向整数波前、冻结表、根槽终值、64 位有理比较键。|私有声明及固定成员入 `ai_oep_internal.hpp`。构簇后建一次，`ai_oep_rollout.cpp` 交出实际叶槽，`ai_oep_tactics.cpp` 的初始化、锦标赛和重排消费同一比较语义。|
|`src/rules/theater_surge_entry.cpp`|身份/域/指令合同、受限占用覆盖、一回合物理见证、条件与已结算两种类型。|与 `movement.cpp` 共用细粒度入边与可见移动语义。封装在私有头声明，固定路径视图供 OEP，权威执行点从现场重算。|
|`src/rules/theater_joint_surge.cpp`|找前锋/火力/独立预备队，构造可选提案、验证完整承诺并导出有类型的意图。|`theater_joint_candidates.cpp`、`theater_joint_tree.cpp` 只接线。前向模型与 ISMCTS 读取该候选实际承诺，保留预算与候选去重。|
|`src/rules/ai_oep_surge.cpp`|向单位动作表提供条件占领/屏护，在一个有界名额建立偏序种子，按模拟前缀复核整条物理路径。|由 `ai_oep_portfolio.cpp`、`ai_oep_search.cpp` 和 `ai_oep_tactics.cpp` 调用。簇外角色不得冒充簇内 OEP 槽。|
|`src/rules/ai_surge_execution.cpp`|验证/退休已选意图与单条 guard、已夺城后的屏护解析、给移动权威消费者提供现场约束。|覆盖 `ai_plan.cpp` 各生产入口、`ai_execution.cpp` 的即时与挂起路径及同版本保存恢复。所有战果仍由既有攻击/移动事务写入。|

1. **先立对照。** 冻结 golden、当前测试版本、G/U 有效掩码语义、第一层夹具和 Stage 0 输入。将“开关存在但从未进入真实调用点”作为覆盖缺失记录。
2. **独立接通。** 先在同根叶子完成 G 的表与分差，独立接通 U 的物理查询、联合承诺、战术种子与结算复核。将私有 TU 列入 `CMakeLists.txt:59–81` 所在的 rules 源清单；新增独立测试注册到 `cmake/Tests.cmake` 的同类目标。G/U 专有状态只进入实际消费它的缓存；根局部表按调用生命周期销毁，作用席、有效标志或指令改变不能复用旧角色/评分。
3. **放行与判读。** 精确候选先通过第一层，再报告四臂与留出样本的实际暴露、差值、区间及失败案例。可合入的算法实现、默认是否启用以及自然对局是否受益分别记录。规则源码、并行工具/文档、回放和既有存档在本次蓝图编写中只作读取。

## 附录　规则目录逐文件行数

以下由 `Path.read_bytes().count(b"\n")` 枚举 `R/src/rules/` 生成，和 `wc -l` 口径相同。每份文件均有终止换行。132 个文件中 67 个 `.cpp`、64 个 `.hpp`、1 个 `.inl`，超限 0。最大值 `theater_joint_intel.cpp` 为 968 行，距现行上限只余 32 行。另外 `theater_forward_state.cpp` 为 938 行，`theater_joint_tree.cpp` 为 936 行。表内并排三列仅为查找方便。

|文件|行|文件|行|文件|行|
|---|---:|---|---:|---|---:|
|`ai_allegiance.hpp`|75|`battle_turn.cpp`|199|`movement_action.hpp`|73|
|`ai_coastal.cpp`|351|`battle_turn.hpp`|51|`ordnance.hpp`|55|
|`ai_coastal.hpp`|30|`calibrated_combat_model.cpp`|158|`platform_random.cpp`|36|
|`ai_combat_forecast.cpp`|384|`calibrated_combat_model.hpp`|136|`platform_random.hpp`|26|
|`ai_combat_forecast.hpp`|34|`calibrated_combat_weights.inl`|401|`reform.hpp`|30|
|`ai_engagement.cpp`|467|`card_action.cpp`|174|`resources.hpp`|13|
|`ai_engagement.hpp`|17|`card_action.hpp`|29|`steady_attack.cpp`|96|
|`ai_execution.cpp`|514|`cards.cpp`|71|`steady_attack.hpp`|22|
|`ai_execution.hpp`|82|`cards.hpp`|20|`strategy_random.cpp`|75|
|`ai_front.cpp`|654|`city_simulation.cpp`|211|`strategy_random.hpp`|39|
|`ai_front.hpp`|28|`city_simulation.hpp`|36|`territory.cpp`|56|
|`ai_front_economy.cpp`|487|`combat_inputs.cpp`|435|`territory.hpp`|19|
|`ai_garrison.cpp`|214|`combat_inputs.hpp`|572|`theater_belief.cpp`|509|
|`ai_garrison.hpp`|27|`commander_assignment.cpp`|175|`theater_belief.hpp`|206|
|`ai_influence.cpp`|670|`commander_assignment.hpp`|35|`theater_belief_internal.hpp`|140|
|`ai_influence.hpp`|71|`commander_progression.cpp`|165|`theater_belief_propagation.cpp`|563|
|`ai_oep_cluster.cpp`|571|`commander_progression.hpp`|29|`theater_diplomacy.cpp`|923|
|`ai_oep_internal.hpp`|459|`commander_quote.cpp`|50|`theater_diplomacy.hpp`|32|
|`ai_oep_portfolio.cpp`|622|`commander_quote.hpp`|22|`theater_forward_internal.hpp`|21|
|`ai_oep_rollout.cpp`|800|`commander_synergy.cpp`|479|`theater_forward_model.cpp`|686|
|`ai_oep_scan.cpp`|524|`commander_synergy.hpp`|41|`theater_forward_model.hpp`|188|
|`ai_oep_search.cpp`|473|`country_turn.cpp`|350|`theater_forward_state.cpp`|938|
|`ai_oep_sim.cpp`|698|`country_turn.hpp`|33|`theater_ismcts.cpp`|677|
|`ai_oep_tactics.cpp`|416|`damage.cpp`|99|`theater_ismcts.hpp`|132|
|`ai_oep_tactics.hpp`|108|`damage.hpp`|75|`theater_joint_candidates.cpp`|409|
|`ai_plan.cpp`|716|`damage_formula.cpp`|51|`theater_joint_intel.cpp`|968|
|`ai_plan.hpp`|27|`damage_formula.hpp`|15|`theater_joint_internal.hpp`|120|
|`ai_production.cpp`|68|`field_supply.cpp`|339|`theater_joint_tree.cpp`|936|
|`ai_production.hpp`|27|`field_supply.hpp`|24|`theater_joint_tree.hpp`|155|
|`ai_production_plan.cpp`|407|`fire.cpp`|97|`theater_reachability.hpp`|781|
|`ai_production_plan.hpp`|25|`fire.hpp`|25|`theater_scsa.cpp`|511|
|`ai_strategy.cpp`|589|`fortification_mechanics.cpp`|135|`theater_scsa.hpp`|261|
|`ai_strategy.hpp`|31|`fortification_mechanics.hpp`|36|`theater_scsa_geometry.cpp`|848|
|`ai_tactics.cpp`|331|`headquarters.cpp`|40|`theater_visibility.cpp`|266|
|`ai_tactics.hpp`|57|`headquarters.hpp`|19|`tile_damage.cpp`|125|
|`attack_action.cpp`|312|`hex_grid.cpp`|85|`tile_damage.hpp`|37|
|`attack_action.hpp`|50|`hex_grid.hpp`|23|`trade.cpp`|75|
|`attack_targets.cpp`|87|`item_action.cpp`|37|`trade.hpp`|21|
|`attack_targets.hpp`|24|`item_action.hpp`|9|`trigger_effect.cpp`|36|
|`battle_mode.hpp`|55|`morale.cpp`|158|`trigger_effect.hpp`|12|
|`battle_outcome.cpp`|280|`morale.hpp`|29|`unit_progression.cpp`|80|
|`battle_outcome.hpp`|109|`movement.cpp`|224|`unit_progression.hpp`|30|
|`battle_random.cpp`|33|`movement.hpp`|60|`unit_turn.cpp`|177|
|`battle_random.hpp`|27|`movement_action.cpp`|413|`unit_turn.hpp`|30|
