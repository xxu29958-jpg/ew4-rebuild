# 算法复用清单

按[迁移合同](ALGORITHM-PORTABILITY.md)逐项查找接入点。可复用模块有 39 个 C++20 头文件和 39 个 Python 研究模块（不含包入口）。下表链接一个实际消费者或沿其调用链使用的入口。一行可以包含多种方法，两边不必使用全部方法。导出采用左栏相对名称，详见[最小交付](../examples/dispatch/README.md#按需取出公共代码)。

[实局入口与缺口](../evidence/ai-coordination-20261212/uptake265.md)区分接入头文件、在冻结预算的观察样本中执行、改变评价和影响真实命令。下面的研究接入、演示与测试不据此推定为实盘采用。

## 决策与搜索

| 模块 | 公共计算 | 1805 | Relay | 边界及对照 |
|---|---|---|---|---|
| [search/bounded_search.hpp](../src/search/bounded_search.hpp) | 有限树、初筛与组合调度 | [theater_ismcts](../src/rules/theater_ismcts.cpp) | [planner](../examples/dispatch/planner.cpp) | [对照](../evidence/ai-coordination-20261212/portfolio84.md) |
| [search/panel_search.hpp](../src/search/panel_search.hpp) | 共同抽样、逐轮淘汰、[同一推演的回应证据](../evidence/ai-coordination-20261212/history178.md)、费用回传 | [theater_ismcts](../src/rules/theater_ismcts.cpp) | [planner](../examples/dispatch/planner.cpp) | [对照](../evidence/ai-coordination-20261212/headroom94.md) |
| [search/recourse.hpp](../src/search/recourse.hpp) | 离散观察等价类、共同后续处方和原生整数风险 | 仅离线，第三层未覆盖全体策略 | [配送末三班](../examples/dispatch/recourse_test.cpp) | [完整面板](../evidence/ai-coordination-20261212/freedom233.md) |
| [search/continuation.hpp](../src/search/continuation.hpp) | 最优联合延续、前缀代价与同分计数 | [联合指令](../src/rules/theater_commitment.hpp) | [出车与分配](../examples/dispatch/planner.cpp) | [两种规则](../evidence/ai-coordination-20261212/screen153.md) |
| [search/conditional_changes.hpp](../src/search/conditional_changes.hpp) | 完整方案的双向变化、条件交集、配对差界 | 共同决选的整数回报 | 同账单的配送方案 | [独立夹具](../tests/conditional_changes_test.cpp) |
| [search/conditional_table.hpp](../src/search/conditional_table.hpp) | 只读分层表 | [joint-values](../tools/playthrough.cpp) | [values](../examples/dispatch/play.cpp) | [核对](../evidence/ai-coordination-20261212/against153.py) |
| [search/results.hpp](../src/search/results.hpp) | 候选、访问、阶段、试算记录 | [theater_joint_tree.hpp](../src/rules/theater_joint_tree.hpp) | [planner.hpp](../examples/dispatch/planner.hpp) | [对照](../evidence/ai-coordination-20261212/portfolio84.md) |
| [search/shared_returns.hpp](../src/search/shared_returns.hpp) | 共用回报的最坏分差、受约束选择与见证 | 共同决选归档 | 配送同一复核 | [双原型](../evidence/ai-coordination-20261212/bounds168.md) |
| [search/paired_replies.hpp](../src/search/paired_replies.hpp) | 同一情景两路访问复用 | [调度入口](../src/search/bounded_search.hpp)，实际复用另看配对条件 | [配送树](../examples/dispatch/tree_test.cpp) | [逐层对照](../evidence/ai-coordination-20261212/layers225.md) |
| [search/paired_bounds.hpp](../src/search/paired_bounds.hpp) | 同一情景内有差值约束的两份方案，含连续证书和整数外界 | [固定共同决选](../evidence/ai-coordination-20261212/paired197.md) | 仅离线，配送与市集 | [独立验算](../tests/paired_bounds_test.cpp) |
| [search/risk_bounds.hpp](../src/search/risk_bounds.hpp) | 残缺共同样本的上下界 | [归档核对](../evidence/ai-coordination-20261212/ranges144.md) | 无在线调用 | [独立反例](../tests/risk_bounds_test.cpp) |
| [search/risk.hpp](../src/search/risk.hpp) | 经验分布下尾均值与风险合成 | [theater_ismcts](../src/rules/theater_ismcts.cpp) | [planner](../examples/dispatch/planner.cpp) | [对照](../evidence/ai-coordination-20261212/transfer75.md) |
| [search/adversary.hpp](../src/search/adversary.hpp) | 预算内对手回应、延伸、空查询与状态复用 | [ai_oep_rollout](../src/rules/ai_oep_rollout.cpp)、[theater_forward_model](../src/rules/theater_forward_model.cpp) | [planner](../examples/dispatch/planner.cpp)、[车辆筛选](../tests/forecast_test.cpp) | [空查询](../evidence/ai-coordination-20261212/opportunity126.md)、[正式计费](../evidence/ai-coordination-20261212/response110.md)、[离线延伸复用与双方应对](../evidence/ai-coordination-20261212/priority121.md) |
| [search/assignment.hpp](../src/search/assignment.hpp) | 可达分配、准入与按承诺去重 | [theater_joint_tree](../src/rules/theater_joint_tree.cpp) | [catalog](../examples/dispatch/catalog.cpp) | [对照](../evidence/ai-coordination-20261212/root115.md) |
| [search/group_selection.hpp](../src/search/group_selection.hpp) | 先按组比较，再为有机会胜出的组求解 | [ai_production_plan](../src/rules/ai_production_plan.cpp) | [generate](../examples/dispatch/generate.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |
| [search/deferred_reviews.hpp](../src/search/deferred_reviews.hpp) | 原比较结束后按不同义务和已付类复评 | [ai_oep_tactics](../src/rules/ai_oep_tactics.cpp) | [两家公司分别结算](../examples/dispatch/priority_test.cpp) | [完整历史核对与退化](../evidence/ai-coordination-20261212/reviews227.md) |
| [search/evolution.hpp](../src/search/evolution.hpp) | 筛选、重排、精英与父代、深入复评 | [ai_oep_tactics](../src/rules/ai_oep_tactics.cpp) | [generate](../examples/dispatch/generate.cpp) | [补位复核](../examples/dispatch/priority_test.cpp)、[入城由原游戏定义](../evidence/ai-coordination-20261212/entry111.md) |
| [search/permutation.hpp](../src/search/permutation.hpp) | 受限序列交叉、变异与先释放后占用 | [ai_oep_search](../src/rules/ai_oep_search.cpp) | [generate](../examples/dispatch/generate.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |

## 数值、空间、概率与表现

| 模块 | 公共计算 | 1805 | Relay | 边界及对照 |
|---|---|---|---|---|
| [algorithms/random.hpp](../src/algorithms/random.hpp) | 确定性抽样、分流、组合散列 | [strategy_random.hpp](../src/rules/strategy_random.hpp) | [rules](../examples/dispatch/rules.cpp)、[编号取样](../examples/dispatch/scenarios_test.cpp) | [对照](../evidence/ai-coordination-20261212/transfer75.md)、[争单](../evidence/ai-coordination-20261212/scenarios124.md) |
| [algorithms/probability.hpp](../src/algorithms/probability.hpp) | 离散后验、整数舍入与状态转移 | [theater_belief](../src/rules/theater_belief.cpp) | [belief](../examples/dispatch/belief.cpp) | [对照](../evidence/ai-coordination-20261212/transfer75.md) |
| [algorithms/mixture.hpp](../src/algorithms/mixture.hpp) | 互斥解释、负观测、来源边缘分布 | [theater_belief](../src/rules/theater_belief.cpp) | [traffic](../examples/dispatch/traffic.cpp) | [配送前向在线，来源追溯离线](../evidence/ai-coordination-20261212/mixture112.md) |
| [algorithms/graph.hpp](../src/algorithms/graph.hpp) | 连通、可达、半径与有界距离 | [theater_belief_propagation](../src/rules/theater_belief_propagation.cpp) | [belief](../examples/dispatch/belief.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |
| [algorithms/distance_snapshot.hpp](../src/algorithms/distance_snapshot.hpp) | 有界距离的增量变化、可达终点 | 公开可见范围内的单点封闭 | 有向路网时间变化 | [条件复核](../evidence/ai-coordination-20261212/future161.md) |
| [algorithms/cohort.hpp](../src/algorithms/cohort.hpp) | 可识别成员的数量、容量和占用，比较调动前后 | [离线名册](../evidence/ai-coordination-20261212/shadow260.py) | [异构名册核算](../tests/allocation_test.cpp) | [身份与支持量](../evidence/ai-coordination-20261212/mass260.md) |
| [algorithms/single_payments.hpp](../src/algorithms/single_payments.hpp) | 互斥申领的单次支付上限 | [按原序扣重](../src/algorithms/ordered_terms.hpp) | 离线联合权利对照 | [真实同档和单价](../evidence/ai-coordination-20261212/rights254.md) |
| [algorithms/ordered_terms.hpp](../src/algorithms/ordered_terms.hpp) | 按原顺序重组已付的独立分量 | [局部效果](../src/rules/theater_forward_internal.hpp) | [市集](../examples/fair/changes.cpp) | [顺序对照](../tests/shared_draw_test.cpp) |
| [algorithms/replenishment.hpp](../src/algorithms/replenishment.hpp) | 离散补货、分账、现金前缀和中断 | [期初存量](../src/rules/ai_front_economy.cpp)和[整批购粮试验](../src/rules/ai_food_renewal.hpp) | [装运成本](../examples/dispatch/working_capital_test.cpp) | [整批采购](../evidence/ai-coordination-20261212/liquidity236.md) |
| [algorithms/switching.hpp](../src/algorithms/switching.hpp) | 可见信号到达前预测、风格转换与失去支持 | [记忆消融](../evidence/ai-coordination-20261212/history238.cpp)为问题定位，未替换五态推断 | [对手响应](../examples/dispatch/adaptation_test.cpp) | [切换试验](../evidence/ai-coordination-20261212/adapt238.md) |
| [algorithms/matching.hpp](../src/algorithms/matching.hpp) | 一对一分配的移除损失、增量与改派见证 | [经济条件试验](../src/rules/ai_service.hpp) | [临时调度](../examples/dispatch/matching_test.cpp) | [报价边界](../evidence/ai-coordination-20261212/service237.md) |
| [algorithms/connection.hpp](../src/algorithms/connection.hpp) | 单目标逆向费用上界与未知 | [下次恢复](../src/rules/ai_oep_supply.cpp) | [发货截止](../examples/dispatch/deadline.hpp) | [双域对照](../evidence/ai-coordination-20261212/allowance231.md) |
| [algorithms/conditional_paths.hpp](../src/algorithms/conditional_paths.hpp) | 按原始条件求最低费用及全部并列末边，区分未求完与不可达 | [通路恢复](../src/rules/supply_projection.cpp) | [配送延误与通行](../evidence/ai-coordination-20261212/compare229.cpp) | [独立夹具](../tests/conditional_paths_test.cpp)和[复核](../evidence/ai-coordination-20261212/links229.md) |
| [algorithms/partition.hpp](../src/algorithms/partition.hpp) | 带权二中心与局部归属 | [theater_scsa](../src/rules/theater_scsa.cpp) | [catalog](../examples/dispatch/catalog.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |
| [algorithms/wavefront.hpp](../src/algorithms/wavefront.hpp) | 小整数有向边的反向距离 | [ai_oep_wavefront](../src/rules/ai_oep_wavefront.cpp) | [network](../examples/dispatch/network.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |
| [algorithms/itinerary.hpp](../src/algorithms/itinerary.hpp) | 单程有序展开、定长前沿和多期路线 | [theater_reachability.hpp](../src/rules/theater_reachability.hpp) | [timetable](../examples/dispatch/timetable.cpp) | [配送只用于时刻表和条件核验](../evidence/ai-coordination-20261212/transit117.md) |
| [algorithms/allocation.hpp](../src/algorithms/allocation.hpp) | 容量、分摊、重复绑定、[调拨守恒](../evidence/ai-coordination-20261212/enemy128.md)与抵达估值 | [country_turn](../src/rules/country_turn.cpp) | [catalog](../examples/dispatch/catalog.cpp) | [对照](../evidence/ai-coordination-20261212/methods80.md) |
| [algorithms/cover.hpp](../src/algorithms/cover.hpp) | 两项前置条件和同一来源不可重复分配 | [ai_oep_clearance](../src/rules/ai_oep_clearance.cpp) | [regions](../examples/dispatch/regions.cpp) | [配送为离线可行性审查](../evidence/ai-coordination-20261212/cover108.md) |
| [algorithms/forecast.hpp](../src/algorithms/forecast.hpp) | 相对价值、概率、特征转换与连续量 | [theater_scsa_geometry](../src/rules/theater_scsa_geometry.cpp) | [outlook_test](../examples/dispatch/outlook_test.cpp) | [配送报价用期望值，跨期预测离线](../evidence/ai-coordination-20261212/vectors116.md) |
| [algorithms/bayesian.hpp](../src/algorithms/bayesian.hpp) | 标准化、逻辑回归、岭回归与不确定性 | [calibrated_combat_model](../src/rules/calibrated_combat_model.cpp) | [estimate.hpp](../examples/dispatch/estimate.hpp) | [对照](../evidence/ai-coordination-20261212/deployment114.md) |
| [algorithms/motion.hpp](../src/algorithms/motion.hpp) | 运动采样与转向插值 | [battle_motion](../src/presentation/battle_motion.cpp) | [network](../examples/dispatch/network.cpp) | [仅用于表现](../evidence/ai-coordination-20261212/methods80.md) |

## 训练、校准与对照研究

本组全部为离线工具。复核入口直接使用研究记录。正式客户端不加载 Python、外部模型或实验数据。

| 模块 | 公共计算 | 1805 | Relay | 边界及对照 |
|---|---|---|---|---|
| [strategy_lab/awards.py](../tools/strategy_lab/awards.py) | 授权、合取条件和领取界 | [设施反例](../evidence/ai-coordination-20261212/proof254.py) | [通用试验](../tests/portable_awards.py) | [单次支付](../evidence/ai-coordination-20261212/rights254.md) |
| [strategy_lab/common_mass.py](../tools/strategy_lab/common_mass.py) | 共同世界与联合支付差界 | [离线复算](../evidence/ai-coordination-20261212/proof254.py) | [通用试验](../tests/portable_awards.py) | [同源约束](../evidence/ai-coordination-20261212/rights254.md) |
| [strategy_lab/channels.py](../tools/strategy_lab/channels.py) | 同一信息下决策交集和缺少的区分 | [解码](../evidence/ai-coordination-20261212/decoder252.py) | [配送](../evidence/ai-coordination-20261212/relay252.py) | [信号检验](../evidence/ai-coordination-20261212/channels252.md) |
| [strategy_lab/joint_regret.py](../tools/strategy_lab/joint_regret.py) | 同一执行规则的联合遗憾与容量 | [遗憾](../evidence/ai-coordination-20261212/regret252.py) | [配送](../evidence/ai-coordination-20261212/relay252.py) | [上层与执行](../evidence/ai-coordination-20261212/channels252.md) |
| [strategy_lab/batches.py](../tools/strategy_lab/batches.py) | 分组计费、复用后实付、可比样本与整数下尾 | [联合决策审计](../evidence/ai-coordination-20261212/audit145.py) | [adapter](../examples/dispatch/adapter.py) | [分流和费用](../evidence/ai-coordination-20261212/budget145.md) |
| [strategy_lab/stopping.py](../tools/strategy_lab/stopping.py) | 首用费用、有序最低起额和提前停止 | [穷举](../evidence/ai-coordination-20261212/atom222.py) | [独立对照](../tests/portable_stopping.py) | [计费与反例](../evidence/ai-coordination-20261212/prefix222.md) |
| [strategy_lab/visits.py](../tools/strategy_lab/visits.py) | 逐访路径、部分回应和费用 | [联合决策审计](../evidence/ai-coordination-20261212/audit145.py) | 独立路径观测 | [逐访](../evidence/ai-coordination-20261212/visits137.md) |
| [strategy_lab/slices.py](../tools/strategy_lab/slices.py) | 单轮未知需求的最坏缺口 | [诊断](../evidence/ai-coordination-20261212/slices138.md) | 未改变配送调度 | 仅离线 |
| [strategy_lab/partial_pooling.py](../tools/strategy_lab/partial_pooling.py) | 分组估计与部分共享 | 单位观测 | 配送数据 | [共同对照](../evidence/ai-coordination-20261212/sharing142.md) |
| [strategy_lab/continuation.py](../tools/strategy_lab/continuation.py) | 联合延续的条件最优值、替换与误差 | 国家、战区、目标和指派 | 车队、任务和用车 | [共同延续](../evidence/ai-coordination-20261212/hierarchy150.md) |
| [strategy_lab/contingent.py](../tools/strategy_lab/contingent.py) | 角色权限、联合可执行性、完整见证与中断边界 | [交接反例](../evidence/ai-coordination-20261212/freedom233.md) | [同表复核](../examples/dispatch/recourse.py) | [处方测试](../tests/portable_contingent.py) |
| [strategy_lab/resupply.py](../tools/strategy_lab/resupply.py) | 跨期支付、限量补货与可行收据 | 仅离线验证 | 同左 | [补货测试](../tests/portable_resupply.py) |
| [strategy_lab/identification.py](../tools/strategy_lab/identification.py) | 共同信号的可辨识差值和分位风险边界 | 离线问题边界 | [移动对手](../examples/dispatch/adaptation_test.cpp)另测 | [辨识检查](../tests/portable_identification.py) |
| [strategy_lab/monitoring.py](../tools/strategy_lab/monitoring.py) | 独立初态校准、缺失观测与部署退化 | [历史分箱](../evidence/ai-coordination-20261212/compare240.py) | [历史对抗](../examples/dispatch/league_audit.py) | [部署检查](../tests/portable_monitoring.py) |
| [strategy_lab/staffing.py](../tools/strategy_lab/staffing.py) | 身份互斥、共享费用、必做和并列分配 | 仅离线验证 | [共同容量](../evidence/ai-coordination-20261212/clear237.py) | [联合测试](../tests/portable_staffing.py) |
| [strategy_lab/timeline.py](../tools/strategy_lab/timeline.py) | 按时序联检独占资源、资金前缀和改派 | [授权分层](../evidence/ai-coordination-20261212/issues234.py)，旧记录缺少部分回执 | [逐单结算](../examples/dispatch/replan.py) | [历法对照](../evidence/ai-coordination-20261212/redirect234.md) |
| [strategy_lab/experiments.py](../tools/strategy_lab/experiments.py) | 联合终值下的试算、带价信号、静态风险与剩余上界 | 没有给定完整先验，不作在线调度 | 同左 | [独立枚举](../evidence/ai-coordination-20261212/oracle234.py) |
| [strategy_lab/recourse.py](../tools/strategy_lab/recourse.py) | 可见历史、整策约束和根风险损失 | 既有联合表的信息上限 | 配送、分阶段树与[市集实令](../examples/fair/planner.py) | [复核口径](../evidence/ai-coordination-20261212/recourse159.md) |
| [strategy_lab/computation.py](../tools/strategy_lab/computation.py) | 有限观测、实付与预留、最坏损失及有序选择 | 已付回报敏感性 | 配送离线同口径 | [预算对照](../evidence/ai-coordination-20261212/computation162.md) |
| [strategy_lab/paired_bounds.py](../tools/strategy_lab/paired_bounds.py) | 条件分差、联合补全、带剩余误差的整数求解 | [已付数据](../evidence/ai-coordination-20261212/verify-paired197.py) | 配送合同、市集收入 | [整数和分数](../tests/portable_paired_bounds.py) |
| [strategy_lab/reports.py](../tools/strategy_lab/reports.py) | 共同结算标识下两组完整条件策略的价值差、整数外界与可达证人 | [侦察账本](../evidence/ai-coordination-20261212/reports268.md) | 仅离线，带授权、时限和预留的配送 | [全枚举](../tests/portable_reports.py) |
| [strategy_lab/coupling.py](../tools/strategy_lab/coupling.py) | 情景配对丢失时的同表机会成本上下界和可达见证 | [已付共同回报](../evidence/ai-coordination-20261212/coupling190.md) | 配送和市集授权策略 | [整数临界反例](../tests/portable_coupling.py) |
| [strategy_lab/prices.py](../tools/strategy_lab/prices.py) | 条件付款的连续价格区间 | 离线使用，工程取整另验 | 配送回款与[委托条件成本](../examples/fair/audit.py) | [反例](../tests/portable_recourse.py) |
| [strategy_lab/commitments.py](../tools/strategy_lab/commitments.py) | 请求、占用、在途、返还与支付 | [结算复核](../evidence/ai-coordination-20261212/readback151.py) | [运力与回款](../evidence/ai-coordination-20261212/compare150.py) | [小型反例](../tests/portable_continuation.py) |
| [strategy_lab/observations.py](../tools/strategy_lab/observations.py) | 有序观测、整数标识和去重 | [combat_calibration_models](../tools/combat_calibration_models.py) | [fit](../examples/dispatch/fit.py) | [对照](../evidence/ai-coordination-20261212/harvest113.md) |
| [strategy_lab/bayesian.py](../tools/strategy_lab/bayesian.py) | 似然、正则、校准和估计 | [combat_calibration_models](../tools/combat_calibration_models.py) | [fit](../examples/dispatch/fit.py) | [对照](../evidence/ai-coordination-20261212/model71.md) |
| [strategy_lab/calibration.py](../tools/strategy_lab/calibration.py) | 任务、分组、训练与留出 | [calibrate_combat_model](../tools/calibrate_combat_model.py) | [fit](../examples/dispatch/fit.py) | [对照](../evidence/ai-coordination-20261212/model71.md) |
| [strategy_lab/cpp_export.py](../tools/strategy_lab/cpp_export.py) | 按任务生成部署头文件 | [calibrate_combat_model](../tools/calibrate_combat_model.py) | [fit](../examples/dispatch/fit.py) | [对照](../evidence/ai-coordination-20261212/model71.md) |
| [strategy_lab/deployment.py](../tools/strategy_lab/deployment.py) | 参数舍入、缺值与部署误差复算 | [calibrate_combat_model](../tools/calibrate_combat_model.py) | [outlook](../examples/dispatch/outlook.py)、[参数读回](../examples/dispatch/scenarios.py) | [对照](../evidence/ai-coordination-20261212/deployment114.md)、[两套模型](../evidence/ai-coordination-20261212/scenarios124.md) |
| [strategy_lab/diversity.py](../tools/strategy_lab/diversity.py) | MAP-Elites、下尾代价、续训 | [map_elites_doctrines](../tools/map_elites_doctrines.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/research74.md) |
| [strategy_lab/optimization.py](../tools/strategy_lab/optimization.py) | 区间损失与 CMA-ES | [metagame_alpha_rank](../tools/metagame_alpha_rank.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/research74.md) |
| [strategy_lab/alpha_rank.py](../tools/strategy_lab/alpha_rank.py) | 策略平稳分布与参数扫描 | [alpha_rank_dynamics](../tools/alpha_rank_dynamics.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/relay90.md) |
| [strategy_lab/league.py](../tools/strategy_lab/league.py) | 完整矩阵、换位与统计 | [metagame_alpha_rank](../tools/metagame_alpha_rank.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/relay90.md) |
| [strategy_lab/competition.py](../tools/strategy_lab/competition.py) | 同输入机会、两版本与开关比较、[同一批完整方案的交叉复算](../evidence/ai-coordination-20261212/phase228.md) | [verify-cross130](../evidence/ai-coordination-20261212/verify-cross130.py) | [competition_audit](../examples/dispatch/competition_audit.py) | [对照](../evidence/ai-coordination-20261212/cross130.md) |
| [strategy_lab/panels.py](../tools/strategy_lab/panels.py) | 共同轮次、可恢复范围和启动门槛 | [verify-headroom94](../evidence/ai-coordination-20261212/verify-headroom94.py) | [ledger](../examples/dispatch/ledger.py) | [对照](../evidence/ai-coordination-20261212/envelope102.md) |
| [strategy_lab/replay.py](../tools/strategy_lab/replay.py) | 按唯一标识逐条核对记录 | [verify-transfer75](../evidence/ai-coordination-20261212/verify-transfer75.py) | [witness](../examples/dispatch/witness.py) | [对照](../evidence/ai-coordination-20261212/transfer75.md) |
| [strategy_lab/artifacts.py](../tools/strategy_lab/artifacts.py) | 实验身份、摘要与完整结果复用 | [observation_runs](../tools/observation_runs.py) | [adapter](../examples/dispatch/adapter.py) | [对照](../evidence/ai-coordination-20261212/research74.md) |
| [strategy_lab/statistics.py](../tools/strategy_lab/statistics.py) | 配对差、按独立组整体重采样 | [observatory_v2_stats](../tools/endgame_core/observatory_v2_stats.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/research74.md) |
| [strategy_lab/validation.py](../tools/strategy_lab/validation.py) | 指标有效性、缺失与结论 | [common](../tools/v34_eval/common.py) | [study](../examples/dispatch/study.py) | [对照](../evidence/ai-coordination-20261212/relay90.md) |

[市集](../examples/fair/README.md)用同一批结算检验两个信息集。它把筹款、预留、拒绝、返还与实际派工放在规则侧，把完整策略、共用风险阈值和条件价值留给公共模块。C++ [独立复算](../examples/fair/changes.cpp)只读六个净结果和决策属性。详见[反转例](../evidence/ai-coordination-20261212/fair180.md)。

## 角色原型中的独立决策

[第 249 批](../evidence/ai-coordination-20261212/roles249.md)将同一套 C++ 整数处方和 Python 有理数复核接到独立的任命、人员调度与城市任务。受托方比较自己的收益，委托方只在可见的先验和回复制度下比较要约。实际规则负责拒绝、付款、占用与释放。角色工作台只在本机提供，公共包的 [recourse 测试](../tests/recourse_test.cpp)包含脱离这套规则也成立的利益分歧和未指定同分裁决反例。

## 接入方保留的工作

- 1805 继续定义国家关系、指挥权限、可见地图与历史观测、经济和征募、兵种和任务、可执行目标、结算、存档布局与玩法胜负。配送网络独立定义容量、争单、报价、交通与回款。把适用规则产生的事实投影给算法，命令分别经过各自的权威提交入口。
- 训练头的结构、特征语义、缺值策略、裁剪、阈值和已发布参数各自绑定。可共享拟合、误差与预测算法。没有通用的 1805 权重包。配送早期负载对新路网的预测未证实优于均值，不作为上线依据。
- 模块的声明依赖和独立编译由[隔离检查](../tests/portable_modules.py)验证。文件清单由[导出器](../tools/export_strategy_lab.py)核对。两者不检查每个模板在所有可能规则下的含义，也不能替代合法性、预算和两方行动对照。
- [候选竞争](../evidence/ai-coordination-20261212/portfolio84.md)、[战术补位](../evidence/ai-coordination-20261212/entry111.md)、[结算与跨图验证](../evidence/ai-coordination-20261212/transit117.md)各有不同的适用范围。迁移并不自动证明高难度、长局表现或移动设备验收通过。
