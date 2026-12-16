# C++20 搜索接口

这些头文件可以单独编译。以 [D025](../../docs/DECISIONS.md#d025) 为准，算法管理比较顺序、预算和选择。调用方只提供当前决策能合法获知的信息、备选行动、代价、状态转移和结果。搜索输出是提议。真实执行时，调用方仍须检查当前权限、资源、占用和目标状态，并把实际结果反馈给下一次决策。

| 要解决的问题 | 搜索入口 | 独立示例 | 1805 的适配位置 |
|---|---|---|---|
| 多个方案在有限投入下比较可能的后续回应 | [run](bounded_search.hpp) 与 [halving](panel_search.hpp) | [资源受限的任务](../../tests/bounded_search_test.cpp) | [国家与战区评审](../rules/theater_ismcts.cpp) |
| 先比较来源，仅为有机会领先的来源准备可行选项 | [select_group](group_selection.hpp) | [交付时段与承运方](../../tests/group_selection_test.cpp) | [征募报价](../rules/ai_production_plan.cpp) |
| 组合方案需要多代筛选、反馈和有限的深入比较 | [evolve、rank_parents、refill_finalists](evolution.hpp) | [作业排程](../../tests/evolution_test.cpp) | [战术调度](../rules/ai_oep_tactics.cpp)、[行动等价](../rules/ai_oep_internal.hpp)与[父代反馈](../rules/ai_oep_search.cpp) |

[完整清单](../../docs/ALGORITHM-MODULES.md)还包括对抗回应、承诺去重、可达性分配、风险、序列重排与观测记录。只取有限搜索时可用[按需导出](../../examples/dispatch/README.md#按需取出公共代码)。只需要 bounded_search.hpp、panel_search.hpp、results.hpp、continuation.hpp 和 risk.hpp。它们可以脱离游戏与离线工具编译。

## 条件价值

[联合延续](continuation.hpp)对同一批完整方案取各约束下的最大终分。分阶段接入方可以在结果上声明 `ConditionalPath<N> screen_path`，在模型实现 `common_prefix(left_key, right_key)` 返回首先相同的选择层数。语义键在同一轮提案中稳定，每张表的共同支持需真实成立。第 0 层仍以原选优规则决定实际胜者。其他层只作解释。每项最多更新 N+1 层，用时 O(入围数 × (N+1)) 加计算前缀的时间，占用 O(N+1) 个统计量。原有决选名单移动给结果持有。

[核对与导出](conditional_table.hpp)只用于诊断。保留结果的原候选、原顺序与实际承诺。查询时须使用同一次调用的索引。见[两个原型](../../evidence/ai-coordination-20261212/screen153.md)。

[共同回报](shared_returns.hpp)用于独立有界整数观测下的离线核对。每个已证相同前瞻组构造一次 `SharedReturns`。向 `conditional_gap` 传组、方案所属组、左右非空子集以及单调整数评分。缺少任一侧时返回空值。检查 `difference.exact()`，否则只得到已达差额与外界。用挑战者组的 `realize` 回填见证，其他组取各列低端。若还有联合约束，须再验证这个补全。见[样例及适用条件](../../evidence/ai-coordination-20261212/bounds168.md)。

只有能证明此决策中所有编号样本及其后续响应、绑定与重复评分完全等价的适配器才实现可选的 `constant_panel()`。它仅在分阶段评审完成前两列后使用。普通同分不足以停止，具体前提见[双规则对照](../../evidence/ai-coordination-20261212/repeat170.md)。

## 同情景下两项承诺的差值

[联合求界](paired_bounds.hpp)只比较两项固定承诺在同一批等权情景上的完整结果。每项 `PairedColumn` 给出两侧整数区间及同一情景的 A−B 范围。行按事先约定的情景对齐。用 `bound_paired_difference(rows, p, q)` 求 A−B 的上界，末项加 `true` 求 B−A，取反即为下界。两侧使用同一有理尾权重 p/q。若方案各有固定费用，在计分后一次性调整。未提供浮点或饱和截断的等价保证。

先检查返回是否有值。用 `check_paired_relaxation` 核对给出的连续最优联合见证与阈值。整数最高差介于 `attained` 和 `outer`，相等才证实整数上界已达。附加跨行约束可能使见证不可行。Python 版另支持大整数、符号分区和有界细分。详见[证明与样例](../../evidence/ai-coordination-20261212/paired197.md)。不向正式搜索提供去除提案的接口。

## 接入顺序

1. 选与问题匹配的示例，从只含该头文件及同目录依赖的环境开始。示例里的状态、选项和评分属于接入方。无需引入游戏资源，也无需实现未使用的搜索方式。
2. 分开表示合法性、事前估值、模拟结果和真实提交。外部提案与内部提案共用合法性和预算检查。动作顺序或后续选择仍有影响时，必须用不同的等价键。键只在其所属决策有效。当前状态、视角、规则参数或可见信息改变后，重建依赖它们的上下文。
3. 给搜索独立的确定性随机流。记录种子、比较机会、实际消耗、输出和提交结果。重构时按同输入核对这些量。调整策略时另外说明哪条输入变化造成选择不同。

## 联合搜索的比较记录

[Assessment 与 SearchRecord](results.hpp)给出一个可直接使用的结果结构。游戏可扩展提案和记录，或自行提供等价字段。复用外部提案前清除上次评估的值。以本次输入的承诺内容核对提案，以本次记录的行号索引赢家。

- 调用 [schedule_portfolio](bounded_search.hpp) 时，接入方按合法性和生成来源区分普通、唯一附加、其他外部提案与已拒绝行。八个合法普通提案在 96 节点下进入分阶段比较。自然拓宽的候选也属于普通提案。唯一附加角色无入选保证。
- 若要审计每次计算，在记录上实现 `record(Trial)` 和 `record(Panel)`。不实现时默认不存这些事件。Trial 的 before 和 after 为绝对游标，差值是本次实际支出。reused_depth 表示复用的层数。value 是该次比较值，截断时不用于裁决。树搜索记录实际回传，允许在已到达的深度停止。
- 只有在本次决策的每一列、各级回应及全部原始输出相同，重复计算也不会新增提案侧效应时，才可提供 `same_projection(a,b)` 等价关系。缺省各自付费。保留每项初筛与独立排序。后续同阶段同列可读较早成员已完成的结果，`Trial.shared_from` 标明来源编号，费用为零，整轮失败时一并排除。若来源未进入决赛，最早晋级者接手付费。第二轮深化和额外决选名额仍按每份独立提案的未共享工作量判定。来源节省的完整请求也要计入这项估算，每份提案只计一次。实际节点只付新工作。决选名单确定后，启动后续共同轮才按不同前瞻数估算。调用[账本](../../tools/strategy_lab/batches.py)时由适配器单独提供本次决策的等价分组，禁止从分数反推同源。
- 每次使用空白记录。仅一项可选或只做初筛时，全部记到 `screen_nodes_spent`。非树分支的额外深入记到 `contender_nodes_spent`。多根树搜索在初筛之后的支出记到 `final_nodes_spent`。三项和应等于总支出。
- 固定深入名单后，适配器可通过 `path.project` 准备原提案的投影，通过 `contender_round` 在同一情景借用 `ReuseCost`。每次恢复整步都要通过 `reuse(cursor, limit)` 记回原来的比较位置。`Trial.reused_steps` 与实际支付分记。选择决选名单时保留原有准入费用，名单确定后再用节余继续探索。接口可省略，见[成对测试](../../tests/portfolio_test.cpp)和[验证记录](../../evidence/ai-coordination-20261212/admission218.md)。
- 分阶段的试算先看单项是否完整，再看同一 Phase 和 draw 的 Panel 是否全部完成，最后核对裁决使用哪一层的哪些样本。失败组的费用仍计入总额。根访问次数、有效访问次数、所有阶段费用与共同完整轮次应分别核对。
- 若推演会临时改动提案，提供 `checkpoint(candidate)`，返回无参数的轻量回退操作。只保存可能改变的附加值。未完成的回应搜索没有找到合法选项时，不把这次观察标为无人回应。已确认无人回应的样本仍然有效。若所有尝试均没有有效样本，退回比较已完成的初筛。遇到分阶段的未完成共同轮次时，同组各项回退临时值。默认开启，`reject_unresolved=false` 仅供旧结果重放。
- [异构代价测试](../../tests/portfolio_test.cpp)提供可见的等待曲线和有限选择，传入 `--trace` 可输出逐项试算和共同轮次。独立测试以排序、可达深度、后验抽取和费用为依据，真实承诺与提交由各游戏检查。

## 余量和首次开轮

分阶段决选中，`Limits.finish_started` 允许已经进入的比较用完物理余额。初筛与准入仍依原门槛。`extend_final_draws` 默认关闭，须同时启用 `reject_unresolved`。只有旧门槛不再允许开轮、原有比较全部升级、下一轮从未触及、轮数不足 64 时，才考虑原有顺序的下一轮。已证明后续恒定的适配器保留原停点。

调用方保证每项新计算先支付一次前推。默认需要正余额确认回复，记 g=1。适配器可用只读的 `bool resolves_at_limit() const` 明确声明 g=0。此时即使余额为零，也能区分确实完成的空回复、免费非空回复与被截断的回复。一切新推演必须先付费，第一次欠费即将截断标记置真，此后不得清除。该保证须贯穿所有后续层，不能从空数组推断。已完成的同列等价投影可免费读取，仍逐项评分与承诺。对每个付费者，后续还有 q 个不同的计算时，q>0 就预留 q+g，q=0 不预留。新请求先验证可付，免费检查可以看见真实余额。`TerminalCost` 允许在受限的局部额度处继续读已证实的结果。不得把减小的可付上限用作更换动作或减少回复范围的信号。无法满足的适配器保留原路径。试算产生的标注须用 `checkpoint` 提供回滚，失败时按实付记录，整轮无投票和绑定。

适配器还可提供只读的 `int minimum_panel_cost(const State&, int distinct) const`。输入是已授权的当前情景与不同投影数。返回的下界必须对该宽度下全部可能组合成立。只在这类追加轮中比较余额。未知返回零，不能执行未计费的转移或依据预期得分停止。决选记录中每条 `Trial.limit` 是该项允许付款的绝对上限。见[两种规则与反例](../../evidence/ai-coordination-20261212/residual223.md)和[确认边界](../../evidence/ai-coordination-20261212/balance224.md)。

## 进化搜索

- 初代由调用方构造并评分，固定缓冲区中只使用 `EvolutionSchedule::size` 指定的前段。比较函数须满足严格弱序，并为同分方案提供稳定裁决。若已穷举所有合法方案，设置 `complete` 后仍可在指定范围内补评一次，无须制造子代。
- `review` 负责按本次预算取得深入结果。`rank` 把只读的当前代投影成临时父代视图。视图中 `genome` 指向本代的原提案，`rank` 是当前比较值，`key` 表示等价性。可用 `rank_parents` 将已有反馈用于本代。原提案和费用归属不变。保留精英区与父代池中不同选择的数量，具体哪些提案进入下一轮由排序决定。
- `breed` 每次返回一个已评分的子代。它收到领先方案、是否为最后一席、选择父代的函数。每次选择抽两个父代，同分取先抽到的一个。需要两个父代时，分成两句取值以明确随机数次序。不得在回调外保存临时引用。
- `refill_finalists` 先保留不同的入围方案。同一等价键的多个代表由接入方决定保留哪一个。常规名额重复才可补入其他选择，额外提案重复不会扩大预算。能复用一次计算，与拥有两次额外比较机会是两回事。

若在完整比较后还有成对的真实余量，可用 [review_spares](evolution.hpp) 核算额外尝试。调用方要证明哪些计算已节省，并把每次尝试计入消耗。1805 的[补位对照](../../evidence/ai-coordination-20261212/entry111.md)保留原深入请求后才动用余量。

## 如何检查

在仓库已有构建中编译 `bounded-search-test`、`group-selection-test`、`evolution-test`，再运行下列检查。或者只拷贝示例和所需搜索头文件，用 C++20 编译单个示例。

```sh
ctest --test-dir build -R '^(source-module-dependencies|bounded-search-independent|group-selection-independent|evolution-independent)$' --no-tests=error --output-on-failure
```

依赖检查允许规则调用搜索，拒绝搜索引用游戏模块。独立示例只验证选择行为。真实项目还要核对视野、命令合法性、资源结算和保存恢复。
