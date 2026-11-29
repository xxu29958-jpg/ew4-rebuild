# 《1805》历史遥测与导出裁决账本

本账本适用于以 `dbcefe78c849cbfc5a0492c6524128049ba7daa2` 为基线的 Wave 64 Stage 1。重新取证时保留原始字节、版本和历史导出的原意。复核所用的文件路径、SHA-256、逐盘结果和旧断言原文保存在[机器收据](D:/Codex-EW4/20261110/v34-paper-research/wave64-settlement-unification/legacy_telemetry_ledger.json)。

## 1. 稀疏 timing 的实录时长（W50、W62-5、W63-1）

`timing.tsv` 的最后一个已提交行给出可见回合。记录器在 AI 规划和结算时累计 tick，人类操作、提示和淘汰也会推进 step。收尾时先写最后一个国家区间，再写最后一行 timing、闭幕快照和检查点，最后写 `steps.txt`。因此，复制时少了一行 timing 的副本仍可有完全正确的终步数。[记录器主循环](../tools/playthrough.cpp#L374) · [结尾写盘](../tools/playthrough.cpp#L457)

| R7 实录 | 终步数 | 全表行数 / AI ticks | 末行 ticks | 去末行行数 / AI ticks | 两种步数残差 |
|---|---:|---:|---:|---:|---:|
| 00-1805 | 126245 | 62 / 124971 | 1113 | 61 / 123858 | 1274 / 2387 |
| 07-1805 | 59275 | 36 / 58575 | 334 | 35 / 58241 | 700 / 1034 |

法国实录的旧经验上界分别是 `50 × 62 = 3100` 和 `50 × 61 = 3050`，两份不同长度的表都满足旧不等式。土耳其实录也同时满足 `700 ≤ 1800` 与 `1034 ≤ 1750`。仅有当前前缀和终步数时，剩余步数既可能来自已录回合中的非 AI 操作，也可能包含丢失回合中的 tick。物理写盘顺序允许这两种历史产生相同的可见证据，故总时长不可识别。去除独立终点证据后，全表和删行表都发布 `played_rounds = null`，而法国的 `committed_timing_round` 分别为 62 和 61。恢复所有原件后两盘实录时长分别为 62 和 36。

## 2. 十个 36 回合的观察窗（final-v34-eval）

逐个校验了 `replayability_10seed_36r/fra_s1805_36r` 至 `fra_s1814_36r` 的检查点 CRC-32。十盘均声明观察上限 36，终存档位于 R37，`player_won = null`。逐盘重算历史公式 `100 × cities + 0.15 × strength`，R37 排名第一的是中国（席 11）7 次、俄国（席 4）3 次。把这十个席位代入旧 drama 公式，四位小数均值恰为已归档的 **0.0812**。

当前裁决为 `campaign_ended = false`、`played_rounds = 36`、`eventual_winner_seat = null`，十种子 D3 drama 为 **PENDING / null**。法国 `s00_seed1805_seat-ablate-combined-arms` 和英国 `s04-gbr-obs6` 有焦点席霸权结算证据。移走终存档后，两盘仍能发布 **PASS / 0.4918** 与 **PASS / 0.3318**。[结算规则](../src/rules/battle_outcome.cpp#L182) · [验证矩阵](D:/Codex-EW4/20261110/v34-paper-research/wave64-settlement-unification/stage1_verification_report.json)

## 3. W33–35 的 11 条历史断言

| 原件与条数 | 被替代的预期 | 现行取证口径 |
|---|---|---|
| W33 B2，2 条 | one-round、both-round 两种到件状态都应读出 162 次城市易手 | 易手窗口须有时段和对应名册证据。各自证据充分的战术数据仍可发布。 |
| W34-3，4 条 | native、root、root 加单盘导出、含五项输入的完整 batch 都能沿用旧 D4 值 | 有资格进入 R26 分母的成员须有可用结果。已证明上限不足 26 的成员可排除。其余成员缺证时，该总体指标待定。 |
| W34-5，4 条 | single 与 batch 的 JSON 门禁三元组、发布表格行各一条，要求两种委派来源给出相同结果 | 指令/预备队的剧场指标与基于命令的替代指标分别按各自持有的证据计量，保留来源字段。 |
| W35-5，1 条 | 单独转移 theater-metrics 后沿用旧委派值 | 查焦点席的已提交行与分母，再确定委派结果。 |

机器收据以原标签逐条列出 11 项。原始核对文件位于研究根的 `wave63-contract-audit-scratch/independent-r1/`，分别为 `wave34-direct/named-closures.json`、`wave35-exact-closures.json` 与 `wave36-exact-closures.json`。逐字段裁决可查同目录的 `historical-adjudication60.json`。

## 4. W46 的 8 条失败盘断言及 W61-1 的样本身份

W46 的单盘和批量导出各包含席 00、02、07、31 四条旧断言。终存档分别位于 R62、R29、R36、R40，八次对照对应的四个检查点均为 `player_won = false`。历史修订已将焦点败局从未知改为已证实。当前结算还检查幸存国家的唯一性，四盘都有多个幸存国，胜方席位和胜方 drama 均为 `null`。机器收据逐项保留旧预期、当时修订和本次裁决。[W46 逐项对照](D:/Codex-EW4/20261110/v34-paper-research/wave63-contract-audit-scratch/independent-r1/w46-literal-and-current-oracle51.json)

W61-1 原件 `literal61/new-turkey` 的上限为 3，终存档在 R4，`player_won = null`，席 7 的 `defeated = 0` 且持有 915 格。该盘验证右删失及焦点波动 **0.0098**。另用上表 R36 土耳其实盘和三席合成用例验证“人类败北、多个 AI 幸存、全局赢家未知”。

## 5. 开发期存档

D022 第 3 项规定，游戏内负责当前版本的存档、冷读与续局。基线当前版本为 v28。需要取证的旧实录使用对应生产版本的宿主或经格式和 CRC 校验的离线解码器，并在收据中保留版本与校验值。Stage 1 读取了历史及当前版检查点，游戏内 v28 冷读与继续运行的验收仍按原生阶段执行。[D022 第 3 项](DECISIONS.md#d022) · [离线解码器](../tools/endgame_core/combat_and_endgame.py)
