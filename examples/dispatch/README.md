# Relay · 可独立运行的算法与研究工具

### 两个发车点的截止时间查询

运行 relay_timetable networks.txt --deadlines。标准输入每行依次给路网名、目的站、两个发车点的备妥分钟数、0 到 9 号站各自的最晚抵达分钟数。所有时间为 0 至 45 的整数。原站也须在关门前备妥。输出路网、目的站和是否至少有一条可行路线。可试 canal 9 0 4 9 9 9 9 9 9 9 9 9 4。这是独立报价，不执行订单或替车队分配资源。

这里用一个双公司配送网络示范如何接入另一套规则。可复用代码在 [C++ 算法](../../src/algorithms)、[搜索](../../src/search)和 [Python 研究工具](../../tools/strategy_lab)。本目录是一个完整使用方，有自己的模型、路网、操作、状态和计费。所有数据都由示例自己生成。无需联网、素材、原游戏或第三方 Python 包。

同一套公共计算还支持[市集的自愿委托](../fair/README.md)。可单独启动市集，或在本目录构建时一起运行核对。

## 推演共享与合同结算

单独构建 `relay_contracts`，再执行 `ctest --test-dir build -R relay_contracts --output-on-failure -V`。也可以给 [contracts.py](contracts.py) 依次传入该程序和 [networks.txt](networks.txt) 的路径。此例在一次真实派单上增加独立的签约规则，不影响普通 `relay`。

[测试规则](contracts_test.cpp)使用普通生成器的全体基础路线，保留不接单。每条非空路线由两家承运方报价，第三家超出 3 单位的一次性签约额度。签约费用只在目标和签约账中各扣一次，不能支付运费、改变运输或替另一家公司接单。每份报价单独试签，拒绝伪造、过期、超额和重复扣款。规划器只读出价方视角，原规则受理运单后才扣签约费。双方初态、模型、取样和 96 节点上限相同。

公共搜索只共享[同一运单的物理预测](forward.hpp)，保留每份签约机会。[逐项复核](../../tools/strategy_lab/batches.py)使用运单与承运方共同标识行动，检查原有完整共同评审是否延续、追加轮数和开销。树搜索另比完整记录。只在改选时按同一初始交通和需求走完剩下 15 步。输出中一对数字依次是最先出价方扣签约费后的利润和对手利润。未做总体优劣推断。

## 最短路径

下列命令从仓库根或导出包根执行。源码需要 C++20、CMake 3.20 以上、Ninja 和 Python 3.10 以上。Windows 用 x64 开发者终端。演示包已有 Windows 程序时，以下路径的 `build` 可换成 `bin`，直接走第二步。

**一　编译并检查**

```text
cmake -S examples/dispatch -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 6
ctest --test-dir build --output-on-failure
```

**二　看完一局**

```text
python -B -I -S examples/dispatch/demo.py my-match --exe build/relay.exe
python -B -I -S examples/dispatch/demo.py my-match --check
```

其他系统用本机可执行文件名。打开 `my-match/review.html`。页面可离线查看 16 步派单、候选预算、双方结果、独立对赛和校准图表。首次打开会定位双方争抢的订单。左右方向键切换步骤。演示局和训练研究相互独立。加 `--network delta --seed 7123 --first 1 --left archive --right cma` 可更换路网、种子、先手和策略。每次写入新目录，已有结果不会被覆盖。

`--check` 根据同目录清单、原始账表和当前模板重建页面并核对。清单可以发现误改。可信发行身份还需要核对包外发布的 SHA-256。

**三　只复核已发表的实验**

```text
python -B -I -S examples/dispatch/verify_archive.py
```

读取[选参锁](../../evidence/ai-coordination-20261212/relay90-selection.json)、[选参记录](../../evidence/ai-coordination-20261212/relay90-tune.tsv)、[留出记录](../../evidence/ai-coordination-20261212/relay90-held.tsv)、[拟合结果](../../evidence/ai-coordination-20261212/relay90-fit.json)、[对赛结果](../../evidence/ai-coordination-20261212/relay90-results.json)。重新拟合、恢复选参过程、核对对赛矩阵和统计区间，不启动游戏。源版本严格检查覆盖本次登记的 C++ 决策输入与研究脚本。本包包含后续的计费审计和遍历接口。原实验快照已不同，加 `--strict-source` 会拒绝。既有账表可重算不能证明新旧程序等价。

输入及模型按 LF 换行核对，整数和策略逐项一致。仅汇总浮点允许绝对误差 10⁻¹²，终端显示实际差异。原 Windows Python 3.11.9 下可加 `--exact-floats`。3.12 到 3.14 的累加末位有差异。三组收益差变化的 95% 区间均跨零，无法确定一种策略能稳定胜出。

**四　核对共同抽样费用**

```text
python -B -I -S examples/dispatch/panel_audit.py my-match
python -B -I -S examples/dispatch/panel_audit.py my-match --json
```

允许指定多份对局或一个只含对局子目录的文件夹。检查[账表](ledger.py)中每个候选的初筛、调度、抽样、缓存、计费和胜出条件。输入中缺失或重复的决策会报错。要验证数据出处，另核外部包摘要和构建身份。

`observed` 包含升级后的实际余额、参与顺序和逐轮新付费用。`conditional` 对每个已完成新抽样分别增加阻止本轮启动的最小前置支出，保持其他条件不变。`recoverable` 为取消门槛后能在已知前缀中补回的轮数区间，`ideal_gap` 为两侧都取消门槛后可能的总轮差。摘要中 cuts 是条件对照数，recoverable 为确定能补至少一轮的次数，forced_extra 为未知尾部提高差额下界的次数。均未另行模拟。不能据此认定胜负变化。

**五　从原始记录抽查当前程序**

```text
python -B -I -S examples/dispatch/witness.py my-match --exe build/relay.exe
```

[只读核验](witness.py)会让[当前程序](play.cpp)按原命令重放完整历史，确认每一步的权限、观察、前后状态、两条随机流、到达和最终收支。另从第五次提交后的存档只重算下一次决策。对照七张表的候选顺序、费用、估值、共同轮次、真实提交和结算。不能据此认定其他步骤会被当前程序自主选出。

加 `--all-decisions` 可逐步核对两方全部 16 个决定。每次只使用该方当时的视野和策略，确认其当前选择与所录指令一致，再比较实际扣款和全部七张表。历史仍按记录里的命令推进，程序不会续写存档或从分歧处另走新局。可同时加 `--regions --beliefs`。

默认要求记录来源与当前源码一致。比较已核对的不同版本时，显式指定 `--archive-source` 加旧版 results.tsv 中的 64 位 source 摘要。该参数仅供只读核验，`audit` 续玩仍使用当前程序自己的完整身份。替代图用 `--networks 文件`，替代模型用 `--replacement 模型头文件 对应程序`。程序路径必须由调用方提供，数据中不含可执行指令。

**六　查两区能否同时装车**

```text
python -B -I -S examples/dispatch/witness.py my-match --exe build/relay.exe --regions
```

[两区核验](regions.cpp)用当时可见的单车报价，给每辆车各取两个配送区中能装的最大件数。一辆车只能接其中一单。[联合上界](../../src/algorithms/cover.hpp)先排除确实不够的目标，再穷举本次可报的所有清单，与权威报价对照。只在离线核验时执行，求解器选单与计费不变。

每次决策检查从零到装载上限以内的 21 对最低目标。输出中 `single_shortage` 表示一边的车全算上也不够，`shared_vehicle` 表示两边争用同一辆车，`residual_conflict` 表示额度够但完整报价仍拒绝，`bookable` 表示至少一张合法清单达标。可接单仍有迟到或被抢单的风险。命令行 `relay regions` 沿用 `relay witness` 的输入，末段按第一维、再按第二维递增，依次用 `.`、`!`、`?`、`+` 标出四类结果。

### 从公开观测重建两天的拥堵分布

```text
python -B -I -S examples/dispatch/witness.py my-match --exe build/relay.exe --beliefs
```

可与 `--regions` 同用。对每次派单，[只读程序](traffic.cpp)只接收当时能检查的站点、看见的拥堵或未发现、公告和本方上次的概率表。[混合分配](../../src/algorithms/mixture.hpp)把每个可能的前一站作为一列，以转移概率和当前信号决定列内分配，再以这一列解释观测的可能性修正来源概率。首日或先验完全失去支持时，重新从当天可行站点出发，不虚构昨天的来源。线上选单只算原有的前向概率。

[整数核验](traffic.py)用发车和到达记录重建两边的视野，再按路网度数的公倍数精确计算两天的联合质量。核对每张概率表、舍入和订单中的拥堵概率。输出的 `traffic_seen` 和 `traffic_unseen` 分别记录直接命中和没有看到拥堵。能追溯前一站计入 `origin_inferred`，其中仍有多个来源的计入 `multiple_origins`。两者均不等于查到了真实位置。

### 查看每笔履约与换班条件

```text
python -B -I -S examples/dispatch/timetable.py --exe build/relay_timetable.exe my-match
```

[核账程序](transit.py)先逐单检查车况、路线端点、公开订单、成本、发车与结算时点、同单竞争和各公司收支。演示页、费用核验、回放核验与时刻表共用这些检查。另用 [C++ 时刻表](timetable.cpp)按原生路程、班数及报价逐项核对，收据中的延误须在支持范围内。逐步核对真实随机状态及完整路线采样还需上面的 `--all-decisions`。

[时刻表核验](timetable.py)报告双方的实际交付、超时和被对手抢先的订单。另列出条件变化的影响。若只允许在车站换班，`would_lose_route` 统计会失去路线的订单，`would_add_time` 统计仍有路线却至少多花一班的订单，其中 `would_miss` 统计最早也会超期的部分。费用、延误和后续改派不作假设。若有自定义路网，时刻表和 panel_audit.py 均可用 `--networks 文件`。省略对局目录则只校验路网。

### 从前三天的派单预测后五天的相对结果

```text
python -B -I -S examples/dispatch/outlook.py build/relay_counts.exe --predictor build/relay_outlook.exe --report outlook.json
```

这是独立的离线任务。[脚本](outlook.py)按接单日归组，前三天只输入双方各车公开承接的件数、接单数、双方竞争的同一单数。[同一段 C++](outlook_test.cpp)将这些计数变为两方的对数比、总规模、各自的分布熵、接单频率与重合度。程序没有收到种子、地图名、传感器、送达情况、结算顺序或末态。

从第四天起，每一方送成的单比对方多就记为 1。平局双方均为 0。另一项预测为本方后五天送成数除以本方后五天接单数，未接单记为缺失。超时和被抢单都不计入送成。两个视角按同一种子一起训练、留出并抽样。固定的比较对象是训练组标签均值，`deployed_squared_error_delta` 为部署模型减去该基准的平方误差，负值较好。默认核对原有 128 局的表格摘要。另一组完整记录可用 `--events` 和独立留存的 LF 版 `--sha256`，先以 `--emit` 写入专用头文件 outlook_fit.hpp，再用它和 RELAY_OUTLOOK_FIT 宏重新编译这个核验程序。两种任务的字段与拟合身份不能混用。正式派单不读取这一模型。

## 检查分层选择

`relay values NETWORKS ARCHIVE ORIGINAL-SOURCE-SHA256` 从标准输入读取一行原请求，格式与 decisions 相同。目录内须有同一次记录的 turn5.relay 和 final.relay。先核对实际命令、结算和费用，再把[分层结果](../../src/search/conditional_table.hpp)写到标准输出。此模式只读旧记录。

在有共同决选的回合，层 0 至 3 分别代表尚未锁定、锁定出车数量、再锁定任务集合、再锁定每辆车的任务。cost 表示加上这一层限制的价值差。空白表示没有可比证据或该层没有上一级。level 为 −1 时保留实际选择，不报告共同风险下的机会成本。与 roots.tsv 的 offer 按回合内编号关联。

## 核对派单与回应

`relay_priority` 只读旧日志。它依次计算六种车辆优先级，复用完全等价的后续，成对核销余下的名额。对发生改选的两条方案再做一次独立回应比较，每条最多七次转移。该比较单独计费，不能影响第一次选择。编译默认模型后可直接核对仓库自带的演示档，共 16 次决策。

```text
cmake --build build --target relay_priority
python -B -I -S examples/dispatch/priority.py build/relay_priority.exe --output observations
python -B -I -S examples/dispatch/priority.py --inspect observations
```

仅核对保存的表格时使用最后一行，它不启动原生程序。使用 1364ccb 配送包的全部 37 份归档时，把解压根记为 `Relay-1364ccb`。第二套程序使用包里的另一份模型。输出目录必须为新目录。非 Windows 环境去掉可执行文件后缀。

```text
cmake -S examples/dispatch -B alt -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELAY_MODEL=Relay-1364ccb/refit/new.hpp
cmake --build alt --target relay_priority
python -B -I -S examples/dispatch/priority.py build/relay_priority.exe --kit Relay-1364ccb --refit alt/relay_priority.exe --output comparisons
python -B -I -S examples/dispatch/priority.py --inspect comparisons --kit Relay-1364ccb
```

`ledger.tsv` 的 `history` 是已执行订单，`before/after` 是原六项和允许补位后的离线选择。三位数字按车辆顺序，−1 为不接单。改选时 `opp/own/bound` 分别为只让对手调整、只让本方调整和两方都调整的估值。分支明细在各自的 `-responses.tsv`。记录使用自己的训练头，不能据此调整原游戏策略。

## 复核交通与争单

`relay_priority --scenarios` 对已执行的派单做离线概率复核。每个编号用一个交通位置，双方每车各两张服务票。第一家承诺时还看不到对手选择，第二家可以用已知订单比较先后。按[权威到达和结算](rules.cpp)抽样，另用[独立计算](scenarios.py)核对各票、路线、获款和模型单位。这里的 96 次抽样不占用搜索节点，也不改变历史行动。

使用上一节编译的程序，可单独核对自带演示档。附带历史包时，将 `Relay` 换成包根目录，使用该包的 refit/new.hpp 编译第二份程序，按原模型配对。

```powershell
python -B -I -S examples/dispatch/scenarios.py build/relay_priority.exe --output sample
python -B -I -S examples/dispatch/scenarios.py --inspect sample
python -B -I -S examples/dispatch/scenarios.py build/relay_priority.exe --kit Relay --refit alt/relay_priority.exe --output samples
python -B -I -S examples/dispatch/scenarios.py --inspect samples --kit Relay
```

`ledger.tsv` 的 model、panel、exact 各列分别对应派单时的预测器、编号抽样和按后验穷举。下标 p 是准时概率，days 是额外天数，paid 是后手获款概率。末尾的 punctual、delay、paid、tied 是实际结算。separate_sites 仅供同单比较，假设两车独立遇堵可导致不同结论。横线表示未知或不适用。视角编号按文本读取。

如需读取其他已发行的固定参数，使用 `strategy_lab.deployment.read_predictor`，传入原任务、导出头文件字节、独立记录的 LF 规范化 SHA-256、schema 和 namespace。返回训练标识和只用于预测的参数。它只接受 `predictor_header` 生成的固定格式。不会执行文件，也不会重新训练。没有记录的训练统计量保持缺失，迭代数与样本量记作 −1。

## 分开检查应变和重新派单

独立例子继续使用相同的网络、报价、结算和规划器。下列入口打开的都是新局。

* 用 `relay_recourse networks.txt` 运行末三班的公开对照。加 `--keys` 从标准输入逐行读自选无符号编号，保存文本输出，交给 `python -I -B -S recourse.py 输出文件`。开放末班改选仅使用当时能看到的车辆占用分组，额外价值只比较一次。
* 用 `relay_replan networks.txt` 保存订单、结算和到达记录，交给 `python -I -B -S replan.py 输出文件`。可同样使用 `--keys`。固定上次预想出车的车辆集合时仍按当期条件重选货单。每个反事实从当前真实状态起步，兄弟分支的付费和到达不得拼到同一条路径。

## 四格比较地区提案

用同一批已经结束的双模型日志，分别比较开启与关闭地区提案的选择机会。给出初版和重训版的两个 `relay_priority`，它们必须链接同一版算法，分别使用归档对应的模型。仅在提交前状态、可见信息、时点和随机输入一致的位置重估。不会重新开局。也可直接核对已保存的结果。

```powershell
python -I -B -S examples/dispatch/competition_audit.py Relay --executables build/relay_priority.exe alt/relay_priority.exe --save four
python -I -B -S examples/dispatch/competition_audit.py Relay --read four
```

`common_loss` 统计相同的地区提案在两个版本中都落败。再排除普通成员或顺序变化得到 `matched_loss`。共同比较只在四组都有完整面板时计算。`no_common_panel` 单独列出树搜索等不同方式。启用组会核对历史实发内容，关闭组仅保留条件对照。程序将输出摘要与逐观察日志一起保存，离线核对时会检查截断、错序和摘要一致性，不能代替外部可信的构建签名。

在两条命令上都加 `--visits`，另选一个尚不存在的输出目录，可只核对两版历史都走树搜索的共同观察。每个可执行文件用 `--visits mask` 返回逐次模拟，其中第一层固定一笔，另列三步的实际扣费、可选项数量与局部树键。沿用原始观察重新求解，不让关闭组执行命令。无须先做全量四格。离线读取时须指定同样的模式。

[逐次比较器](../../tools/strategy_lab/visits.py)对齐同一方案与抽样号。分开统计消失的尝试、失效、深度下降、回应变化、回传变化。区域方案已排除。阶段和有效访问次数都不变时仍可能有一次算得较浅。某层的候选数可以大于支出，例如允许保持原状。到达上限不能证明查询被截断。首轮截断由规则适配器报告，后两轮只记录实际观察。

## 如何接入新规则

在新项目中包含 [StrategyLab.cmake](../../cmake/StrategyLab.cmake)，按需链接 `strategy_lab::algorithms` 与 `strategy_lab::search`。两者为纯头文件。沿用原代码中的 `ew4` 命名空间，便于同一实现同时服务现有项目。可只引入任一组。Python 将包内 `tools` 加到模块查找路径后从 `strategy_lab` 导入所需模块。查看 [fit.py](fit.py) 和 [adapter.py](adapter.py) 的直接接入方式。

| 迁移顺序 | 新项目要给出的内容 | 可参照的实现 |
|---|---|---|
| 定义事实与权威动作 | 拆开真实状态、当前一方可见快照和命令。用同一套报价、合法性、转移和失败原因服务副本与真执行 | [rules.hpp](rules.hpp)、[rules.cpp](rules.cpp) |
| 构造局面与信念 | 图的邻接、代价、地点可见性、证据分布。真随机流归规则，搜索只采样自己的流 | [network.cpp](network.cpp)、[belief.cpp](belief.cpp) |
| 产生和验证方案 | 列出可用行动、资源约束、分组偏好与顺序修复。状态或视角改变即失效 | [catalog.cpp](catalog.cpp)、[generate.cpp](generate.cpp) |
| 搜索与比较 | 在 [planner.cpp](planner.cpp) 找到 `schedule_portfolio` 和 `search::run`。实现适配器的模拟、风险、回报和对手行动，只给出受限视角。在同一入口验证外部提议 | [planner.hpp](planner.hpp)、[strategy_test.cpp](strategy_test.cpp) |
| 提交和核对 | 记录命令前后状态、成本、命令序号、随机状态、到达和结算。只在真实规则接受后更新结果 | [journal.cpp](journal.cpp)、[play.cpp](play.cpp)、[replay_check.py](replay_check.py) |
| 训练、校准和再推断 | 按任务定义特征顺序、标签、保守回退和独立分组。先划分再拟合。游戏间不得混用特征与权重 | [features.hpp](features.hpp)、[fit.py](fit.py)、[estimate.hpp](estimate.hpp)、[fit_check.py](fit_check.py) |
| 研究与留出对赛 | 只在训练组做选参，登记策略后再读取最终对赛结果。保留单方收益、对手收益、成本、交付、失败与资金 | [study.py](study.py)、[verify_archive.py](verify_archive.py) |

研究目录可独立提取。在有 Git 历史的原仓库执行第一行，导出指定提交的已跟踪源码与本示例的五份记录。可加 `--revision <提交号>`。新目录不含原游戏、构建缓存或工作树差异。第二行在导出目录运行，不需要 Git。

```text
python -B -I -S tools/export_strategy_lab.py ../relay-source
python -B -I -S tools/export_strategy_lab.py . --verify
```

## 按需取出公共代码

从已解压的完整源码或演示包执行。用 `--library` 单独取出公共库，后面也可列所需文件。只要函数的声明依赖就会一起带出，包括生成 C++ 预测器时要用的头文件。不需要执行 Git。每个目标都用新目录。

```text
python -B -I -S tools/export_strategy_lab.py ../library --from-kit . --library
python -B -I -S tools/export_strategy_lab.py ../search-only --from-kit . --library search/bounded_search.hpp
python -B -I -S tools/export_strategy_lab.py ../training --from-kit . --library strategy_lab/calibration.py strategy_lab/deployment.py
python -B -I -S tools/export_strategy_lab.py ../training --verify
python -B -I -S tests/portable_modules.py --json
```

在原仓库中去掉 `--from-kit .` 即从已提交版本读取。仅导出库时不带游戏、模型参数、对局、素材、示例、测试或导出脚本。包内 SOURCE.json 的 components 列出选择的模块，inputs 为完整依赖和摘要。用完整包的导出脚本核对。清单可以发现文件变动，独立的发行摘要仍需从包外取得。

- C++ 项目包含导出的 cmake/StrategyLab.cmake，按选择链接 `strategy_lab::algorithms` 或 `strategy_lab::search`。搜索包只包含搜索算法所需的头文件。调用方提供候选、代价、比较、观测与提交接口。
- Python 3.10 以上将导出目录下的 tools 加入模块查找路径。例如 `from strategy_lab.calibration import Task, holdout`。Python 预测器的生成代码另需 `strategy_lab/cpp_export.py`。运行 C++ 预测不需要 Python。
- `tests/portable_modules.py` 将每个 Python 模块及其直接或间接依赖单独复制后导入，同时检查 C++ 引用。加 `--compiler cl.exe` 或 `--compiler clang++` 逐头编译。编译器需要在终端可用。生产项目可只带公共代码，完整包保留示例与回归工具。

## 原始命令、训练与实验

以下两条示例使用 Windows PowerShell。默认演示用 canal 4215 和甲方先手。控制台输入为每行一局，依次给出路网、种子、先手、甲方策略、乙方策略。六个策略值按顺序表示尾部风险比例、希望保留的资金、远期折减、争单偏好、是否使用训练模型、是否提出额外区域方案。后两项用 0 或 1。每次决策最多 96 个搜索节点，可不花完。每天两方各提交一次，车辆出发即付成本，只有最先准时到达者收款，同日到达由先手获款。

```text
"canal 4215 0 25,14,9,65,1,1 25,14,9,65,0,1" | build/relay.exe batch examples/dispatch/networks.txt
"canal 4215 0 25,14,9,65,1,1 25,14,9,65,0,1" | build/relay.exe audit examples/dispatch/networks.txt tail my-match/turn5.relay
```

第二行要求使用原演示参数和模型。续跑的日志只含剩余 11 次决策。两次的 `final.relay` 应逐字节一致。不同命令行环境对重定向编码的处理不同，保存原始 TSV 时优先使用 [adapter.py](adapter.py) 的字节接口。

比较两种拥堵条件如何共享训练数据，可在包根目录运行 `python -B -I -S examples/dispatch/pooling.py --report transfer.json`。用同一批出车记录，比较独立拟合、完全共享和部分共享。按整场比赛调参，分别报告熟悉路网和新路网的配对误差。输出仅用于离线研究。

要同时检验未见过的比赛和路网，在包根目录执行 `python -B -I -S examples/dispatch/crossed.py --report crossed.json`。逐个从训练和调参中去掉 canal、hub、ridge，只测相应路网的独立比赛。delta 继续保留给原先的外部检查。每个输出列出有效标签数、独立比赛数、正例数和误差。缺标签与真实失败分开计数。

要重建模型，可直接用 [2,385 笔原始记录](events.tsv) 或先通过以下第一行生成同一份。末行将新导出接回原生程序，另用 `cmake --build rebuilt --parallel 6` 编译并以 `ctest --test-dir rebuilt --output-on-failure` 验证。自定义数据要另建任务、样本清单和验证预期。

```text
python -B -c "from subprocess import check_output as run; open('trips.tsv','xb').write(run(['build/relay_sample.exe','examples/dispatch/networks.txt','32']))"
python -B -I -S examples/dispatch/fit.py --events trips.tsv --emit new.hpp --report fit.json --predictor build/relay_predict.exe
cmake -S examples/dispatch -B rebuilt -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELAY_MODEL:FILEPATH=new.hpp
```

用 `cmake --build build --target relay_visits` 编译，再运行 `ctest --test-dir build --no-tests=error -R ^relay_visits$` 核对[两路访问](../../evidence/ai-coordination-20261212/layers225.md)。同一抽样上的两项报价只有在局部输入完全相同时才共用计算，两份合约和访问仍分别保留。逐次对照完整计算，另查只余一格的启动门槛与规则给出的付款下界。决策变化后沿用原双方策略直到结算。

用 `cmake --build build --target relay_balances` 编译，再执行 `ctest --test-dir build --no-tests=error -R ^relay_balances$` 可核对[余量和分步付费](../../evidence/ai-coordination-20261212/balance224.md)。四臂采用同一决策输入，变更的订单各自提交后交由原策略走到结算。实验不更改默认配送策略。

若只想采集，可设 `-DRELAY_COLLECT_ONLY=ON`。要做一份新的配送研究才运行下面的命令。每次使用同一个程序和目录。第一行会计算 1,152 局选参，第二行复用选参并做 512 局留出，第三行只核查现有记录。换程序、种子或协议后，旧记录不可作为同一实验复用。

```text
python -B -I -S examples/dispatch/study.py build/relay.exe experiment --select-only
python -B -I -S examples/dispatch/study.py build/relay.exe experiment
python -B -I -S examples/dispatch/study.py build/relay.exe experiment --verify
```

### 同时比较两个附加报价

运行 `relay_regions networks.txt` 核对[两区实验](regions_test.cpp)。两家公司轮流提交订单，两个区域只能从当前可见的合法报价中各提出一个不同方案。普通名单、两项额外提议和调度方式固定，单次最多 96 次转移。分别记录深入机会、共同轮数、付款、预测、实际双方送达与利润。只在两项都有资格时作成对比较。改选后各自实际提交一次，后续由相同的普通策略结算。用 `--keys` 从标准输入读取自己的独立初始键。正常决策入口维持原来的单项生成器。

## 冻结策略对抗与退化复核

运行 CTest 的 `relay_league` 在三个小初态复核双方调度和逐项预测。独立研究使用相同的四份历史档案和八组压力对手。先冻结训练来源、选择组和另一批互斥留出。输入每行一个无符号整数起点。在已构建目录下按以下次序使用。

1. `relay_league networks.txt --select` 读取选择组并将输出存为开发表。传入实际网络文件路径。用 `league_audit.py --select 开发表` 保存选择 JSON。
2. 从选择 JSON 的 `selection.stress` 读取对手编号并去重。`relay_league networks.txt --held 编号列表` 用空格隔开的各个编号和新留出组产生另一张表。前四个历史档案由程序自动加入。
3. `league_audit.py --held 留出表 选择JSON` 按两个席位核算有序对阵。重复对阵只执行一次，历史模型按封存的部署精度复算。每轮另留新组，保留测试前初态和程序标识。开发与留出之间核对开局身份重叠，程序无法替代独立抽样和事前冻结，也不会自动晋升模型。
