# 《1805》全球征服 V3.5 算子消融与双层观测台规格

**交付范围**　2026-11-29。本文是面向规则、Headless 和离线评估维护者的实施规格。引擎合入由可复现的规则反例、同候选回放和受控性能预算决定。玩法研究发布各实验臂的分布、机会数和具体对局入口。两者分别出具结果，研究报告的指标、排名和告警均不进入合入表达式。

**同一开局的三臂对照。** Wave 21 法国、种子 1823、18 回合的三个实验臂起始存档 SHA-256 均为 `982800e25d5f54295c34de9977cba338fde99e351ddbd9a3483d5edf468ff52a`，三次回放均匹配。只恢复联合树后，期末城数从 23 到 32。再恢复 OEP 后，城数从 32 到 25，期间夺城数反而从 7 到 8。若要求每加一颗算子就多保一城，这个测试会把一次可复现的策略取舍判成错误。这里仅有一个种子。原始字段见 `wave21_unseen_eval_summary.json#/runs/0..2` 及三个 `skill_s1823_*/experiment.tsv`。

### §0　取证坐标

|材料|定位与用途|
|---|---|
|仓库根 R|`C:\Users\Xy172\Documents\Codex\2026-11-10\4-c-v0-1-owner-2026-2\outputs\ew4-rebuild`。下文 `src/`、`tests/`、`tools/`、`docs/` 相对 R。复核时 HEAD 为 `f584964e7d15e2f752ef05d4c8a27592f0ce74f6`，另有 Wave 60 并行工作树。Python 读取 Wave 21 独立审计 `src21.tar` 的提交注记与源文件，和工作树逐路径比较。`src/` 均为 201 个文件，按仓库 LF 约定内容全部一致，原始字节有 23 个仅差行尾。`CMakeLists.txt` 原始字节相同。|
|研究根 E|`D:\Codex-EW4\20261110\v34-paper-research`。历史结果来自 `E/wave21-unseen-eval/wave21_unseen_eval_summary.json`，SHA-256 `a9e470d0f2a7788e84300c55cc0713025273aeae86c1a17e62739097f44e3e6f`。其中 `code_commit=2a4c9194eedcd65cb71652c3d87d903a5a206b9d`、`git_dirty=false`、主机 EXE `5c3411c504ec29d6f1d5c32ba13f06186eaa35fc0b43512fe099b3a414801981`。|
|剧本与身份|九个 unseen 对局的 `experiment.tsv` 均为 `world1805-theater.btl`、enhanced/enhanced、steady、domination。独立包 `E/wave21-contract-audit-scratch/independent-r1/assets/world1805-theater.btl` 与配对语料中的战区图实读 SHA-256 同为 `567d4dd71a561bf2cf1f1d8b9d8f89ffb19cdc21538b1d61f3bf010ba50db3f9`。|
|历史配对库 P|`D:\Codex-EW4\20261110\paired-ai-strength-20261127-161208-537`。296 局含 `runs/` 下 282 个统一模式观测、6 个霸权对局，以及 `role-swap/` 下 8 个交换对照。核心为 FRA/GBR/AUS × 1841..1848 共 24 个席位–种子配组 × 8 个 D×J×O 掩码 = 192 局。另有 6 个已与原盘复核的单位身份追踪盘，作为同轨证据。`plan.json` 的主机摘要与实读 `inputs/ew4-playthrough.exe` 均为 `5c3411c504ec29d6f1d5c32ba13f06186eaa35fc0b43512fe099b3a414801981`。双案坐标与历史分布见 [Stage-0 旧实盘复核](./Stage0-Historical-Replay-Audit.md)。|
|治理与所有权|`docs/THEATER-COMMAND-V3.2.md` §4.1、§11.3，`docs/DECISIONS.md` D021–D023，`docs/PAPER-DRIVEN-DESIGN-V27.md` §七。D021 保护玩家战区，D023 保留客军指挥权与东道国城税。|
|两个评估入口|`tools/world_endgame.py:120–124` 分派到 `tools/endgame_core/observatory_and_synth.py::compute_observatory_diff`，本次读取的 v1 函数在 205–271 行。历史九维入口在 `E/v34_gameplay_eval.py`，`_ensure_v34_eval_path` 可选择副本。重评须绑定 `--repo-tools`、实际模块摘要及数据快照。|

`E/final-v34-eval/report/v34_9dim_gameplay_report.md` 本次读回仍列 38/9/1。Wave 56–59 是评估器对残缺输入的历史反例；本规格引用各次独立签收的具体输入和输出。Wave 60 的 Python 修复另行推进。

可直接复核冻结时期的原始结果及独立记录。[Wave 21 汇总](../wave21-unseen-eval/wave21_unseen_eval_summary.json) · [R121 剖面](../wave21-unseen-eval/profile_r121.tsv) · [独立审计记录](../wave21-contract-audit-scratch/independent-r1/EW4-V34-Wave21-signoff.md) · [九维逐项账本](../final-v34-eval/report/v34_9dim_gameplay_report.md)

## 1　哪些失败可以阻断合入

### 1.1　引擎、回放和运行预算的独立凭据

|契约|输入、独立判据与历史覆盖|处理|
|---|---|---|
|真实移动、战斗和回合|`movement.cpp::movement_entry_cost/query_movement`、`movement_action.cpp::execute_movement`、`attack_action.cpp::execute_attack`、`ai_execution.cpp::settle_ai_command`，均在 `src/rules/`。按预算、地形、有向入边、河桥、占格、外交与行动状态生成并执行命令。越权、不可达、状态过期或资源不足应拒绝并保持原状态。命中、反击、伤亡、士气、夺城和合法刷新按相同输入及 RNG 结算一次。敌我占格、通行权和 `fortification_movement_penalty` 各自按规则计入路径。V27 的 ZOC 和「一移一动」落到这些实际限制与规则允许的刷新分支，不增设全图邻敌禁走或一刀切次数。|保留 `tests/movement_test.cpp`、`movement_action_test.cpp`、`attack_action_test.cpp`、`morale_test.cpp`、`battle_turn_test.cpp`、`ai_execution_test.cpp`、`save_game_test.cpp`，入口 `cmake/Tests.cmake`。Wave 21 该配置 CTest 99/99、92.84 秒，十套 Python 另计。数字标记样本与配置。|
|预测与合法性|`theater_reachability.hpp::ReachabilityCache` 的 `route/route_attack/route_threat/route_virtual` 区分占格、射程和威胁。相同可见信息与同一移动语义下，逐回合调用权威移动搜索比较 ETA、可达端点及每段路径，进攻射界与自身可占终点分别检查。真实提交重新校验未侦获阻挡。均匀快路径遇变代价、无桥河、定向海边、运输/指挥官或容量约束时要与精确分支一致。|`tests/theater_belief_ismcts_test.cpp` §14(o) 及 `E/wave21-contract-audit-scratch/independent-r1/EW4-V34-Wave21-signoff.md`。历史移动上限 4,000 节点，极值板 102,384 次预测比较。有向海边只准正向时，反向路线必须被拒。|
|四层迷雾零泄漏|`tools/playthrough.cpp:2137–2461` 的 `fog-turn-audit` 在同可见集、同记忆、同 RNG 下变更不可见敌人、记忆对应实体、消失实体或插入走廊阻挡。比较静态候选、摘要、选案、接触表，以及首次揭示前的逐 tick 状态、计划和命令。另含 `--compare` 及可见敌情阳性对照。国家外交、联合树、战区、单位的分层检查还见 `tests/theater_joint_tree_test.cpp::test_v33_r5_cross_layer_fog_stall_rotation_and_historical_dice`。|摘要 `fog_corpus` 为 33/33、泄漏 0、阳性对照 6。`independent-r1/fresh-fog.json` 记 680 个受扰瓦片计数，不代表 680 支隐藏单位。可见正对照失灵、无有效扰动却声称覆盖、揭示前发生分歧，均须查明。揭示后的合法分化记录在案。|
|人机规则对称|`tools/playthrough.cpp:2770–2845` 的 `symmetry-audit` 仅在 `city_industry` 剧本注入 0.25 防御加成，翻转全体 `ai_controlled`，逐个合格占军格比较防御减免。有相邻敌军样本时比较受击后减免、攻击估值和同视野候选，浮点减免容差 `1e-6`。经典图独立验证。|842 格、违规 0。`E/wave21-unseen-eval/empty_sym_check.tsv` 零格虽有四个零也判 FAIL。交换席位的胜率偏差另测，旧报告 `AuditB_seat_bias=PENDING`。|
|三 RNG、存取与原子恢复|`tools/playthrough.cpp::replay_observation` 由 `initial.ew4save` 重演命令和步数，核验实际 AI 命令及 `!has && game==expected`。同构建、资产、开局、调参及命令带应逐步可复现，完整终态及 `BattleRandom/PlatformRandom/StrategyRandom` 逐比特一致。断点前已排队的命令只结算一次。`build_theater_belief_state`、`evaluate_theater_joint_tree`、`plan_oep_tactical_action` 这些承诺无副作用的求解调用及记录探针，前后游戏 RNG 状态也应相同。|历史经典法国 2,190 步、奥地利 2,234 步。九个 16R 和三个 18R 实验均有回放收据。`tests/theater_command_authority.py:55–58` 还比较两个实际保存文件字节。各实验臂只与自己的命令带比对。跨版本比较行为相同仅用于声称等价的重构或探针开关。|
|数值安全|合法目录中的 `INT_MAX` 射程、极大机动、强度、经验和功勋组合必须有界。乘法及距离预算在运算前提升至 64 位，按声明边界夹取/拒绝，确认行动集合和符号合理。`theater_reachability.hpp::outside_march_radius`、`theater_scsa.hpp::add_unit_to_arms`、`commander_synergy.cpp`、`calibrated_combat_model.hpp::CalibratedCombatModel::predict_all` 分别负责路径、聚合、将领和概率推断。|V27 §六记载 30 组射程 UBSan 矩阵零失败及独立 46,656 组将领极值。`E/wave18-contract-audit-scratch/independent-r1/ubsan-results.json` 另含更多调用模式及故意触发的阳性项，不按整表零退出计数。NaN/Inf、概率区间、Cholesky 和确定性另由 `tests/calibrated_combat_model_test.cpp` 验证。|
|隔离微基准|`tests/theater_belief_ismcts_test.cpp::test_1000_unit_performance_budget` 使用 216×108 地图、1,000 单位、96 节点、预热后 20 次，排序取 `floor((n−1)×.95)`，联合树 p95 **<15 ms**。`tests/oep_tactics_test.cpp::test_a3n_asymmetric_tiering_and_speedup` §9 在 30×20 夹具交替配对计速，A3N 加速 **≥2×**，全部/关键单位两组单次调用 p95 均 **<1 ms**。|同编译选项、机器、电源/亲和、无并行负载再判定，记录样本、时钟与校验和。`E/wave21-unseen-eval/profile_r121.tsv` 是独立 R121 实盘剖面，32,400 格/1,119 单位/15 次，联合树 p50 **8.9843**、p95 **12.7896 ms**、校验和 16,485。表中没有 OEP 行。`independent-r1/EW4-V34-Wave21-signoff.md` 的交付版串行夹具实测联合树 p95 6.8678 ms，OEP 两项 0.119/0.156 ms。自然局每回合耗时另入 D 面板。|

**发布接口。** 第一层单独输出按候选、构建选项、资产、夹具指纹绑定的 `pass / fail / unmeasured` 凭据。缺必需证据就保留未验证。受控失败定位到第一次不同的 tick、命令和状态字段。玩法统计缺表只影响相应单元格的可解释性。报告生成器的 schema 或预期计算值算错属于工具缺陷，可阻断该工具的发布。

### 1.2　十个 Python 套件按断言处置

位置均在 `tests/`，入口为各文件的 `main()`。同一脚本可同时产出规则断言和自然样本。迁移时先将受控正例、拒绝例及恢复例接入原硬入口，再将自然轨迹的比较移到观测报告。每次比较保留原命令带供追查。

|脚本与位置|第一层保留或改为受控验证|第二层观察或材料适用范围|
|---|---|---|
|`theater_city_industry.py` 48–57、84–115|法国/海地同价招募，地方/国库扣 60，负担归属、库存→运输→装备链、读档一致。拨款存在时校验实际归属及守恒。|自然下一回合有无拨款、获拨战区与金额。固定开局城市、战区和报价属于此版本资产夹具。|
|`theater_command_authority.py` 44–58|玩家战区与外区权限、委托和归还、越权拒绝、排队攻击结算一次、冷启两个检查点逐字节等价。|海军 ID 8 可以定位固定夹具。自然 AI 恰好走 `13687→14336→14120`、下轮该格换人及具体伤害改作轨迹。用明确队列与合法目标测硬契约。|
|`theater_danube_depth.py` 34–103|同一初态分叉、合法行军保持单位身份、已阻塞出口拒绝、可攻击的敌对目标按同 RNG 独立结算、增援需真实到达。先在固定摆盘提供开/闭出口和合法敌军，校验拒绝无副作用。自然复盘从存档按身份解析目标。|R3 乌尔姆硬守/撤退 **3/263**、R4 因斯布鲁克 **174**、反击 **96→60**、预备队 **26** 于 R3 到达、前锋 **90→17** 是历史输出。源码 85–98 行实判出口被堵、守弱于撤、R4 指定格有敌、反击减员或清除，以及 R3 指定前锋损失 **≥40%** 或清除。固定 `attack 7448 7231` 也能在断言前锁局。时点、优劣、坐标和伤害门槛全部下沉。|
|`theater_diplomacy_and_honors.py` 51–169|同种子方略/存档一致。明示 `aid 1 31 24 8 2` 后按约扣贷、递归期限定额、休战到期、功勋来源和重启幂等。|指定三种子必须分出两类方略、自然外交必须发生补贴，以及自然归因的具体内容。|
|`theater_hegemony_and_presentation.py` 45–119|两种入口标志、固定目标与维持期。`make-hegemony-checkpoint` 已铺好条件后 R2 胜利、继续征服、只授一次桂冠、冷启一致。|自然局首次达成回合、谁获胜、是否继续至统一。固定夹具的 R2 是状态机边界。|
|`theater_joint_slice.py` 65–161|预测与实结分流。actor、id、ETA、宣称跟随的实际路径可核对，分配不重占、玩家战区受权、可行候选、预算耗尽正确回退、冷续一致。用已构造的多选局验证生成能力。|两条自然分支必须改写法/奥评分，英国固定局必须恰遇足够 COA，两种 ply 的指令在自然窗口都必须执行。按提出→接纳→执行→失效的漏斗记录这些率。|
|`theater_map_depth_batch1.py` 33–187|32 开局/19 中心、莱茵与北意锚点、Mainz 桥边、陆路连通性及开局可进入 R2。|固定坐标、标定距离区间、相对原图 ≥4 条变化专属此地图资产版本。地图不变时保留资产回归。自然守桥与否另看分布。|
|`theater_map_depth_batch2.py` 31–179|伊比利亚和东欧城市、加的斯港、合法陆路与开局回合切换。|37 条走廊、坐标相移计数等均随资产版本。无法据此断言会从某个山口进攻。|
|`theater_map_depth_batch3.py` 31–267|32 国目标在界、城市账、海陆连通、朴次茅斯港及多席位开局。|82 条走廊与原图锚点变化是地理固定数据。海峡是否争夺、海外投送多少属于战局。|
|`theater_scenario_matrix.py` 123–416|S01 指定撤退合法。S02/S11 独占预备队、预算回退及玩家权限。S04 给定海路的补给报价。S05 改革成本/授权。S06 同一存档海地未获资助拒购、获资助后扣 100/20 并出现私掠船。S09/10 霸权、续局和荣誉来源。S12 的三 RNG 回放。32 席开局与回合推进。|S01 自然存活/必有指令、S03 三个种子必须分化、S02/S11 具体选案与评分差、S06 次轮相对财富、S07 十回合必孤立、S08 ≥3 种归因、S12 十回合非零易城且无损失连续数 <10。直接给定收入和支出的符号可在结算单测保留。|

`tests/oep_tactics_test.cpp` 的围城、两栖、夹击与 `tests/theater_joint_tree_test.cpp` 的多 COA 夹具也适用这条界线。可在固定状态冻结行动后的骰流和棋盘、合法落点、可选反制、无幽灵部队、SCSA 上限与回退。搜索预算或风格若有意改变，把“必须选择这条固定路线/总能选中大预算的同一 ID”留作该算法版本的诊断。`tests/oep_tactics_test.cpp::test_fog_zero_leakage_zero_rng_and_sovereignty` 与 §9 计时继续阻断。

### 1.3　48 个旧评估项的去向

`E/final-v34-eval/report/v34_9dim_gameplay_report.md` 第二节逐行列出了 48 项，历史汇总 **38 PASS / 9 FAIL / 1 PENDING**。`tools/v34_eval/pipeline.py` 组装 `dim1_to_4.py`、`dim5_and_recovery_helpers.py`、`dim6_recovery.py`、`dim7_replayability.py`、`dim8_to_9.py` 和两份审计模块。下表每行前缀与后缀拼接即原报告 Gate ID。

|前缀|原 Gate ID 后缀|V3.5 放置|
|---|---|---|
|`D1_` 4|ols_slope、spearman_tiers、top_vs_bottom_wr、top_vs_bottom_p|软。报告配对样本、效应和区间，允许技能梯级不单调。|
|`D2_` 3|tactical_entropy、dead_tactic_rate、appropriateness|软。按七类战术、可用机会和局势分层。|
|`D3_` 3|ludii_drama、swing_volatility、surge_coupling|软。增加四个滞后系数，保留旧代理。|
|`D4_` 5|max_no_loss_streak、all_belligerent_idle、min_late_choke、decisive_breakthrough、cityless_countries|软。失城国家也可能存在有合法指挥权的部队。|
|`D5_` 3|cdd_composite、pareto_ratio、no_brainer_rate|软。能否归因于玩家取决于同初态、两条确实不同且合法的玩家行动。|
|`D6_` 4|alpha_rank_max_pi、alpha_rank_min_pi、hodge_nti、blunder_recovery|软。按角色、收益、同回合恢复对照和种子重算。|
|`D7_` 4|focal_city_jaccard、global_city_jaccard、milestone_levenshtein、doctrine_retention|软。区分版本内多样性与同种子跨版本漂移。|
|`D8_` 5|causal_arc_continuity、commander_career_arcs、force_preserved、diplomatic_consequence、veteran_lineages|软。真实事件链接、功勋去重和合法归属各有受控硬测试。|
|`D9_` 4|delegation_offload、human_apt_median、human_apt_p95、hldr|软。委托是否越权仍是硬契约。只在可见的玩家行动窗口统计负担。|
|`AuditA_` 2|fog_zero_leak、fog_all_cases|硬。原生反例、阳性对照和扰动覆盖由 `eval_audit_fog` 核对。|
|`AuditB_` 4|tiles_checked、symmetry_passed、symmetry_violations、seat_bias|前三项硬，由 `eval_audit_symmetry` 对账。seat_bias 为软，原报告无镜像结果。|
|`AuditC_` 4|siege_brier、hold_brier、ece、attrition_rmse|模型留出集软诊断，显示样本与基线。数值推断、概率域、数据身份仍有硬检查。|
|`AuditD_` 3|coverage、bd_separation、archetypes|软。占格和选中精英能回溯到实际 BD 与试验。档案计数算错属于评估工具缺陷。|

35 个玩法项加 8 个统计审计项共 **43 个软项**，另有 **5 个原生契约摘要项**。保留旧版报告及其阈值用于复核历史。新观测入口调用指标生产函数，独立生成报告。旧 `GATES_FAILED`、`D3_surge_coupling ≥0.25`、`D4_cityless_countries ≤0`、`AuditD_coverage ≥0.5` 等结论不接入新合入条件。旧审计 C 的攻城 Brier 为 0.1774 对 0.2804。`E/combat-calibration-v2/post-refit-eval/post_refit_holdout_report.json` 的四种子 4,293 行事后留出另得 0.1950 对 0.3090。两项标明数据集和模型版本。

## 2　观测台的数据通路

### 2.1　兼容入口、单位四阶段与单一指标见证契约

`tools/world_endgame.py --observatory-diff BASE_DIR ... --candidate-dirs CAND_DIR ... --seat S` 目前将 JSON 打到 stdout 并返回 0。`compute_observatory_diff` 对每目录调用 `experience_metrics`，对非空数值给出 `n/mean/median/min/max/stdev`，样本数 1 时旧实现给 stdev 0。`delta_mean/delta_median` 是两组各自汇总之差。只有中位数这一分位点。每侧至少两个目录时还调用 `compute_replayability_metrics` 附两个组内摘要。当前函数没有逐种子配对、p10/p90、W1/JSD，也不观测一次上层命令实际落在哪里。

保留 v1 的 12 个指标及其原定义。`final_cities / seat_city_gains / seat_city_losses` 描述城池，`tactical_entropy / ludii_drama / swing_volatility` 描述战术与张力，`surge_territorial_coupling / decisive_breakthrough_rate / all_belligerent_idle_ratio` 描述攻势与节奏，`delegation_offload_ratio / human_apt_median / high_leverage_decision_ratio` 描述委托与决策。拟在同一 CLI 增加显式 `--observatory-schema v2`、`--cohort-manifest FILE`、`--format json|markdown`。缺省继续输出 v1。v2 先构建一次类型化结果，Markdown 只渲染同一对象，stdout 不混入进度。新开关是本文的接口设计。

|可用输入与源函数|已有能力|v2 应追加的最小记录（拟议）|
|---|---|---|
|`DuelRecord` 的 `experiment.tsv / initial.ew4save / final.ew4save / steps.txt`，`tools/endgame_core/io_and_identity.py::_authoritative_folder_witnesses/_folder_campaign_identity/_same_campaign_observation`|核实剧本、战役种子、焦点席位、步区间及重复前缀。旧格式各表列数不同。|逐 run 原始清单记录二进制、源树、地图/资产、编译参数、评估器哈希、处理掩码及解析后的开关、对手、席位控制器、预算、检查点、观测 horizon、回放凭据和每个台账哈希/完整区间。记录 `campaign_seed` 和 `advisor_seed` 各自来源。|
|`rounds.tsv / cities.tsv / country-turns.tsv / timing.tsv`。`experience.py::experience_metrics`|国家快照、易手方和 step、行动轮区间与整轮耗时。`cities.tsv` 可解夺城事件。国家快照不足以定位接战线。|拟增 `front_samples`，每个真实接战边的两个 tile、地形入边、交战方、共同时间点，附地图和走廊坐标版本。按视角标记 `decision_visible` 或仅离线可读的 `settled_world`。|
|`theater-metrics.tsv / rounds.tsv / commands.tsv`，`tools/duel_record.hpp` 的 `tactical_class/context_flags`|国家方略、指令数量与目标快照，命令的主体席位、动作、起落格、战术标签。|为每个单位决策机会依次记录 `order_received / selection_rationale / action_executed / settlement_outcome`。四阶段各有证据来源和缺失状态。|
|`tools/playthrough.cpp::write_joint_trace_rows/write_settled_joint_row`、`tests/theater_joint_slice.py:88–106`、`P/trace.py`|国家 COA、预判与实结分流。历史 `national-decisions.tsv` 给出国家候选，`unit-actions.tsv` 给出一部分动作的真实部队身份。`joint-forecasts.tsv/id` 与 `joint-command-results.tsv/id` 绑定所选 COA 的 ply2/3 预测与后续实际行动。|常规 observe 保留发布、接令、选择、提交、结算的有序引用。历史 forecast ID 只在本盘预测流水内有效；ply1 的 reserve assignment 取国家 COA 的 `reserves/execution_bindings`。|
|`diplomacy-events.tsv / isolated-forces.tsv / merit-ledger.tsv / unit-lineage.tsv`。`theater_diplomacy.hpp::grant_diplomatic_aid`、`combat_inputs.hpp::TheaterDirective`|拨款事件、隔离快照、功勋亲缘、部队身份、`assigned_reserves/reserve_departures`。|拟增承诺/拨付/到账的事务 ID、远征提议/受令/启程/抵达 ID 与实际落地证据。无城事件的军团 ID、原国/东道国、通行、补给、离场原因和总部回收 ID。仅在确有结算因果链时发布转化率。|

**单位机会键。** `(run_id, round, country, step, ordinal, unit_identity)` 标识一次实际决策机会；另存阶段类型、产生日志的逻辑时点和跨 tick 的 `command_id`。从规划到排队、提交、结算沿用同一机会引用。`ordinal` 区分同一步的不同机会。改令保留 `directive_id`、递增 `directive_revision`，另起新令时引用被替代的 ID/版本与失效时点。一次实际动作最多归一条当时有效的令。簇首易人须按实际受令的 lead 单位重新绑定；原锚点另记。国家级 end 或无人机会的宏观命令单存所属席位，不克隆成每个部队的一次机会。

|阶段|必须记录与权威取点|缺证与边界|
|---|---|---|
|I · `order_received` 收到什么令|在单位消费入口记录 `directive_id / directive_revision / source`（`joint_tree / local_advisor / delegated_sector / none`）、`front_mission`、研究意图 `breach / chokepoint / screen / advance / defend / regroup / restore_supply` 与映射版本、`target_tile / corridor / sector`、约束、优先级、有效起止逻辑时点。|国家选案、发布和该部队收到分别留痕。仅有正面“当时无令”观测才能填 `none`。未知来源或有效期填 null，附缺失原因。|
|II · `selection_rationale` 为何选这一手|在该单位 tick 保存对本席可见的合法集摘要 `legal_action_count / eligible_target_tiles`、带稳定键的 top-k 或可回查的候选清单摘要（含留等/接近射位）、评分依据，记录 `chosen_lead_tile / lead_unit_id`。`planner_owner` 取最终产出者 `oep_tactics / engagement_fallback / a3n_routine_skip / scripted_retreat / human_manual` 或 null。`selection_reason_code` 与 `trigger_intel_delta` 绑定本次选择。|单独写 OEP 请求、进入搜索、Routine 跳过、失败原因及最终返回路径。Routine 返回空后由接战回退选中动作，则 owner 填 `engagement_fallback` 并保留 skip；只有跳过本身结束该机会时才填 `a3n_routine_skip`。记录原因须来自实际分支。枚举未覆盖的选手或旧表缺列填 null + `unknown_reason`。|
|III · `action_executed` 实际做了什么|权威提交点记录 `command_id`、被接受的合法命令 `move / attack / card / wait / end`、`from_tile → to_tile`、作用的实体 ID/设施键、提交前状态引用、合法性与相对于 I 的语义桶。保留原生 kind，拒绝、中断、被取代或无单位对象另记。|先固定指令语义和可行性，再读战斗随机流。已提议但未被接受的动作不能算已执行。合规性所需证据止于 III。|
|IV · `settlement_outcome` 造成什么结果|按 `command_id` 读权威结算前后态，记录 `fort_durability_delta / fort_tier_drop / hp_delta / defender_cleared_or_displaced / morale_delta / tile_captured / counterattack_hp_loss`，附实体、事件及状态引用。|耐久、HP、士气的差为后减前，反击损失为非负数；无设施、不适用、实测零、缺后态分别编码。区分城市建设耐久与独立工事耐久，拆除用同一工事实体的移除事件，底层槽位回置 100 不算修复。|

`selection_reason_code` 的稳定值为 `directive_target_engaged`、`directive_approach_maneuver`、`new_contact_retarget`、`corridor_or_zoc_blocked`、`out_of_range_or_state_gated`、`directive_superseded`、`budget_or_solver_fallback`、`unknown_reason`（原因未知）。改派时保存 `trigger_intel_delta` 的观察者、已知时间、前后可见集或 belief revision、接触/城权/断供/子线变化的状态引用，以及实际读取它并改变这一决定的分支。消息恰好发生、搜索预判或事后全图真值只能作为线索。只有已证的新敌情触发才入 `tactical_retarget_on_new_contact` 桶。支持空变化的完整输入可记已核无变化；记录不全一律明示原因未知。

探针只观察原调用已经读取的输入和返回值，权威结算后才写离线真值；不二次搜索或消费游戏 RNG。以 run_id 隔离并行输出，按逻辑顺序收集。探针开/关必须保有同臂命令带、终态和三 RNG 的位级等价。

**空间口径。** 在冻结地图上，以实结控制方相敌、两侧均有可用编队且可在一个行动窗口接敌的邻接边构成前沿。远程隔河接敌另记带距离的关系。预先在地图清单保存每处河段、桥边、关隘、后方参照及六角格到平面的变换。边的朝向按交战方翻转，同一边每轮仅计一次。在各国均结算后的世界回合边界取样。仅掌握局部视野时只发布观察者层。

**配对单位。** 键包含 `scenario/map/content、campaign_seed、focal_seat、角色/对手策略、模式、steady、预算、观察窗口、开局前状态指纹`。研究臂与引擎版本是比较轴。只允许预注册的因素不同。两侧保留不同的 run_id。优先用相同初始存档 SHA。若政策本身改写开局，须从处理前共同检查点重开。跨存档格式且没有同一初态的可验证规范化解码时，仅报非配对分布。默认以战役种子为重采样簇，同种子三席、多个战区、多个回合及两次镜像均随簇移动。

**可比性。** Manifest 先列计划种子及双方。复制与重复导出最多计一局，配对身份和初态须独立核实。不同处理的同一结局可产生真实零差。缺失、截尾、身份冲突、半行和单侧缺失逐项登记。终局须有结束状态；观察上限标右删失。概况列边际总体，干预表列预声明的配对总体。

**单一指标最小充分见证契约（Per-Metric Witness Table）。** v2 只维护一张版本化声明表 `metric_id → required_ledgers + domain_closure_predicate`，与指标字典一同取摘要。每项声明目标总体（国家/单位、轮窗、机会与事件键）、必须列、主键、必要见证或经验证的等价见证组合、预期区间及闭合谓词。切片参数参与求值。每个具体指标都有记录，无声明不发布数值。下表列出有不同闭合粒度的代表项。

|指标|最小来源|何时能计数或取率|
|---|---|---|
|`city_path` 焦点夺入格 / 全图路径|`cities.tsv` 与已验证的开局、区间及分方收支边界（如 `rounds.tsv`）|焦点子域逐轮两向易主数与独立边界一致、事件归属和顺序明确。全图切片另须全体国家的预期域闭合，材料缺一国不能缩小全图。|
|`doctrine_entropy`、R2 预备队快照 `assigned_reserves`|前者取预声明国家–种子在险名册与 `rounds.tsv / theater-metrics.tsv`；后者取指定席位时点的 `theater-metrics.tsv`|每个方略样本都有该国当时的存活状态、唯一快照；单国某时点的预备队数只须该国该时点的有效行。出令/到达的分母另行登记。|
|`directive_execution_compliance_rate`|I 的受令/有效期，II 的机会、语义所需合法备选或授权例外依据，III 的提交/拒绝账及机会窗封口|按机会键核实 §2.4 的 F、M、G 与例外，冻结该席窗口的分母。对已直接证明符合原令的射击，缺求解器名字不妨碍判 III；目标或接令关系缺证则该格留空。|
|`breach_effect_given_executed_fire`、夺城转化、`breach_capture_xcorr`|条件射击率取 I–III 确定的 F 集合与 IV 逐次对齐；夺城转化另需目标易主和追踪窗口。A 的 X/Y 取全走廊攻击结算、交战身份与城市易主、真实轮界|效果率必须有每发所需后态；机动不入射击分母。A 的走廊实结事件独立于有无上令；滞后两端都按预登记轮对封口。|
|焦点 `human_apt_median`、全图 `swing_volatility`|前者取焦点控制身份、`commands.tsv` 与该席各行动窗闭合证据（回合终止命令或完整转移/时长边界）；后者取 `rounds.tsv` 的各轮各参比国家快照与总体名册|后来他国的残行、空的可选账不能抹去已闭合的焦点窗口；参比国缺一时不得重新归一化。单有若干焦点命令也不能证明整局工作量。|
|`river_pass_phase`、`front_centroid_speed`、`pace`|冻结走廊/方向、交战边和每回合 `front_samples`；易手节奏另取 `cities.tsv`|相图和质心各按预登记走廊、敌我两侧及相邻采样窗闭合。缺某一阶段只抑制依赖该阶段的速度/比值。无接战、速度零、早期分母零分别记录。|
|`cityless_fate`|城市快照与易主、当时在役身份、驻留/补给/消灭/复城的事件及截止状态|丢最后一城时封存在险身份集合，每个成员能随访至结局或显式删失；只知末帧城数不可推出溃散原因。|
|`alpha_rank`、`hodge_nti`|预声明方略、双向角色/收益账及样本数，带身份的每格得分|前者闭合角色张量，后者闭合同一节点集每条双向边；缺边不以零补。零反对称强度另记退化。|
|`bd_sample_density`、`bd_elite_coverage`|密度取全部尝试 ID/预定 BD 分箱、质量及尝试名册；覆盖取已封存的精英档与箱全集|前者逐尝试对账，后者仅需知道各箱是否有精英。缺尝试履历仍可保留完整的精英覆盖。|
|`directive_oscillation_rate`|相邻两轮指令/版本、子线成员与锚点、任务及目标；“因新情报”切片另取触发绑定|逐一封口可比过渡；同一子线换内部编号去重。总改令次数可知时，原因仍可未知。|
|`aid_conversion`、`expedition_arrival`、`amphibious_landing_rate`|依次使用请求/承诺/资金流水，远征受令/启程/抵达，运输中陆军身份/合法海岸机会/落岸后态|各条转化按上一阶段的 ID 集合和时限封口；缺到账不抹去承诺数，岸上射击不证明登陆。|
|`no_global_combat`、`empty_directives`、`round_time_spike`|分别需完整的合法接战机会与实结交火、可指挥机会与实际发布、匹配负载基线及所在轮计时|每条哨兵各自的机会窗闭合才判；缺记录连同潜在被抑制的告警一起列为未测。|
|配对差、W1/JSD、区间、覆盖率及 legacy 行|在字典中逐 ID 登记所依赖的基础指标见证及相应配组/种子名册。legacy 城数用焦点截止帧；夺入/失城各用其方向的流水或经核实的独立计数；战术熵需要目标视域内完整的命令类别|先验证每臂基础格，再检查所宣称的总体、比较方法及等权/事件加权分母。已闭合单臂可报边际；未闭合一臂不能产生该对差值。已知子域单列覆盖及原因。|

发布前断言指标生产者、导出器与字典中可发布的 ID 全集相等。相同依赖可复用谓词，主率、条件效果率、覆盖率各有自己的 ID 和分母。所有生产及渲染入口只接收这张表的求值结果。

各指标生产者以及 `native / single / batch / cohort_manifest`，含冻结 single/batch 导出再对源盘复核，统一调用 `witness(metric_id, domain, sources, manifest)`。它返回已闭合域、实际身份/区间、分子分母支持和来源，或 `null + missing_witness_reason`（缺哪张账、哪些列/身份/轮窗、位于哪一侧）。导出携带同一见证与哈希；源盘复核重算同一函数。转移残片不具备取代已绑定完整证据的资格。身份冲突隔离。独立闭合的格保留精确值；部分队列只可作为另行标名且披露覆盖的样本，不能悄悄改换已声明总量。完整零事件可报 0，条件分母为零报 `null + no_opportunity`。因果链缺失另记 `unknown_reason`，保留已知命令和战果。

Wave 56 的命令前缀、Wave 57 的缺时长、Wave 58 的不全轮账和 Wave 59 的缺参比席/可选账表头，分别造成分母漂移或已知事实被压掉。§3.4 将同类问题设为读取器的跨账本回归；玩法指标方向仍作软观测。[Wave 56 §W56-1](../wave56-contract-audit-scratch/independent-r1/EW4-V34-Wave56-signoff.md#L18) · [Wave 57 第 18 行](../wave57-contract-audit-scratch/independent-r1/EW4-V34-Wave57-signoff.md#L18) · [Wave 58 第 3 行](../wave58-contract-audit-scratch/independent-r1/EW4-V34-Wave58-signoff.md#L3) · [Wave 59 第 3 行](../wave59-contract-audit-scratch/independent-r1/EW4-V34-Wave59-signoff.md#L3)

### 2.2　A 面板 · 宏观相图与战线

|指标及粒度|构造、分母和图形|证据与解释|
|---|---|---|
|`city_path`，焦点/全图、每 seed|以 `cities.tsv` 的 step 排序，定义焦点夺入格集合和全图易主格集合。Jaccard 距离 `1−交集/并集`。另计 `(tile,new_seat)`。里程碑串逐个取 `(tile,new_seat)`，焦点串也保留该国失城，按 `compute_replayability_metrics` 折叠连续相同 token。Levenshtein 除以两串最大长度。两个完整空序列/集合定义距离 0，并列双方事件数。只有一侧空且另一侧非空为 1。|同时出同版本异种子两两距离和同种子跨版本直接距离。前者检验路径多样性，后者定位哪些战局改道。用同一地图 tile 字典，版本确实换图时预先发布城名/ID 映射及未映射清单。|
|`river_pass_phase`，走廊×交战方×回合|资产 `theater/settlements.json`、河/桥边和批次地理夹具定义两岸、山口、后方纵深，开跑前固定方向。横轴为前线在进攻方向的有符号投影改变量（格），纵轴为防守方反向越过控制线的实际强度或军团数/有效接触回合。绘制双方二维占用概率与密度之差，另列推进后守住/回撤的时长分布。|`theater_scsa_geometry.cpp::compute_subfront_terrain_geometry` 与新增 `front_samples`。北渡反扑、纵深迟滞由坐标及真实行动描述，允许混合、静守、绕行、未接战，不能强迫每局二选一。无同走廊交战单列。|
|`breach_capture_xcorr`，席位×走廊×完整实玩轮 **（IV）**|$X_t$ 是本方本走廊当轮实结且造成预登记破口的唯一交战数（工事有效档下降/移除，或设防目标守军被清除/逐离）。$Y_t$ 是同方同走廊实际夺入敌城的唯一易主数。X 与 Y 各自取 IV 权威事件；已执行但零效果的射击对 X 贡献 0，缺结算证据的轮为 null。每局算 $r_\tau=\operatorname{corr}(X_t,Y_{t+\tau})$，$\tau\in\{0,1,2,3\}$，不循环、不跨局。预声明轮窗内任一必要端点缺见证，按 §2.1 留空，另列已闭合轮对。|逐点报有效轮对、种子数、分位带。少于 3 对或序列恒定为 null。另列同目标夺城转化及重失。III 的射击/接近射位各保留自己的执行数。`experience.py` 的旧全图击杀/移除与易主相关、`run_wave21_final_verify.py:128` 的旧名默认 0 均不填入本曲线。|
|`front_centroid_speed / pace`，每走廊、每阶段|以接战边中点在六角轴坐标的进攻单位向量上投影，每条唯一边等权求质心 $s_t$。$v=(s_{t_2}-s_{t_1})/(t_2-t_1)$，单位格/回合。按相邻有效回合估计，分裂/合并前后使用同一走廊，记录有效前沿长度与接触回合数。早 R1–10、中 R11–25、晚 R26+ 各报有符号速度和实际易手/有效轮，给中/早、晚/早节奏比。早期速率为零则比值 null。|与 `experience.py:657–695` 同窗，另列其旧 late_choke_ratio 分母下限口径。地图两端/海陆异质走廊分别画。无前沿与速度为零分开，16R 无晚期估计。|
|`cityless_fate`，丢最后一城时尚存部队|从 `rounds.tsv` 的城市/单位转为跟踪每个 `unit_identity`。建立失城 episode，记失城轮、首获盟境驻留补给、断供时长、复城、战斗消灭、断粮溃散、其他/原因未知和观察截止。先报驻留与补给经历的比例/时长，再以互斥末态或固定轮龄的累积发生比例显示去向，标出在险数和右删失。一支客军可稍后溃散。|需求里的“客军收编”在本面板显示为**盟境接纳/原国指挥**。D023 规定领土、城税和设施仍归东道国。`battle_outcome.cpp::country_is_defeated_unchecked` 随 survival_mode 考察客军，`unit_turn.cpp::finish_tile_turn`、`headquarters.hpp::return_headquarters_commander` 提供结算锚点。V27 §七的无城断粮衰减及原因标签待验证。现有 `cityless_countries_count` 是末帧计数，无法推出消散原因。|

### 2.3　B 面板 · 方略生态与非传递性

|视图|采样、计算和显示|仓库接点|
|---|---|---|
|`doctrine_entropy` 轨迹|在 R1、2、6、12、24、36 和长局预登记的 R60/120，同一国家跨独立种子统计方略频率 $p_k$，画 $H=-\sum p_k\log_2 p_k$，再按固定国家权重汇总。另出焦点战区、目标分布及 $H_t/H_1$，开局熵为 0 时只报绝对值。灭国单列，标明存活且观测到的种子数。局内随时间换令频率单独表示。|`tools/endgame_core/cohorts_skill_replay.py::compute_replayability_metrics` 的 `entropy_retention_curve`，输入 `theater-metrics.tsv/doctrine` 与 `rounds.tsv/sector,target`。原函数的组内种子曲线与逐局战术熵应使用不同键。|
|α-Rank 稳态支撑|固定方略名单、角色、双向收益定义、终局/截尾规则与 α、群体参数 m。每个种子构造完整对局矩阵或双角色 general-sum 张量，先跨种子求格均值再解稳态 $\pi$。展示各策略质量、角色边际、sink SCC 成员和 $N_{\rm eff}=\exp(-\sum_i\pi_i\ln\pi_i)$。联合 profile 与单角色各标自己的策略数。跨 α 扫描保留曲线。有效策略数和 SCC 基数分别显示。|`tools/metagame_alpha_rank.py::alpha_rank_singlepop/alpha_rank_multipop/effective_strategy_diversity/alpha_sweep/bootstrap_alpha_rank`，历史 `E/qd-and-metagame/alpha-rank-doctrines/doctrine_alpha_rank_report.json` 有五方略、两种子、20R。版本比较须固定收益定义、角色与归一尺度。国家非对称性保留。|
|Hodge 环流 NTI|在有成对方向的**完整**同策略图，生成 $A=(M-M^\top)/2$，零均值势 $u_i=\sum_j A_{ij}/n$，$C_{ij}=A_{ij}-(u_i-u_j)$。主指标 $\|C\|_F/\|A\|_F$，额外列能量比（主指标平方）、势强度、环流强度、最强三环及每边对局数。若无可辨对抗强度注明退化。缺配对边则标缺失或另发降维子图，注明节点集。|`hodge_non_transitivity_index` 使用该范数比。近零原矩阵时原函数返回 0，应另标 `zero_skew`。角色收益先按预登记方法构造共同的方略对比矩阵，双角色的稳态仍从原张量求。历史报告 `hodge_symmetrized.nti≈0.7750`、`nti_energy≈0.6006`。|
|MAP-Elites 密度热力图|固定基因型集合、权重、抽样次数、开局及同一 BD 分箱。`grid2d` 默认 8×8，BD1 作战积极度/节奏 × BD2 海上/联盟投射。可沿 BD3 军经投入分面，或用相同质心的 `cvt3d`。每格给全体评估样本的计数、质量占比 $p$, $p_C-p_B$、全图 JSD。旁列精英占格（0/1）、覆盖、精英身份、得分及替换。|`tools/map_elites_doctrines.py::extract_run_metrics/MapElitesArchive` 与 `tools/v34_eval/audit_map_elites.py::eval_audit_map_elites`。精英档案只能证明某格有精英。无尝试履历时不绘采样密度。旧版提取器部分缺列有代理回退，需固定提取版本并显式标明代理。新旧不能在看完分布后分别重分箱。|

**收益矩阵的默认实现。** 复用 `E/qd-and-metagame/run_exp2_alpha_rank.py:163–225` 与 `extract_run_metrics(...)["score"]`。每格取法国实得分，以及英奥实得分算术平均，形成双角色一般和收益。另建相对优势矩阵 $M_{ij}=J_{法,ij}-(J_{英,ij}+J_{奥,ij})/2$ 供反对称化及 Hodge 分解。20R 得分与真正终局胜负使用独立指标名。默认 $\alpha=10,m=50$，另列 α=1、5、25、50 的敏感性。稳态解记录残差及收益矩阵哈希，必要时另给 sink 集内归一的有效策略数，同时公布该集合的总概率质量。该值与全体策略上的有效数分别标注。

### 2.4　C 面板 · 上层命令与实际落子的距离

**收令与实际提交。** `evaluate_theater_joint_tree → apply_theater_joint_plan → directive_front_order` 给出候选、已发令及单位实际消费的 `FrontOrder`。`ai_plan.cpp::plan_ai_action` 在若干入口先尝试 OEP，再可进入 `plan_ai_engagement` 或其他分支。`ai_execution.cpp::settle_ai_command` 和实际顾问命令入口负责提交。`FrontMission` 的原生值为 `advance / defend / regroup / restore_supply`，破壳、卡口和护翼采用另列的研究意图与映射版本。按 §2.1 的单位机会键串 I–IV，每次核实发令方、实际 lead、目标与有效期。

|探针|机会、分子与反事实|
|---|---|
|C · 破壳指令执行一致率 `directive_execution_compliance_rate`，III|破壳切片在掷骰前分类。**F**（`compliant_fire`）为收到有效令的炮兵实际向指定/合格设防目标合法开火；**M**（`compliant_maneuver`）为当时射程不足，实际沿合法畅通路径进入预先界定的可用射位。两者均符合。**G**（`command_execution_gap`）要求有可执行的遵令备选、实提另一手或经证实放弃，当时输入与改令/例外账均已闭合，未见允许偏离的依据。主率 `(F+M)/(F+M+G)`；并列 F、M、G、下行 R、其他有据例外、无机会、到期/替代、拒绝、人工和未知的原始数。合法等待仅在原任务明许且前态满足时计符合，例如原地守卡；破壳不以等待冒充 F/M。其他任务使用各自冻结的提交前语义。|
|C · 受新敌情触发的合法转火/改道 `tactical_retarget_on_new_contact`，II→III|**R** 须有新可见接触的前后引用、实际消费该增量的选择分支（`new_contact_retarget`）及另一条已接受的合法命令。R 是有据的战术例外，单列 R 及 `R/(F+M+G+R)`，排除于主率的分子和分母。通道受阻、状态不可执行、有效期外另归类。求解器回退仅说明选择路径，不自动豁免不符。缺必要依据时保留 `unknown_reason`（原因未知）；未闭合机会可能改变主率时主率为 null。零机会与少报机会不能共用一个零。|
|C · 已执行破壳射击战果率 `breach_effect_given_executed_fire`，IV|分母仅为 F。分子是 F 中同一目标经权威结算有效耐久下降、有效档降低/工事移除，或守军确被清除/逐离的射击，按命令去重。HP、士气及反击损失另列，不同实体不得相减。合法开火而工事与守军均未受影响，III 计 F，IV 计有结算、效果 0；无结算后态则 IV 留空。另列 `capture_conversion`：按已实结破口的同方、同目标 episode，预登记三轮内首个独立易主/完整追踪 episode，右删失另列。A 的 $X_t$ 依 §2.2 的破口口径。|
|SCSA 微移与 `directive_oscillation_rate`|从 `ScsaPartitionResult/subfronts/own_unit_ids` 与 `TheaterSummary::primary_subfront` 读取成员身份与几何锚点。对齐同席同战区相邻两轮，以成员集合 Jaccard 最大、锚点六角距最小匹配，平手按稳定身份。区分子战线编号互换、分裂、并合、新情报、失城和严重断供。拟定“微移”描述桶为锚点移动 ≤1 格且成员 Jaccard ≥0.8，同报完整距离/重叠曲线。每个可比的微移过渡中，任务或物理目标换到另一子战线计 1。另报连续三轮 A→B→A/有三轮暴露数。以实际输入绑定划分已证有变化、已证无变化、原因未知三组、正常换防、同一目标换内部编号的反例。只有冻结同一局面、仅变分区输入的反事实才能把相关性归因为 SCSA。|
|联军补贴与远征响应|`theater_ismcts.hpp::CoalitionObjective` 和 `theater_joint_candidates.cpp::collect_coalition_objectives` 产机会，`grant_diplomatic_aid` 产实际转账。分别报合格请求→承诺、承诺→实际拨付、到账→在预登记窗口内与受资预算绑定的行动或采购。另报有共同目标→接令→实际启程→合法抵达，按给予/接收国、海/陆、方向和 ETA 分层。每个分数的分母为上一阶段的独立事件，带事务/军团 ID。总额与单位数不混算。款项可替代时用同港、同船、同存档的有/无补贴对照估计机会效应，无码流水则只发余额与行动的共现。|
|两栖海→陆窗口|按运输中非海军单位 ID、海岸目标、连续可上岸机会去重。起点海、合法可达干地、通行/敌占条件齐备开启窗口，关闭于登陆、失机、掩护失效或截尾。分别报告窗口数、持续回合、真实落岸/窗口、上岸后保住滩头或夺港分布。落岸要求同一陆军在结算后确实位于干地且已解除运输状态。对岸射击、海→海航行、舰炮、打出空格未占、只买运输卡各自分栏。`duel_record.hpp:472–509,548–579` 的攻击和移动分支都可能打 `amphibious_landing` 标签。该标签单独无法证明落岸。历史九局 1,029 个上船卡命令、529 个登陆标签、0 个海→海误标、1,082 个舰炮命令，用作旧标签对照。|

### 2.5　D 面板 · 统计口径与极窄告警

1. **标量。** 每个合格配对先算 $\Delta_s=x_{C,s}-x_{B,s}$，报告两臂各自及 $\Delta$ 的均值、p10/p50/p90、完整配对数和独立种子数。p 分位统一为排序后在 $(n-1)p$ 上线性插值。分别标注“配对差的中位数”和“边际中位数之差”。距离型指标直接计算同种子的距离，带方向的净变化用单独有单位的值表达。率默认先算每局率、按种子等权。另给事件加权的分子/分母。不同国家按预登记权重汇总，保留逐席结果和符号相反案例。
2. **分布。** 连续有序一维量用经验 $W_1=\int|F_B-F_C|\,dx$，保留格/轮、毫秒、城数等原单位。离散类型、二维占格和命令类别用 $JSD=(KL_2(P\|M)+KL_2(Q\|M))/2$，$M=(P+Q)/2$，公共支持、固定箱界，0 质量项贡献 0。整侧没有有效质量时填 null。仓库 `io_and_identity.py::jensen_shannon_divergence` 为以 2 为底的散度。若用 SciPy 的 `jensenshannon(base=2)`，须将距离平方。W1/JSD 均不带战术优劣方向。[Wasserstein-1 定义](https://docs.scipy.org/doc/scipy/reference/generated/scipy.stats.wasserstein_distance.html) · [Jensen–Shannon 距离定义](https://docs.scipy.org/doc/scipy/reference/generated/scipy.spatial.distance.jensenshannon.html)
3. **区间与相关性。** 预登记 2,000 次种子簇 bootstrap，固定分析 RNG，给均值差或明示统计量的 95% 描述性区间。对熵、矩阵求稳态、NTI、格密度、相关曲线须每次按相同簇重建两臂再求差。禁止把回合、两两种子组合或收益格当独立种子。逐点区间与同时带明确区分，四个滞后一起展示。单种子只列原始值及差，不出推断区间。量纲不同不加成总分，不根据显著性或峰值选择版本。
4. **诊断呈现。** 显示完整性、无机会、单侧缺失、重复、拒判及右删失数量。资格或事件机会本身也是算子会改变的结果，因此给出无条件每轮率、条件转化率和两侧机会量。零差可来自真正等价、未触发或父算子屏蔽，分别写出证据。

病态哨兵仅写 `severity=warning`。以下是建议的窄触发条件，可以随观测协议版本调整。告警输出 run、轮窗、机会数、原始行及复核入口。既不改变退出码，也不触发权重修改、自动淘汰或新增 CI 门禁。

|代码|触发证据|抑制或分流|
|---|---|---|
|`no_global_combat`|连续 6 个完整世界回合全图零次实结交火。每轮均有交战国家、有可行动军团且至少一个合法接敌机会。|未接敌、停战、终局、轮被截断分列。长时间零夺城或守桥成功不会单独触发。|
|`round_time_spike`|同机同负载、同阶段的单回合 `timing.tsv/elapsed_ms` 超过匹配基线 p99 的 3 倍。记录单次尖峰，连续 2 轮标持续，并附 planning/settle p95、单位数和负载。|参考样本不足、后台竞争或 trace I/O 配置不同标不可比。该自然局提示不参与 §1.1 的隔离微基准判定。|
|`empty_directives`|连续 3 个本国审查回合，可用的非玩家战区、合法候选与可指挥军团均非空，但所有已提交指令为空。|有意关闭联合树、穷尽预算的受控回退、全属玩家、无合法目标均单独记。缺少发布探针时返回缺测。|

`tools/endgame_core/selftest_a.py` 已用 `_make_synthetic_case` 和 `compute_observatory_diff` 做观测器自测。新增固定输入覆盖“两套打法同样合法、不同分布”“同值零差”“缺表和零机会”“真实零交火与合法守势”“合法等待与丢指令”“同一发零伤只改变 IV”“合法新敌情改道与原因未知”。固定这些统计函数的预期输出，通常不需要跑一盘自然游戏。

### 2.6　JSON Schema 与 Markdown 视图

以下为 v2 汇总文件的 Draft 2020-12 Schema。原始四阶段及完整见证域在带哈希的外部台账，汇总的 `slice.stage` 必须标明所量阶段；`readouts` 可附四阶段投影，原因示例按 `$defs/reason`、决策投影按 `$defs/decision_readout` 校验。路径相对各自 manifest 解析。`hard_receipt` 可为空或指向独立技术报告。`source_tree_sha256` 取采集时的文件清单与工作树字节摘要。[JSON Schema Draft 2020-12](https://json-schema.org/draft/2020-12)

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "title": "1805 算子消融观测报告 v2",
  "type": "object",
  "required": ["schema","mode","input_manifest","baseline","candidate","analysis","hard_receipt","coverage","rows","warnings"],
  "properties": {
    "schema": {"const":"ew4_telemetry_observatory_diff_v2"},
    "mode": {"const":"non_blocking_distribution_telemetry"},
    "input_manifest": {"$ref":"#/$defs/artifact"},
    "baseline": {"$ref":"#/$defs/arm"},
    "candidate": {"$ref":"#/$defs/arm"},
    "analysis": {"$ref":"#/$defs/analysis"},
    "hard_receipt": {"anyOf":[{"$ref":"#/$defs/artifact"},{"type":"null"}]},
    "coverage": {"$ref":"#/$defs/coverage"},
    "rows": {"type":"array","minItems":1,"items":{"$ref":"#/$defs/row"}},
    "warnings": {"type":"array","minItems":0,"items":{"$ref":"#/$defs/warning"}}
  },
  "additionalProperties": false,
  "$defs": {
    "artifact": {
      "type": "object",
      "required": ["path","sha256"],
      "properties": {"path":{"type":"string","minLength":1},"sha256":{"type":"string","pattern":"^[a-f0-9]{64}$"}},
      "additionalProperties": false
    },
    "arm": {
      "type": "object",
      "required": ["id","code_commit","source_tree_sha256","host_sha256","map_sha256","assets_sha256","config_sha256","mask"],
      "properties": {
        "id": {"type":"string","minLength":1},
        "code_commit": {"type":"string","pattern":"^[0-9a-f]{40}$"},
        "source_tree_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "host_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "map_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "assets_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "config_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "mask": {"type":"string","minLength":1}
      },
      "additionalProperties": false
    },
    "analysis": {
      "type": "object",
      "required": ["metric_dictionary","witness_table","extractor_sha256","plan","bootstrap_seed","bootstrap_reps","quantile"],
      "properties": {
        "metric_dictionary": {"$ref":"#/$defs/artifact"},
        "witness_table": {"$ref":"#/$defs/artifact"},
        "extractor_sha256": {"type":"string","pattern":"^[a-f0-9]{64}$"},
        "plan": {"$ref":"#/$defs/artifact"},
        "bootstrap_seed": {"type":"integer","minimum":0,"maximum":4294967295},
        "bootstrap_reps": {"type":"integer","minimum":0},
        "quantile": {"const":"linear_n_minus_1"}
      },
      "additionalProperties": false
    },
    "coverage": {
      "type": "object",
      "required": ["planned_pairs","identity_pairs","seed_clusters","baseline_only","candidate_only","neither","invalid_pairs","ledger"],
      "properties": {
        "planned_pairs": {"type":"integer","minimum":0},
        "identity_pairs": {"type":"integer","minimum":0},
        "seed_clusters": {"type":"integer","minimum":0},
        "baseline_only": {"type":"integer","minimum":0},
        "candidate_only": {"type":"integer","minimum":0},
        "neither": {"type":"integer","minimum":0},
        "invalid_pairs": {"type":"integer","minimum":0},
        "ledger": {"$ref":"#/$defs/artifact"}
      },
      "additionalProperties": false
    },
    "quantiles": {
      "type": "object",
      "required": ["n","mean","p10","p50","p90","min","max","stdev"],
      "properties": {
        "n": {"type":"integer","minimum":1},
        "mean": {"type":"number"},
        "p10": {"type":"number"},
        "p50": {"type":"number"},
        "p90": {"type":"number"},
        "min": {"type":"number"},
        "max": {"type":"number"},
        "stdev": {"anyOf":[{"type":"number"},{"type":"null"}]}
      },
      "additionalProperties": false
    },
    "cohort": {
      "type": "object",
      "required": ["estimate","seed_clusters"],
      "properties": {"estimate":{"type":"number"},"seed_clusters":{"type":"integer","minimum":1}},
      "additionalProperties": false
    },
    "stage": {"enum":["order_received","selection_rationale","action_executed","settlement_outcome",null]},
    "intent": {"enum":["breach","chokepoint","screen","advance","defend","regroup","restore_supply",null]},
    "selection_code": {"enum":["directive_target_engaged","directive_approach_maneuver","new_contact_retarget","corridor_or_zoc_blocked","out_of_range_or_state_gated","directive_superseded","budget_or_solver_fallback","unknown_reason"]},
    "execution_bucket": {"enum":["compliant_fire","compliant_maneuver","compliant_other","tactical_retarget_on_new_contact","command_execution_gap","other_explained","no_opportunity","superseded","rejected","human_manual","unknown_reason"]},
    "evidence_ref": {"type":"string","minLength":1,"description":"可在同一 run 的带哈希清单内解析至行、事件或存档状态"},
    "nullable_ref": {"anyOf":[{"$ref":"#/$defs/evidence_ref"},{"type":"null"}]},
    "tile": {"type":["integer","null"],"minimum":0},
    "unit_id": {"type":"string","pattern":"^[1-9][0-9]*$","description":"uint64 身份按十进制字符串无损导出"},
    "unit_opportunity": {
      "type":"object","additionalProperties":false,
      "required":["run_id","round","country","step","ordinal","unit_identity","order_received","selection_rationale","action_executed","settlement_outcome","gaps"],
      "properties":{
        "run_id":{"type":"string","minLength":1},"round":{"type":"integer","minimum":0},"country":{"type":"integer","minimum":0,"maximum":31},
        "step":{"type":"integer","minimum":0},"ordinal":{"type":"integer","minimum":0},"unit_identity":{"$ref":"#/$defs/unit_id"},
        "order_received":{"anyOf":[{"$ref":"#/$defs/order"},{"type":"null"}]},
        "selection_rationale":{"anyOf":[{"$ref":"#/$defs/selection"},{"type":"null"}]},
        "action_executed":{"anyOf":[{"$ref":"#/$defs/action"},{"type":"null"}]},
        "settlement_outcome":{"anyOf":[{"$ref":"#/$defs/outcome"},{"type":"null"}]},
        "gaps":{"type":"array","items":{"type":"object","additionalProperties":false,"required":["field","code","detail"],
          "properties":{"field":{"type":"string","minLength":1},"code":{"enum":["unknown_reason","missing_witness_reason","not_applicable","censored"]},"detail":{"type":"string","minLength":1}}}}
      },
      "allOf":[{"if":{"properties":{"action_executed":{"type":"object","properties":{"execution_bucket":{"const":"tactical_retarget_on_new_contact"}}}}},
        "then":{"properties":{"selection_rationale":{"type":"object","properties":{"selection_reason_code":{"const":"new_contact_retarget"},"trigger_intel_delta":{"type":"object","properties":{"kind":{"const":"new_enemy_contact"}}}}}}}}]
    },
    "order": {
      "type":"object","additionalProperties":false,
      "required":["directive_id","directive_revision","source","front_mission","intent","intent_map_ref","target_tile","corridor","sector","constraints_ref","validity_ref","receipt_ref"],
      "properties":{
        "directive_id":{"type":["string","null"]},"directive_revision":{"type":["integer","null"],"minimum":0},
        "source":{"enum":["joint_tree","local_advisor","delegated_sector","none",null]},
        "front_mission":{"enum":["advance","defend","regroup","restore_supply",null]},"intent":{"$ref":"#/$defs/intent"},"intent_map_ref":{"$ref":"#/$defs/nullable_ref"},
        "target_tile":{"$ref":"#/$defs/tile"},"corridor":{"type":["string","null"]},"sector":{"type":["integer","null"],"minimum":0},
        "constraints_ref":{"$ref":"#/$defs/nullable_ref"},"validity_ref":{"$ref":"#/$defs/nullable_ref"},"receipt_ref":{"$ref":"#/$defs/evidence_ref"}
      }
    },
    "selection": {
      "type":"object","additionalProperties":false,
      "required":["legal_action_count","eligible_target_tiles","candidate_set_ref","planner_owner","planner_path_ref","chosen_lead_tile","lead_unit_id","selection_reason_code","trigger_intel_delta"],
      "properties":{
        "legal_action_count":{"type":["integer","null"],"minimum":0},"eligible_target_tiles":{"type":["array","null"],"uniqueItems":true,"items":{"type":"integer","minimum":0}},
        "candidate_set_ref":{"$ref":"#/$defs/nullable_ref","description":"可回查的 top-k/候选摘要及完整合法性输入"},
        "planner_owner":{"enum":["oep_tactics","engagement_fallback","a3n_routine_skip","scripted_retreat","human_manual",null]},
        "planner_path_ref":{"$ref":"#/$defs/nullable_ref"},"chosen_lead_tile":{"$ref":"#/$defs/tile"},"lead_unit_id":{"anyOf":[{"$ref":"#/$defs/unit_id"},{"type":"null"}]},
        "selection_reason_code":{"$ref":"#/$defs/selection_code"},
        "trigger_intel_delta":{"anyOf":[{"type":"null"},{"type":"object","additionalProperties":false,
          "required":["kind","observer","learned_at_ref","before_ref","after_ref","decision_branch_ref"],
          "properties":{"kind":{"enum":["new_enemy_contact","own_city_loss","ally_city_loss","supply_cut","scsa_subfront_shift","other_observed","verified_no_delta"]},
            "observer":{"type":"integer","minimum":0,"maximum":31},"learned_at_ref":{"$ref":"#/$defs/evidence_ref"},"before_ref":{"$ref":"#/$defs/evidence_ref"},"after_ref":{"$ref":"#/$defs/evidence_ref"},"decision_branch_ref":{"$ref":"#/$defs/evidence_ref"}}}]}
      }
    },
    "action": {
      "type":"object","additionalProperties":false,
      "required":["command_id","kind","raw_kind","from_tile","to_tile","target_entity_id","committed","legal_pre_rng","execution_bucket","pre_state_ref","commit_ref"],
      "properties":{
        "command_id":{"type":["string","null"]},"kind":{"enum":["move","attack","card","wait","end","other_native",null]},"raw_kind":{"type":["string","null"]},
        "from_tile":{"$ref":"#/$defs/tile"},"to_tile":{"$ref":"#/$defs/tile"},"target_entity_id":{"type":["string","null"]},
        "committed":{"type":["boolean","null"]},"legal_pre_rng":{"type":["boolean","null"]},"execution_bucket":{"$ref":"#/$defs/execution_bucket"},
        "pre_state_ref":{"$ref":"#/$defs/nullable_ref"},"commit_ref":{"$ref":"#/$defs/nullable_ref"}
      },
      "allOf":[{"if":{"properties":{"execution_bucket":{"enum":["compliant_fire","compliant_maneuver","compliant_other","tactical_retarget_on_new_contact"]}}},
        "then":{"properties":{"committed":{"const":true},"legal_pre_rng":{"const":true},"command_id":{"type":"string","minLength":1},"pre_state_ref":{"type":"string","minLength":1},"commit_ref":{"type":"string","minLength":1}}}},
        {"if":{"properties":{"execution_bucket":{"const":"compliant_fire"}}},"then":{"properties":{"kind":{"const":"attack"}}}},
        {"if":{"properties":{"execution_bucket":{"const":"compliant_maneuver"}}},"then":{"properties":{"kind":{"const":"move"}}}}]
    },
    "outcome": {
      "type":"object","additionalProperties":false,
      "required":["command_id","before_ref","after_ref","fort_durability_delta","fort_tier_drop","hp_delta","defender_cleared_or_displaced","morale_delta","tile_captured","counterattack_hp_loss"],
      "properties":{
        "command_id":{"type":"string","minLength":1},"before_ref":{"$ref":"#/$defs/nullable_ref"},"after_ref":{"$ref":"#/$defs/nullable_ref"},
        "fort_durability_delta":{"type":["integer","null"]},"fort_tier_drop":{"type":["integer","null"],"minimum":0},
        "hp_delta":{"type":["integer","null"]},"defender_cleared_or_displaced":{"type":["boolean","null"]},"morale_delta":{"type":["integer","null"]},
        "tile_captured":{"type":["boolean","null"]},"counterattack_hp_loss":{"type":["integer","null"],"minimum":0}
      }
    },
    "decision_readout": {
      "type": "object", "additionalProperties": false,
      "required": ["order_received","selection_rationale","action_executed","settlement_outcome","notes"],
      "properties": {
        "order_received": {"$ref":"#/$defs/intent"},
        "selection_rationale": {"$ref":"#/$defs/selection_code"},
        "action_executed": {"$ref":"#/$defs/execution_bucket"},
        "settlement_outcome": {"anyOf":[{"type":"null"}, {
          "type":"object", "additionalProperties":false, "required":["fort_durability_delta","hp_delta","breach_effect"],
          "properties":{"fort_durability_delta":{"type":["integer","null"]},"hp_delta":{"type":["integer","null"]},"breach_effect":{"type":["boolean","null"]}}
        }]},
        "notes": {"type":"array","items":{"type":"string","minLength":1}}
      },
      "allOf":[
        {"if":{"properties":{"action_executed":{"const":"tactical_retarget_on_new_contact"}}},"then":{"properties":{"selection_rationale":{"const":"new_contact_retarget"},"notes":{"contains":{"const":"受新敌情触发的合法转火/改道"}}}}},
        {"if":{"anyOf":[{"properties":{"selection_rationale":{"const":"unknown_reason"}}},{"properties":{"action_executed":{"const":"unknown_reason"}}}]},"then":{"properties":{"notes":{"contains":{"const":"原因未知"}}}}}
      ]
    },
    "slice": {
      "type": "object",
      "required": ["scenario","seat","role","corridor","phase","checkpoint","tau","bin","category","stage","intent","execution_bucket","selection_reason_code"],
      "properties": {
        "scenario": {"type":"string","minLength":1},
        "seat": {"type":["integer","null"],"minimum":0,"maximum":31},
        "role": {"type":"string","minLength":1},
        "corridor": {"anyOf":[{"type":"string","minLength":1},{"type":"null"}]},
        "phase": {"type":"string","minLength":1},
        "checkpoint": {"anyOf":[{"type":"integer","minimum":0},{"type":"null"}]},
        "tau": {"anyOf":[{"type":"integer","minimum":0,"maximum":3},{"type":"null"}]},
        "bin": {"anyOf":[{"type":"array","minItems":1,"items":{"type":"integer"}},{"type":"null"}]},
        "category": {"anyOf":[{"type":"string","minLength":1},{"type":"null"}]},
        "stage": {"$ref":"#/$defs/stage"},
        "intent": {"$ref":"#/$defs/intent"},
        "execution_bucket": {"anyOf":[{"$ref":"#/$defs/execution_bucket"},{"type":"null"}]},
        "selection_reason_code": {"anyOf":[{"$ref":"#/$defs/selection_code"},{"type":"null"}]}
      },
      "additionalProperties": false
    },
    "exposure": {
      "type": "object",
      "required": ["known_runs","opportunities","successes","censored"],
      "properties": {
        "known_runs": {"type":"integer","minimum":0},
        "opportunities": {"anyOf":[{"type":"integer","minimum":0},{"type":"null"}]},
        "successes": {"anyOf":[{"type":"integer","minimum":0},{"type":"null"}]},
        "censored": {"type":"integer","minimum":0}
      },
      "additionalProperties": false
    },
    "reason": {
      "type": "object",
      "required": ["side","code","n"],
      "properties": {
        "side": {"enum":["baseline","candidate","pair"]},
        "code": {"enum":["missing_witness_reason","unknown_reason","tactical_retarget_on_new_contact","missing_ledger","identity_conflict","duplicate","no_opportunity","censored","unsupported_probe","constant_series","zero_skew","not_identifiable","insufficient_pairs","insufficient_clusters","not_applicable"]},
        "field": {"type":"string","minLength":1},
        "detail": {"type":"string","minLength":1},
        "n": {"type":"integer","minimum":1}
      },
      "additionalProperties": false,
      "allOf":[{"if":{"properties":{"code":{"enum":["missing_witness_reason","unknown_reason","tactical_retarget_on_new_contact"]}}},"then":{"required":["field","detail"]}}]
    },
    "support": {
      "type": "object",
      "required": ["expected","matched","usable_pairs","seed_clusters","baseline","candidate","reasons"],
      "properties": {
        "expected": {"type":"integer","minimum":0},
        "matched": {"type":"integer","minimum":0},
        "usable_pairs": {"type":"integer","minimum":0},
        "seed_clusters": {"type":"integer","minimum":0},
        "baseline": {"$ref":"#/$defs/exposure"},
        "candidate": {"$ref":"#/$defs/exposure"},
        "reasons": {"type":"array","minItems":0,"items":{"$ref":"#/$defs/reason"}}
      },
      "additionalProperties": false
    },
    "row": {
      "type": "object",
      "required": [
        "panel", "metric", "unit", "slice", "population", "method", "sources", "support", "baseline",
        "candidate", "paired_delta", "paired_distance", "cohort_delta", "w1", "jsd_bits", "ci_target", "ci95",
        "notes"
      ],
      "properties": {
        "panel": {"enum":["legacy","A","B","C","D"]},
        "metric": {"type":"string","minLength":1},
        "unit": {"type":"string","minLength":1},
        "slice": {"$ref":"#/$defs/slice"},
        "population": {"enum":["all_declared","matched_only"]},
        "method": {"enum":["per_run_delta","paired_distance","cohort_contrast","descriptive"]},
        "sources": {"type":"array","minItems":1,"items":{"$ref":"#/$defs/artifact"}},
        "support": {"$ref":"#/$defs/support"},
        "baseline": {"anyOf":[{"$ref":"#/$defs/quantiles"},{"$ref":"#/$defs/cohort"},{"type":"null"}]},
        "candidate": {"anyOf":[{"$ref":"#/$defs/quantiles"},{"$ref":"#/$defs/cohort"},{"type":"null"}]},
        "paired_delta": {"anyOf":[{"$ref":"#/$defs/quantiles"},{"type":"null"}]},
        "paired_distance": {"anyOf":[{"$ref":"#/$defs/quantiles"},{"type":"null"}]},
        "cohort_delta": {"anyOf":[{"type":"number"},{"type":"null"}]},
        "w1": {"anyOf":[{"type":"number","minimum":0},{"type":"null"}]},
        "jsd_bits": {"anyOf":[{"type":"number","minimum":0,"maximum":1},{"type":"null"}]},
        "ci_target": {"enum":["mean_delta","mean_distance","cohort_delta","w1","jsd_bits",null]},
        "ci95": {
          "anyOf": [
            {"type":"array","minItems":2,"maxItems":2,"prefixItems":[{"type":"number"},{"type":"number"}],"items":false},
            {"type":"null"}
          ]
        },
        "notes": {"type":"array","items":{"type":"string","minLength":1}},
        "opportunity_samples": {"type":"array","items":{"$ref":"#/$defs/unit_opportunity"}},
        "readouts": {"type":"array","items":{"$ref":"#/$defs/decision_readout"}}
      },
      "additionalProperties": false,
      "allOf": [
        {"if":{"properties":{"metric":{"const":"directive_execution_compliance_rate"}}},"then":{"properties":{"panel":{"const":"C"},"slice":{"properties":{"stage":{"const":"action_executed"}}}}}},
        {"if":{"properties":{"metric":{"const":"breach_effect_given_executed_fire"}}},"then":{"properties":{"panel":{"const":"C"},"slice":{"properties":{"stage":{"const":"settlement_outcome"},"intent":{"const":"breach"},"execution_bucket":{"const":"compliant_fire"}}}}}},
        {"if":{"properties":{"metric":{"const":"breach_capture_xcorr"}}},"then":{"properties":{"panel":{"const":"A"},"slice":{"properties":{"stage":{"const":"settlement_outcome"}}}}}},
        {"if":{"properties":{"metric":{"const":"capture_conversion"}}},"then":{"properties":{"panel":{"const":"C"},"slice":{"properties":{"stage":{"const":"settlement_outcome"}}}}}},
        {"if":{"properties":{"slice":{"properties":{"execution_bucket":{"const":"tactical_retarget_on_new_contact"}}}}},"then":{"properties":{"notes":{"contains":{"const":"受新敌情触发的合法转火/改道"}}}}},
        {"if":{"properties":{"slice":{"properties":{"execution_bucket":{"const":"tactical_retarget_on_new_contact"}}},"support":{"properties":{"reasons":{"contains":{"properties":{"code":{"const":"tactical_retarget_on_new_contact"}}}}}}}},"then":{"properties":{"slice":{"properties":{"selection_reason_code":{"const":"new_contact_retarget"}}}}}},
        {"if":{"properties":{"support":{"properties":{"reasons":{"contains":{"properties":{"code":{"const":"tactical_retarget_on_new_contact"}}}}}}}},"then":{"properties":{"notes":{"contains":{"const":"受新敌情触发的合法转火/改道"}}}}},
        {"if":{"anyOf":[{"properties":{"slice":{"properties":{"selection_reason_code":{"const":"unknown_reason"}}}}},{"properties":{"slice":{"properties":{"execution_bucket":{"const":"unknown_reason"}}}}},{"properties":{"support":{"properties":{"reasons":{"contains":{"properties":{"code":{"const":"unknown_reason"}}}}}}}}]},"then":{"properties":{"notes":{"contains":{"const":"原因未知"}}}}},
        {"if":{"properties":{"population":{"const":"all_declared"}}},"then":{"properties":{"method":{"const":"descriptive"}}}},
        {
          "if": {"properties":{"method":{"const":"per_run_delta"}}},
          "then": {"properties":{"paired_distance":{"type":"null"},"cohort_delta":{"type":"null"}}}
        },
        {
          "if": {"properties":{"method":{"const":"paired_distance"}}},
          "then": {"properties":{"paired_delta":{"type":"null"},"cohort_delta":{"type":"null"}}}
        },
        {
          "if": {"properties":{"method":{"const":"cohort_contrast"}}},
          "then": {"properties":{"paired_delta":{"type":"null"},"paired_distance":{"type":"null"}}}
        },
        {
          "if": {"properties":{"method":{"const":"descriptive"}}},
          "then": {"properties":{"paired_delta":{"type":"null"},"paired_distance":{"type":"null"},"cohort_delta":{"type":"null"}}}
        },
        {
          "if": {"properties":{"support":{"properties":{"usable_pairs":{"const":0}}}}},
          "then": {"properties":{"paired_delta":{"type":"null"},"paired_distance":{"type":"null"},"cohort_delta":{"type":"null"}}}
        },
        {
          "if": {"properties":{"ci_target":{"type":"null"}}},
          "then": {"properties":{"ci95":{"type":"null"}}},
          "else": {"properties":{"ci95":{"type":"array"}}}
        }
      ]
    },
    "warning": {
      "type": "object",
      "required": ["severity","code","run_id","round_window","exposures","evidence"],
      "properties": {
        "severity": {"const":"warning"},
        "code": {"enum":["no_global_combat","round_time_spike","empty_directives"]},
        "run_id": {"type":"string","minLength":1},
        "round_window": {
          "type": "array",
          "minItems": 2,
          "maxItems": 2,
          "prefixItems": [{"type":"integer","minimum":0},{"type":"integer","minimum":0}],
          "items": false
        },
        "exposures": {"type":"integer","minimum":0},
        "evidence": {"type":"array","minItems":1,"items":{"$ref":"#/$defs/artifact"}}
      },
      "additionalProperties": false
    }
  }
}
```

**逐机会原始记录。** `unit_opportunity` 可用作逐事件台账的记录合同，`opportunity_samples` 供汇总行链接实样。`validity_ref` 必须解析为指令起止的逻辑时点，`constraints_ref` 解析为当时完整约束，`candidate_set_ref` 解析为可审计的合法候选和分数/摘要。`gaps` 逐字段解释 null、不适用及未闭合证据；旧数据连机会键也无法确定时只保留命令事实和缺证的汇总行。语义校验对照国家、窗口、实体、前后态、选手返回点、输入消费时点及两阶段 `command_id`，不得仅凭键同名通过。

**字段约定。** `input_manifest` 包含预声明 pair_id、两臂 run_id、原始种子及三流初始化、剧本/资产标识、控制策略、预处理存档哈希、截止轮/终止原因、实际处理掩码和原始台账引用。`analysis.plan` 固定版本差异、走廊几何、窗口、意图映射、收益矩阵、分箱和种子分区。`sources` 指向原始输入或逐种子派生依据。缺表时可指向证明缺件的 run manifest。`analysis.witness_table` 绑定 §2.1 单一指标表。`coverage.ledger` 可按 metric、side、domain_key 反查每格所用见证及缺哪些区间。指标字典登记方法、单位、支持范围、原始/代理口径、适用阶段和删失规则。原始 JSON 仅用有限数，写文件拒绝 NaN/Infinity，排序稳定、计算不先舍入，Markdown 最后格式化。

`coverage` 按预声明 pair_id 互斥计数，`planned_pairs = identity_pairs + baseline_only + candidate_only + neither + invalid_pairs`。`identity_pairs` 只验证身份及初态。逐行 `usable_pairs ≤ matched ≤ expected`；`known_runs` 为能测该量的局数，`opportunities/successes` 只在能证明相应事件集合时取整数。`reasons.n` 数缺件或处置影响的该侧域数（域由 field/detail 及覆盖账标明），不是被猜出的事件数。对缺失见证输出 null，并用 `missing_witness_reason` 的 `field/detail` 标注未闭合账与域。`unknown_reason` 标明因果字段未知，`notes` 须含“原因未知”；其他阶段已有证据照常显示。已证新敌情转火时 `slice.execution_bucket=tactical_retarget_on_new_contact`、归因切片 `selection_reason_code=new_contact_retarget`，`notes` 含“受新敌情触发的合法转火/改道”。旧盘缺此探针时，可预声明同一桶并显示 null、原因未知，计数不得置零。`reason.code=tactical_retarget_on_new_contact` 仅计已证处置。哈希、事件绑定、分子分母及域闭合在 Schema 形状校验后作语义校验。

例如下列两个 `support.reasons` 项可同属法国 1823 一条未测的历史 C 行。另有原始命令证据的行可继续显示 III 的“开火”，其相对于上令的符合性仍待证。

```json
[
  {"side":"pair","code":"missing_witness_reason","n":1,"field":"directive_execution_compliance_rate","detail":"两个实验臂均缺单位接令及合法机会窗，条件分母未闭合"},
  {"side":"pair","code":"unknown_reason","n":1,"field":"selection_rationale.planner_owner","detail":"追踪盘只有命令和执行单位；原因未知"}
]
```

每条曲线展开为每个 `tau/checkpoint` 一行，热图为每个固定 `bin` 一行。`per_run_delta` 给配对差分布，`paired_distance` 给两条原始轨迹间距离的分布，`cohort_contrast` 给两臂队列估计及 `cohort_delta`，`descriptive` 给未配对边际。与方法无关的格置 null。未测归因行保留并注明原因。`ci_target` 与 `ci95` 同空或同现，区间端点有序。`stdev` 在 n=1 时空。对组内两两距离、熵和 NTI 只把独立种子计入 `seed_clusters`。`population=matched_only` 才可输出配对效应。`hard_receipt` 所述失败只在独立硬门禁出口裁决。

**Markdown 输出列形。** 两臂为法国种子 1823 的 T3（关 O）与 T4（全开），18R。同一输入对象供 JSON 和 Markdown 渲染。历史数值与虚构的探针验算例分别列出。

|面板 / 指标（单位）|范围 / 阶段 / 点|有效配对 / 种子|基线 p10 / p50 / p90|候选 p10 / p50 / p90|配对 Δ p10 / p50 / p90 或队列差|95% 区间|W1 / JSD|机会 / 缺测来源|
|---|---|---:|---|---|---|---|---|---|
|legacy · 期末城数（城）|法国 / 18R|1 / 1|32 / 32 / 32|25 / 25 / 25|−7 / −7 / −7|—|7 城 / —|同一初态，三 RNG 已回放|
|legacy · 期间夺城（次）|法国 / 18R|1 / 1|7 / 7 / 7|8 / 8 / 8|+1 / +1 / +1|—|1 次 / —|`seat_city_gains` 对应的原始易手/国家账|
|C · 破壳指令执行一致率|III / `breach`|0 / 0|—|—|—|—|— / —|1 对身份相符；单位接令与合法备选缺证，`unknown_reason`（原因未知）。|
|C · 已执行破壳射击战果率|IV / `compliant_fire`|0 / 0|—|—|—|—|— / —|F 集合及逐发后态缺证。炮兵出手顺序可复核。|
|C · 受新敌情触发的合法转火/改道|III / `tactical_retarget_on_new_contact`|0 / 0|—|—|—|—|— / —|双方均缺 `trigger_intel_delta` 绑定；例外数为 null。|

**探针语义验算。** 下列为 §2.6 Schema 的 `$defs/decision_readout` 实例，供 JSON 与下表共用。仅示范一个机会的字段投影，不带历史 run 身份。生产行的 `sources` 另须能定位 §2.1 四阶段的原始键、状态引用与封口见证。

```json
[
  {"order_received":"breach","selection_rationale":"directive_target_engaged","action_executed":"compliant_fire","settlement_outcome":{"fort_durability_delta":0,"hp_delta":0,"breach_effect":false},"notes":[]},
  {"order_received":"breach","selection_rationale":"directive_approach_maneuver","action_executed":"compliant_maneuver","settlement_outcome":null,"notes":[]},
  {"order_received":"breach","selection_rationale":"new_contact_retarget","action_executed":"tactical_retarget_on_new_contact","settlement_outcome":null,"notes":["受新敌情触发的合法转火/改道"]},
  {"order_received":"breach","selection_rationale":"budget_or_solver_fallback","action_executed":"command_execution_gap","settlement_outcome":null,"notes":["已证有遵令射击可选，合法改道依据已核无"]},
  {"order_received":null,"selection_rationale":"unknown_reason","action_executed":"unknown_reason","settlement_outcome":null,"notes":["原因未知"]}
]
```

|单机会读回|III 执行分子/分母|IV 射击效果分子/分母|保留的区别|
|---|---|---|---|
|原目标合法开火，已结算零伤、零破口|1/1|0/1|可证明执行合规；要把零伤归于某次随机减免，还需相应结算证据。|
|射程外，合法落到通畅射位|1/1|不适用|机动不增加已开火分母。|
|新敌情有证，合法转火|R 桶 1；主率不入样|原令 F 不入样|受新敌情触发的合法转火/改道。|
|本可遵令，回退后另选，无合法改道依据且该域闭合|0/1|原令 F 不入样|执行缺口 G。|
|旧盘只见射击或目标变动|—（原因未知）|—（缺条件分母）|可单独展示命令、易主或击杀事实。|

滞后曲线的小表固定四行 `τ=0,1,2,3`，列出每臂有效轮对/恒定序列数和 $r_\tau$ 分位带。相图与 BD 热图小表用 `坐标/类别、B 计数及占比、C 计数及占比、占比差、在险数`。告警另表用 `代码、run_id、回合窗、机会数、原始证据`。空格在 Markdown 显示“—”并留下原因，JSON 保留 null。对某行打开其种子、指令、真实结算和输入哈希即可复核。

## 3　算子消融与边际质量评估

### 3.1　因素、开关与合法反事实

`src/rules/combat_inputs.hpp::AiResearchAblation` 定义 `only_country/applies_to` 及各项谓词。`tools/duel_record.hpp` 解析主机 tuning，拒绝同一串中的不同单席消融国家。以下行号/符号对应现有 C++20。“拟增”表示现有 CLI 缺此反事实。矩阵中的 1 表示接通该因素，0 表示下表定义的回退。建议单一主机候选携带显式实验掩码，同一局只改焦点席位。每个实验输出**声明掩码、解析结果、各调用点实际命中次数**，探针须覆盖 `ai_plan.cpp` 中单位、顾问和通常 AI 的实际入口。

|因素|1 / 0 的实际差别与修改边界|首要可观察量|
|---|---|---|
|J 联合树仲裁|`theater_joint_tree.cpp::evaluate_theater_joint_tree/apply_theater_joint_plan` 对 `seat-ablate-joint-tree=S`。关闭仍计算可见性、信念、战区摘要，并返回 `ablate_joint_tree`。继续既有本地决策。外交、真实预算、玩家权力始终有效。|预备队有效部署、指令覆盖、跨区变更，分列无指令机会与主动回退。|
|R 波前 ETA 的排序信息|`theater_reachability.hpp::ReachabilityCache`，`theater_joint_candidates.cpp::pick_reachable_reserves` 359–372 行在合法备选中以 ETA 排序。拟增单席“ETA 排序中性”对照，只去掉排序键的 ETA，保留合法搜索、容量、同组备选及既有稳定 tie-break。记录两侧候选池。另做快波前与权威逐轮搜索同输入的等价/耗时对照。|排序的玩法收益看真实到达/承诺与质心。缓存优化的收益看时间及等价性。不允许关闭路径合法性来创造优势。|
|B 战区 DBN|`theater_belief.cpp::build_theater_belief_state` 读取 `seat-ablate-dbn=S`，比较既有退化路径与 DBN 信念。可见性、记忆来源、行动提交一律照常。固定 active recon 设置并记录。|消失接触的 Brier/位置误差、反应多样性、可知威胁下真实落子。|
|N DBN 负向更新|`theater_belief_propagation.cpp::run_belief_propagation_and_recon` 对已扫可见空格剔除质量并重新归一。`playthrough.cpp` 的 `belief-eval-world/DiffNoNeg` 只是离线诊断。拟增单席仅关闭负证据的后验重加权，保持相同迁移核、姿态与记忆输入。两臂的可见事实仍由 `query_epistemic_tile` 优先裁定。B=1 时比较才识别 N 的作用。|空走廊后隐蔽区质量转移、侦察时机、命令摆动。逐格后验总质量和迷雾隔离另作受控检查。|
|S SCSA 子战线|`theater_scsa.cpp::partition_sector_scsa_subfronts`、`ScsaPartitionResult` 和 `theater_scsa_geometry.cpp`。`seat-ablate-scsa-subfronts=S` 将分裂关掉，保留一条前线的地形、可达与地理特征。|子线成员变化与横跳、要隘相图及分裂的实际暴露数。|
|K 校准战斗模型|`calibrated_combat_model.hpp::CombatFeatureVector/CalibratedCombatModel::predict_all`，26 维特征。攻城/守线两个 logistic 头及三项回归头。`seat-ablate-calibrated-combat=S` 切回 Lanchester。该开关还影响 `theater_joint_tree.cpp:430–437` 的候选偏好和 `theater_joint_intel.cpp` 的评分。|相同状态/相同候选先离线比较 Brier、ECE、RMSE，实盘再报含候选生成在内的总效应。单独识别头的效应时，固定候选池且仅换预测头。|
|I 信息集搜索|`theater_ismcts.cpp::sample_belief_determinization/search_theater_actions` 对 `seat-ablate-ismcts=S`。条件包括战区模式、J、非 legacy、非 single-ply。关闭也影响 `theater_joint_tree.cpp:159,543–546` 的去重和根扩宽。|确定化次数、扩展节点、可行备选、承诺→实际和尾部战果。固定 96 节点额度，补一组同根候选/同额度的局面重评分测搜索本身。|
|C 联军目标|`theater_ismcts.hpp::CoalitionObjective`、`theater_joint_candidates.cpp::collect_coalition_objectives` 与 `theater_joint_intel.cpp`。拟增仅中和本方联军目标对候选/评分的输入，其余国家的真实行动、通行、补贴承诺和 `grant_diplomatic_aid` 照常。|相同盟军机会下援助/出征转化、海陆分层到达率。只在出现公共敌人与可协作目标的队列解释条件率。|
|O OEP 战术规划|`ai_oep_tactics.cpp::plan_oep_tactical_action`、`ai_oep_search.cpp::action_to_live_plan`、`ai_oep_rollout.cpp::simulate_ply1_genome/evaluate_flexible_horizon`。`seat-ablate-oep-tactics=S` 回退 `ai_plan.cpp` 既有 `plan_ai_engagement`。两臂沿同一命令提交入口。|III 指令执行一致率、IV 实结破壳/撤退/登陆、单次预算。记录未接战、Routine 跳过及失败回退。|
|A A3N 非对称抽象|O=1 时以 `seat-ablate-asym-abstraction=S` 对比 `classify_unit_tiers` 的 Pivotal/Active/Routine 分配与关闭抽象的搜索。保留同一 OEP、基因组容量与回合上限，额外记录实际评估节点/时间。`seat-ablate-flex-horizon=S` 可独立比较柔性展望，主矩阵始终固定。|单位级计算量、p95、关键单位出手次序、战线防御和进攻的差异。|
|M 将领协同|`commander_synergy.cpp::evaluate_sector_commander_synergy` 区分爵位、经验稳定性、指挥契合及功勋。`ai_oep_cluster.cpp::apply_commander_style` 将主将影响传至局部权重。拟增单席中和上述**决策贡献**，保留军官身份、实际战斗属性、任命、功勋与授奖结算。|同一任命下指令/落子是否分离、守桥与护翼机会的响应。若需区分两个消费点，使用“仅上层/仅下层/皆有/皆无”四格。|
|G V3.5 波前穿透梯度 · 待实现验证|首版限于有有效 `advance` 指令的局部陆上攻势。由合法波前、已观测/后验守备质量与 DBN 熵在冻结信息集 $I_0$ 上构造非负势 $\Phi_{I_0}(x)=P(x)/Q\ge0$（阵亡吸收态 $P(\dagger)=0$），固定根部存活槽 $\mathcal U_0$ 与权重 $w_u$，以无折扣整簇端点差 $\lambda\sum_{u\in\mathcal U_0}w_u[\Phi_{I_0}(z_u)-\Phi_{I_0}(x_{0u})]$ 注入 OEP 叶估值（详见 [G/U 工程蓝图](../v35-operator-formal-spec/EW4-V35-G-and-U-Operator-Engineering-Spec.md)）。同时记录三项路径成本与整簇分差。对照令 $\lambda=0$。缓存按信息集、图、战区、回合和掩码隔离，在局部热循环外预计算。V27 §七规定独立规则单元 <1,000 行。|比较 A 的滞后曲线、纵深速度、前锋暴露与 C 的落子转化。受控检查无路/迷雾不泄、有界无 NaN、闭环零增益、双候选支配界、零权重等价、OEP 两项 p95。若实盘不支持短视停滞假设则允许 $\lambda\to0$。任何具体城市/突破回合不作预期。|
|U V3.5 二梯队 `ETA <= 1` 的 Surge · 待实现验证|在联合树 COA 生成处提议 Surge。仅当有非重复占用、非前锋自身、能实际机动的第二个己方预备队，未占用玩家/他区承诺，按合法路线能在一个己方行动窗口到支援落点，方可入候选。记录 `reserve_id / slot / staging_tile / route / eta / conflict_reason`，再过 `validate_candidate_feasibility`。`route().turns` 的原地/在射程内可为 1，不能凭这一数值伪造实际二梯队到达。U=0 时只撤该种 COA。|暴露→合格→入选→实际接应→破壳/夺城及无效机会。合格条件是必要条件，满足后可选其他 COA。分别测 ETA 1、2、99/无路、同一 ID 重占、敌占目标不可落地、既有承诺及剩余行动不足。|

R、N、C、M 的独立对照及 G/U 开关均待实现，旧 `ablate-combined-arms` 会同时关破壳次序与掩护，`legacy_eval` 也会改变多处分支，均不能冒充单颗算子。主机读回每个席位的**有效**配置。将影响信念/评分的新增位纳入 `ai_plan.cpp` 的缓存键。预算、对手权重、基础价格和兵种目录固定，同一处理水平使用同一个可执行文件。另一侧 31 国可因战况不同作出不同反应，须固定的是其策略和参数。技术探针可用合法固定局面强制出现一次机会，正常对局保留从未触发的样本。

### 3.2　阶梯、留一与双因素交互

**预登记矩阵。** 记顺序 `J R B N S K I C O A M G U`。每个级别启用上一行全部因素再开一位，表内 0/1 顺序固定。`F=L13`。L11 是 V3.4 默认机制的候选兼容臂，需与冻结 V3.4 同初态回放/等价样本核实后才能如此解释。L0 仍有本地合法 AI、通行、动作结算、迷雾和回退。阶梯差是沿这条构成顺序的增量。

|阶梯|掩码|本次恢复|最接近的解释|
|---|---|---|---|
|L0|`0000000000000`|本地合法基线|基础战斗和经济都能推进|
|L1|`1000000000000`|J|本地→国家仲裁|
|L2|`1100000000000`|R|可行预备队的 ETA 排序|
|L3|`1110000000000`|B|接入信念，N 仍关闭|
|L4|`1111000000000`|N|同 DBN 加入负向观测|
|L5|`1111100000000`|S|单线→有界分线|
|L6|`1111110000000`|K|同分线启用校准模型|
|L7|`1111111000000`|I|固定预算增加信息集搜索|
|L8|`1111111100000`|C|接纳合格联军目标|
|L9|`1111111110000`|O|接入 OEP，A 仍关闭|
|L10|`1111111111000`|A|同 OEP 启用分层抽象|
|L11|`1111111111100`|M|既有跨层将领作用|
|L12|`1111111111110`|G|只加穿透势|
|L13|`1111111111111`|U|梯度与 Surge 均启用|

**留一剔除（LOO）。** 对 `J,R,B,N,S,K,I,C,O,A,M,G,U` 每一位各建一行 `F\i`，只翻该位。固定预算、工具链、阵营和处理前状态。按种子同时输出 $\Delta_{\rm ladder}=Y(L_k)-Y(L_{k-1})$ 和 $\Delta_{\rm full}=Y(F)-Y(F\setminus i)$。前者描述底座较弱时的贡献，后者描述完整栈对此能力的依赖。关闭 J 时 I/U 的树上作用、关闭 O 时 A/G 的局部作用、关闭 B 时 N 的后验作用会随父层一起失去暴露。此时 LOO 估计父层连同下游的总效应。需要直接效应时在两臂都关闭相关子项后比较，并报告有效调用数。S、K、M 的其他消费者按实际 trace 判断。处理实际未分开时标 `not_identifiable`，不得解释为算子无效。

**正交四格。** 对预登记的两因素 $a,b$，其余因素固定，四格同种子计算 $I_{ab}=Y_{11}-Y_{10}-Y_{01}+Y_{00}$，给有单位的效应、方向、逐席区间和机会数。对熵、NTI 和热图，按种子簇重建四个队列再做同一对比。只看全开对全关无法给出此项。

|四格与单独新增的组合|预期能回答的机制问题|
|---|---|
|G×U 的 00=L11、10=L12、01=`F\G`、11=F|相同破壳机会中，梯度能否在二梯队接应时改变真实深度或把相关峰从当轮移到下一轮？哪组种子出现相反方向？|
|S×K，加 `F\{S,K}`|分线是否改变模型使用的地形/部队构成，及其带来的守线概率与实际改令？|
|N×I，加 `F\{N,I}`，保持 B、J 开启|负向观测对落子的作用在单世界/多确定化搜索中相差多少？|
|C×M，加 `F\{C,M}`|相同盟军请求及合法预算下，将领影响是否改变接令到抵达的转化？|
|J×O，加 `F\{J,O}`|完整宏观仲裁与战术执行两个子系统的总交互。要定位直接语义传递，可固定 G/U、A/I 及命令机会，重放相同上层输入，记录 OEP 与本地回退。|

14 个阶梯，13 个 LOO（去 U 已与 L12 重合），再加 4 个双关臂，每个种子/席位共 **30 个唯一掩码**。G×U 的四格已经包含在内。建议将固定候选重评分、将领上下层拆分及 R 的快/精确等价作为按需要追加的局面实验，各自独立标记增量成本。给每个算子至少一张条件增量/全栈依赖卡和一条可追溯的中间证据。若 G×U 改变夺城却没有改变出令、合法接应暴露或实结破壳，先复核路径和分层，暂不把变化归给接应机理。

### 3.3　Stage 0、抽样、运行成本与放行次序

**总体。** 主比较用 `world1805-theater.btl` 的全球征服、steady、enhanced/enhanced，法国 0、英国 1、奥地利 2 三席分别代表大陆攻势、海上投射和受压防御。三席各自估计，等权合并另列。海地 31 的受援/客军、莱茵/多瑙河走廊、特定海峡及印度洋等稀有机会可设独立局面层。不得把特意选出的高机会局混入自然频次。若扩展到目标霸权或换地图，重新建 stratum。
**Stage 0 — 既有 296+6 局实盘回填与乌尔姆/威尼斯双案探针核验（零新增大矩阵算力）。**

|阶段|输入与工作量|实际放行凭据|
|---|---|---|
|0a · 历史回填，0 次引擎运行|从 P 的清单清点 296 局，v2 读法直接读取其中 24 个席位–种子配组 × 8 个 D×J×O 掩码 = 192 局，另读 6 份单位身份 trace。其余干预、霸权目标、角色交换各有总体。|发布 A 路径、B 方略、C 可见的预备队数与执行/效果缺证、D 配对分布及分母。复查乌尔姆步炮换序、威尼斯预备队改派。三项诊断逐字段返回实证或 `unknown_reason`；时间相邻不能给改令补原因。附录给出本次单路回填实数。正式读取器还须复现该收据并通过 §3.4 的跨入口见证测试。[历史基线与双案](./Stage0-Historical-Replay-Audit.md)|
|0b · 双案定点，2–6 次单局运行，目标墙钟 <10 分钟|接好只读探针后，仅取乌尔姆 `fra-1823 / fra-1841`、威尼斯 `fra-1823 / aus-1841` 的同臂检查点。法国 1823 全开一盘覆盖两案；三种全开身份各一对 probes-off/on 即 6 次。定点从 `fra-1823-full` R1 steps 4–8 及奥席 R1→R3 改派、`fra-1841-full` R1 steps 6–7 / R2 steps 554–555、`aus-1841-full` R3 step 1207 的本地防守与 R4 国家分配复查。固定调参、三流初值和比较截止步。|在同一真实决策入口重算该手，逐字节比同窗 `commands.tsv / final.ew4save`，逐流比 BattleRandom、PlatformRandom、StrategyRandom；与历史完整盘比终存须走到其原截止步。给出候选清单/合法性状态引用、权威 owner/回退路径、实际驱动改令的视野或 belief 增量。能证明无增量时记已核无；无法识别的反事实仍为原因未知。回放中顾问席若仅 `apply` 已录命令，须改用真实 `advise` 观察入口复验。顾问的独立 RNG、`advisor_order`、`ignored` 与引擎排队状态也要恢复；无法独立验证中间状态时，由初存经真实顾问入口重走前缀。时间为排程预算，未实测；保存耗时与未通过项。|

|用途|建议种子与局数|如何保持拟合外|
|---|---|---|
|仪表试点 · 仅在 0a 与 0b 均通过后启动|8 种子 × 3 席 × 4 个 G/U 组合 = **96** 个 16R 录制。另用小棋盘逐因素激活。|验实际暴露、四阶段绑定、各入口同口径、算力和种子级差值方差。可调探针的 8 个种子从主推断中排除。|
|锁定的主比较 · 仅在 96 局试点通过后启动|24 个新的战役种子 × 3 席 × 30 臂 = **2,160** 个 16R 录制，各自另做回放。|整组 30 臂使用同一组 24 种子。24 是预估资源档，逐席尾部分位只约 2–3 个样本支撑，须标注。若需精度，按试点配对标准差 $s_\Delta$ 和预设半宽 $h$，预算估计 $n\approx(1.96s_\Delta/h)^2$。可预登记扩大到 48 或 64，扩样决定依据为精度/算力，不依据指标方向。|
|中后期与右删失|相同 24 种子 × 3 席 × 4 个 G/U 组合 × 36R = **288** 个录制。另留 8 个未开启种子 × 3 席 × 2 个锁定候选 × 120R = **48** 个长局。|36R 的晚期窗为 R26–36。同初态续录并核对 R16 前缀时，可复用已核验的前缀，按一局计。120R 仍未终局者保留截尾，勿据此宣称胜率或必然统一。|
|非传递与 BD 专项|如沿用历史五种方略，两个版本 × 5×5 配置 × 2 套角色映射 × 8 种子 = **800** 个 20R 观测。BD 例为 48 个固定基因型 × 8 种子 × 2 版本 × 1 焦点席 = **768** 个 16R 观测。|用共同的独立种子、候选库与锁定收益。五方略沿用 `balanced/continental_push/defensive_depth/maritime_flank/coalition_support`。`duel_record.hpp` 的 `seat-doctrine=<seat>:<name>` 允许记录两方角色。按实验定义显式配置其余阵营。角色交换控制先手/国家差异。逐方向都有实盘样本，再计算 α-Rank/Hodge。BD 缺尝试台账可先发布精英占格。单焦点结果只覆盖该席。|

两个角色映射必须对应真正不同的局面设置，例如焦点控制席分别设 0 和 1，并各自保留两方向方略格。仅转置已经完备的 5×5 矩阵时总量为 400 局，记录为一次实盘，相同轨迹不可为换位效应提供第二份见证。换焦点本身也不能证明人机规则对称。专项可比较两版本全局默认栈，单席干预则另建矩阵并标出作用国。

种子表建议从固定实验名称和递增计数器取 SHA-256，取前 4 字节大端无符号整数，去重后剔除训练、调参、已公开复核及试点清单再分区。先提交只读 manifest 摘要，后读取结果。允许全 `uint32`，含 0。`advisor_seed` 只负责顾问变体。至少排除已见的 Wave 21 `1830–1832`、技能例 `1823`、历史 24 配组的 `1841..1848`、事后校准 `1808/1811/1812/1815`、旧方略矩阵 `1818/1819`，并从训练语料/既有研究 manifest 补齐实际并集。96 局试点和主矩阵均先排除上述旧种子，主矩阵另排除试点种子。三席共享同一战役种子不增加独立 seed 数。需要调整权重时，将已揭盲组归入开发集，保留下一批盲测。不同初态的历史旧数据可展示描述性参考。

**时间估算可复算。** `E/run_wave21_final_verify.py::run_obs` 的 `wall_sec` 仅计 observe，历史六 worker 负载下九个 16R 录制为 79.42–88.66 秒，中位数 85.55 秒。独立审计 `E/wave21-contract-audit-scratch/independent-r1/logs/rp-unseen_*16r.log` 九份回放为 44.391–97.563 秒，中位数 90.234 秒。另一个不争用的法国 10R 样本录制为 22.19 秒。以下取前两项中位数之和作**单占用执行槽**估值，这两批测量的机器负载有差别。总时长 878.8 秒含其他 Wave 21 阶段，不能除以九作单局预算。

$$
H_{\rm slot}=N_{\rm runs}(85.55+90.234)\,(R/16)\,1.25/3600,\qquad
H_{\rm wall}=H_{\rm slot}/(4\times0.8).
$$

1.25 为规划中的探针 I/O、聚合和重试余量。4 worker、80% 利用率为排程假设。这里的槽时含等待/I/O，与 CPU 核时有别。新增记录、OEP 分支频率和晚期单位密度会改变单轮耗时，长局第一次取得实测后按早中晚各自的秒/轮重估。

|批次|局数 × 回合|含回放与余量的槽时|预计墙钟|
|---|---:|---:|---:|
|0a 历史回填|0 个新局|只读既有台账|不占引擎执行槽|
|0b 双案定点|2–6 个同窗单局|单独计量|目标 <10 min，待实测|
|试点 G/U 四格|96 × 16|5.9 h|1.8 h|
|主矩阵|2,160 × 16|131.8 h|41.2 h|
|36R 四格，按从头录制计|288 × 36|39.6 h|12.4 h|
|正式长局，线性基准|48 × 120|22.0 h|6.9 h。若后段总成本达到线性估算两倍，约 13.7 h|
|五方略专项|800 × 20|61.0 h|19.1 h|
|BD 专项示例|768 × 16|46.9 h|14.6 h|

试点、主矩阵与 36R 合计约 **177.3 槽时 / 55.4 小时墙钟**，未含 0b 定点、长局、两个专项及第一层隔离基准。若另让冻结 V3.4 主机覆盖 24 种子三席以校验 L11 的兼容性，增加 72 个 16R 约 4.4 槽时。Wave 21 九个原始目录每局约 3.83–3.88 MiB。主矩阵仅旧台账约 8.1 GiB，逐事件新探针容量按试点实测外加。硬计时专用机器/时段，批量录制和回放错开硬基准。任何复用须依赖相同 run 身份及完整前缀收据。未启动的工作不预记节省。

### 3.4　实现顺序与交付验收

|顺序|维护入口与产物|能判定完成的证据|
|---|---|---|
|0a. 固化读法并回填|复用 `tools/endgame_core/io_and_identity.py` 等源盘身份逻辑，登记每个 `metric_id → required_ledgers + domain_closure_predicate`。唯一 `witness(...)` 供 producer、native、single、batch、cohort_manifest 及冻结导出复核共用；v1 仍由原入口供应。|按 §3.3 重现 192+6 的 A/B/C/D 与双案。跨账本 prefix/subset sweep 对每张必需账、每个候选等价见证及可选账自动测下列反例；历史数据只读。直到各路 JSON 的数值、分子、分母、覆盖、null 原因与 Markdown 一致才签收。|
|0b. 先接四阶段只读探针，定点复验|在国家选案、指令消费、实际选手返回/回退、权威提交、结算及顾问落子入口写同键见证。先只复演 §3.3 的两个历史案。|两案每项已知事实可回链，先前未知的合法集、owner、实际触发输入有可检查状态引用。确定的等待、无新接触与不可识别反事实可区分。两开关命令带和终存字节相同，三 RNG 逐流相同。错绑 unit/step 必须显式失配。|
|1. 试点准备与 96 局 G×U|0a+0b 通过后接 G/U 候选和试点所需对照。按 §1.2 将自然分支下沉为观测，保留合法性、权限、恢复、迷雾和性能门禁。按锁定的试点清单运行。|受控拒绝/恢复成立；试点按臂给出触发、未暴露、回退、耗时和缺证原因，且读取能区分零伤、合法转火、执行缺口与原因未知。自然局可合法不触发某算子。|
|2. 锁定 2,160 局主矩阵|补齐 R/N/C/M 新独立对照并通过对应受控门禁，仅在 96 局试点签收后沿 observe→replay→原始台账→聚合链执行 §3.3 主清单。|回放、有效配置、初态、30 臂与计划种子可逐一对账。局部缺证隔离对应格，失败保留 run_id，重试另记 attempt_id。玩法分布与告警不决定合入或放行。|
|3. 给 Owner 的质量判断|每颗因素显示比较背景、实际机会数、主要指标与区间、最受影响的席位/阶段、反向样本、交互及算力。从单元格可回到两臂同处开局与第一次语义分歧。|可以分别回答“机制有没有违规”“在哪些局势改变决策”“代价是多少”“哪些种子支持相反解释”。证据不足的因素保留不可识别标记。若需选择玩法方向，由 Owner 根据这些取舍裁决。|

**跨账本自动回归。** 固定完整样本及独立算出的金值，按指标声明枚举必需/等价/可选账本，逐一截到表头、首行前后、焦点窗封口前后、末国/末行前后、CR/LF 或半字段；再删中间国家、轮、机会、结算行，做多账互缺及恢复。每一输入分别走 native、fresh single/batch、frozen single/batch + source re-verifier，再由 cohort_manifest 聚合各形态，核对两种渲染。逐格不变量是已闭合域保留原数值及完全相同的分子分母，未闭合域输出 `null + missing_witness_reason`；单纯接收可选表头不能撤回独立已闭合证据。无法归因的选择同时输出 `unknown_reason`。必须捕获“截去合法机会却提高一致率”“只剩成功后态却提高战果率”“缺 IV 抹去 III”“缺最后一国改变全图归一化”“他国残行抹去已知焦点工作量”。冻结导出若有独立可验证且仍符合该域的完整见证，保留并注明来源；只有旧数字或哈希不能补全源行。对照还须包括完整零事件、零机会、部分对、真零差、错贴导出和恢复全件。该测试约束工具对已观察事实的陈述。

本次只读修订交付本规格和 [Stage-0 历史取证收据](./Stage0-Historical-Replay-Audit.md)。`src/` 按仓库 LF 规则与 Wave 21 提交 `2a4c9194eedcd65cb71652c3d87d903a5a206b9d` 一致。Wave 60 单独修复 Python 评估器对残缺记录的处理。G（波前穿透梯度）与 U（二梯队 `ETA <= 1` Surge）的玩法质量，留待 Stage 0 之后实现并实测。
