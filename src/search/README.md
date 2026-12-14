# C++20 搜索接口

这些头文件可以单独编译。以 [D025](../../docs/DECISIONS.md#d025) 为准，算法管理比较顺序、预算和选择。调用方只提供当前决策能合法获知的信息、备选行动、代价、状态转移和结果。搜索输出是提议。真实执行时，调用方仍须检查当前权限、资源、占用和目标状态，并把实际结果反馈给下一次决策。

| 要解决的问题 | 搜索入口 | 独立示例 | 1805 的适配位置 |
|---|---|---|---|
| 多个方案在有限投入下比较可能的后续回应 | [run](bounded_search.hpp) 与 [halving](panel_search.hpp) | [资源受限的任务](../../tests/bounded_search_test.cpp) | [国家与战区评审](../rules/theater_ismcts.cpp) |
| 先比较来源，仅为有机会领先的来源准备可行选项 | [select_group](group_selection.hpp) | [交付时段与承运方](../../tests/group_selection_test.cpp) | [征募报价](../rules/ai_production_plan.cpp) |
| 组合方案需要多代筛选、反馈和有限的深入比较 | [evolve、rank_parents、refill_finalists](evolution.hpp) | [作业排程](../../tests/evolution_test.cpp) | [战术调度](../rules/ai_oep_tactics.cpp)、[行动等价](../rules/ai_oep_internal.hpp)与[父代反馈](../rules/ai_oep_search.cpp) |

## 接入顺序

1. 选与问题匹配的示例，从只含该头文件及同目录依赖的环境开始。示例里的状态、选项和评分属于接入方。无需引入游戏资源，也无需实现未使用的搜索方式。
2. 分开表示合法性、事前估值、模拟结果和真实提交。外部提案与内部提案共用合法性和预算检查。动作顺序或后续选择仍有影响时，必须用不同的等价键。键只在其所属决策有效。当前状态、视角、规则参数或可见信息改变后，重建依赖它们的上下文。
3. 给搜索独立的确定性随机流。记录种子、比较机会、实际消耗、输出和提交结果。重构时按同输入核对这些量。调整策略时另外说明哪条输入变化造成选择不同。

## 进化搜索

- 初代由调用方构造并评分，固定缓冲区中只使用 `EvolutionSchedule::size` 指定的前段。比较函数须满足严格弱序，并为同分方案提供稳定裁决。若已穷举所有合法方案，设置 `complete` 后仍可在指定范围内补评一次，无须制造子代。
- `review` 负责按本次预算取得深入结果。`rank` 把只读的当前代投影成临时父代视图。视图中 `genome` 指向本代的原提案，`rank` 是当前比较值，`key` 表示等价性。可用 `rank_parents` 将已有反馈用于本代。原提案和费用归属不变。保留精英区与父代池中不同选择的数量，具体哪些提案进入下一轮由排序决定。
- `breed` 每次返回一个已评分的子代。它收到领先方案、是否为最后一席、选择父代的函数。每次选择抽两个父代，同分取先抽到的一个。需要两个父代时，分成两句取值以明确随机数次序。不得在回调外保存临时引用。
- `refill_finalists` 先保留不同的入围方案。同一等价键的多个代表由接入方决定保留哪一个。常规名额重复才可补入其他选择，额外提案重复不会扩大预算。能复用一次计算，与拥有两次额外比较机会是两回事。

## 如何检查

在仓库已有构建中编译 `bounded-search-test`、`group-selection-test`、`evolution-test`，再运行下列检查。或者只拷贝示例和所需搜索头文件，用 C++20 编译单个示例。

```sh
ctest --test-dir build -R '^(source-module-dependencies|bounded-search-independent|group-selection-independent|evolution-independent)$' --no-tests=error --output-on-failure
```

依赖检查允许规则调用搜索，拒绝搜索引用游戏模块。独立示例只验证选择行为。真实项目还要核对视野、命令合法性、资源结算和保存恢复。
