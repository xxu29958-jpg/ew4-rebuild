# 96 节点候选竞争的配对验收

**归档核对。** Owner 提供的题 01 相对快照 `1e1d36e` 与修前 `b57d56a` 的 33 段摘录共 631 行逐行相符。15 组频数都能从原表复原。这里运行了[配对核验](verify-competition70.py)，沿用[当时构建的实验](budget96.md)，没有重跑战局。执行 `python -B evidence/ai-coordination-20261212/verify-competition70.py`。可移用的[比较函数](../../tools/strategy_lab/competition.py)不认识 U、指令编码和游戏版本。

## 设计与调用

[DECISIONS.md 169–179](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/docs/DECISIONS.md#L169-L179) 的 00 供历史回归和消融，启用版 G/U 为 11，10 仅关 U。一次国家联合评审默认最多 96 节点、常规上限 8、回应上限 4，见 [theater_joint_tree.hpp 22–32](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_joint_tree.hpp#L22-L32)。

1. [theater_joint_tree.cpp 273–299](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_joint_tree.cpp#L273-L299) 检查可行性与去重 → [737–794](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_joint_tree.cpp#L737-L794) 记录普通短名单、尝试额外 U、记下前缀后再扩展 → [825、887–917](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_joint_tree.cpp#L825-L917) 正常和外部入口共用 [resolve 的搜索调用](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_joint_tree.cpp#L100-L102)。
2. [theater_ismcts.cpp 710–745](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/theater_ismcts.cpp#L710-L745) 按合法普通宽度选调度，包括实际扩展。单个合法 U 在固定模式 1、分阶段且未开签名多样性时标记为额外候选 → [bounded_search.hpp 80–136](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/bounded_search.hpp#L80-L136) 决定拥挤池分阶段或窄池搜索。默认 96 下普通宽度超过 7 才触发这里的自动切换，须同时满足搜索等前提。
3. [panel_search.hpp 58–76](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L58-L76) 固定宽度，按内容统一排序 → [初筛与晋级 151–205](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L151-L205) → [深入 295–340](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L295-L340) → [决赛资格 343–384](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L343-L384) → [完整共同样本与回退 452–526](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L452-L526) → [只在可比集合内裁决 583–589](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L583-L589)，依次比较总分、基础分、规范键。
4. 战术 [ai_oep_tactics.cpp 175–202](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/ai_oep_tactics.cpp#L175-L202) 另建 G 势场、准备 U 种子及局部随机流。[战术配置 34–46](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/ai_oep_tactics.hpp#L34-L46) 默认种群 12、5 代、精英 4，有单单位完整枚举等条件。[叶节点评分 233–242](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/ai_oep_tactics.cpp#L233-L242) 和 [ai_oep_rollout.cpp 845–852](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/rules/ai_oep_rollout.cpp#L845-L852) 在适用时使用 G。各层没有共用一个 96 节点池。
5. [battle_messages.cpp 76–90](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/runtime/battle_messages.cpp#L76-L90) 区分提出与真实结算，使用战斗、平台和战略随机流。[playthrough.cpp 691–718](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/tools/playthrough.cpp#L691-L718) 核对步序、回合、国家、提示、淘汰、命令时机和内容，最后比较完整状态及随机流。仅知道 round 无法还原初态、配置、可见信息和随机状态。

## 案例 C 的实测

输入 `2 2 1 15 160 60 1`。原表 [48–72](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/evidence/ai-coordination-20261212/budget96-abc.tsv#L48-L72) 和 [119–143](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/evidence/ai-coordination-20261212/budget96-abc.tsv#L119-L143) 中的组级支出仅读一次，逐项节点之和交叉验证。格内依次为初筛、深入、决赛、合计、席位、共同轮数和赢家。

|版本|10|11|
|---|---|---|
|b57d56a|12+27+45=84，3 席 2 轮，甲 387|13+31+52=96，2 席 2 轮，乙 381|
|00536af|12+27+45=84，3 席 2 轮，甲 387|13+31+45=89，3 席 2 轮，甲 387|

按完整 `directives` 匹配。甲两路均指向 37，参数 95/85/30 与 82/55/20，预备队依次为 [1] 和 [2,6,3]。10 中编号 9，11 中编号 10。乙为 [1,6] 与 [2,3]，参数 92/85/28 与 88/80/26，编号 6。修前 11 的甲止于深入，393 没有取得决赛样本，不能用它与乙的 381 判胜。U 在两版本 11 均止于深入。

**从代码推导。** 固定宽度为 max(N, min(96÷4, 8+4+1))=13。10 的 N=12，实际内部上限 95，余 95−12−27=56。11 的 N=13，上限 96，余 96−13−31=52。两边均无法达到再开一轮深入的余量条件，取一次深入。[旧门槛 365–373](https://github.com/xxu29958-jpg/ew4-rebuild/blob/b57d56a74a1f8cfdcf714e3cd5a968afe73b9e50/src/search/panel_search.hpp#L365-L373) 为 3×max(18,5+13)=54。56 足够，52 不足。新门槛在这一轮仍为 54，U 已用 5，扣初筛 1 后的额外深入为 4。判断第三名是否有资格时 52≥54−4，绝不退回这 4 个节点。[panel_cut 28–48](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/src/search/panel_search.hpp#L28-L48) 仍受实际容量 max(2,⌊remaining/9⌋) 限制，两边为 6 和 5。第二与第三的深入分差要 ≤20。表未列出晋级时的精确两分，不能反填。

初筛 163–168、深入 295–299、决赛 452–456 写实际花费。深入 308 起和决赛 465 起只收下完整共同轮次。先升级已有样本，新增轮次还需要每名至少 9 个节点的开轮余量。三席需 27，10 还剩 11，修后 11 剩 7。修前 11 两名的 visits 为 5 与 4，多出的访问没有构成共同轮次。逐节点截断位置未记录。独立于以上观测，[theater_joint_tree_test.cpp 1652–1675](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/tests/theater_joint_tree_test.cpp#L1652-L1675) 只断言该夹具的 U 准入、消耗 ≤96、四层、至少两轮和三席，不保证指定赢家。

## 按频数复核

[完整表](budget96-panel.tsv)有 2,304 个受控输入，71 对两版 U 都赢，其余 2,233 对两版都输。以下各列各自在同一版本比较 10 和 11。

|两版共同落败子集|b57d56a|00536af|
|---|---:|---:|
|普通方案降级|217|0|
|战区指令变化|12|0|
|单位领令变化|0|0|
|普通方案访问数有变化|624|412|

修后少算的共同轮次按 U 停留阶段和席位分组。止于深入、席位不变、少 1 轮有 206+1=207 对。进入决赛、增 1 席、少 1 轮有 109+11=120 对。增 1 席、少 2 轮有 13 对。合计 340 对少 353 轮。原来两条 C 在[第 1450 行](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/evidence/ai-coordination-20261212/budget96-panel.tsv#L1450)和[第 1594 行](https://github.com/xxu29958-jpg/ew4-rebuild/blob/1e1d36ea81c2d5935580dee422cb4fe11d375a76/evidence/ai-coordination-20261212/budget96-panel.tsv#L1594)，修后两边均三席两轮，都不在这 340 对内。

## 可证伪的边界

最小构造可保留两个决赛竞争者，让第三个可选方案只进深入。在前两次观测 A 略优，第三次观测才揭示 A 的弱点。让可选方案的合法回应恰好把余量从 ≥18 降到 <18，且它自己落败。若同一输入下失去第三轮使 A、B 逆转，说明仍有预算敏感性。另检验无额外成本但顺序改变造成的逆转，区分实际花费和排序偏置。

应记下完整输入、模型与信息集、种子和各次抽样标识、方案内容、资格、排序、逐轮回应、缓存命中、费用游标、预算余量、截断点、完整性、分项得分、承诺、实际命令与双方反馈。已有数据未证明对所有局面公平、玩法变强或长局结果改变。
