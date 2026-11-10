# GitHub逆向与重写资料核对

2026-11-10，Owner提示网上可能已有解密包后检索。现有合同继续要求以手机冻结基线为准、C++独立实现；查阅第三方资料不改变合同或引入运行依赖。

## 可用于提速的来源

[aztksilence111/ew4-rewrite](https://github.com/aztksilence111/ew4-rewrite)提供C#重写工程、运行资料、`reverse/`机制文档及原函数实验。调查固定到提交 `65cad4cfb7fb3d3ea43e8e9259191dfff9814185`。作者README提供Android和Windows包，并明确标注设备验证边界；本项目没有运行或验收它的发行物。

已读取生命周期、回合经济、战斗目录、玩法、架构说明、原规则表和生命周期探针。七份原文及Git blob/固定链接索引保存在私有 `work/ew4-external/ew4-rewrite-65cad4c/`。它们是外部研究线索，不自动升级为本基线事实；没有把第三方实现或原版资源复制进本仓库。

具体可用方向：国家开始/结束的调用者和遍历、粮食短缺生产者、AI候选/评分、移动占领、死亡与事件、BILE动画格式。优先用已知规则和数据差异核对原库，再沿调用者定位，减少从全库盲搜。

已沿移动线索定位本版代价、寻路和目标消费者；在冻结SO上的隔离与自然对照已完成，见[MOVEMENT.md](MOVEMENT.md)。同提交`AI_MOVEMENT.md`现已补存为第八份固定来源（blob `efde907c23c3e7e62502aa59d6019cb01046d9cc`），只作为评分/消费者线索。三类战术候选已对本基线真实函数比较，见[AI-TACTICS.md](AI-TACTICS.md)，没有移植其现代规则改动。

## 已确认不能直接套用的差异

| 项目 | 外部资料 | 本项目冻结证据/要求 |
| --- | --- | --- |
| 原库摘要 | `c16905a2f6d155111a1ff702f2b0f8fbad09482dcedce08785a2bf7965fe7f63` | ARM64 `61216a08c65f52ffee1b38f60a414cac745a253b4ae73efbc82daa187df19b41`；不是相同二进制 |
| 军衔兵力表索引2/3 | 20/25 | 两ABI表及隔离调用为25/20 |
| 单位开始地址 | ARM64 0x53ef4 | ARM64 0x5395c；地址不能照抄 |
| 生命缩放/计划行为 | 文档说明现代默认保底1兵力、处理错过回合 | 本期保留原比例可能为0、精确回合相等 |
| 国家回合与随机顺序 | 文档说明按格ID排序，驻军按其所属势力处理 | 原领土表和真实调度顺序仍须按本基线还原 |

来源：[规则表](https://github.com/aztksilence111/ew4-rewrite/blob/65cad4cfb7fb3d3ea43e8e9259191dfff9814185/reverse/reports/runtime_rule_tables.json)、[生命周期](https://github.com/aztksilence111/ew4-rewrite/blob/65cad4cfb7fb3d3ea43e8e9259191dfff9814185/reverse/AI_AND_LIFECYCLE.md)、[回合经济](https://github.com/aztksilence111/ew4-rewrite/blob/65cad4cfb7fb3d3ea43e8e9259191dfff9814185/reverse/TURNS_AND_ECONOMY.md)。本地对照见UNIT-TURN及其哈希回执。不同哈希不能单独推出具体版本号，外部原包版本尚未确认。

外部探针部分以hook供应规则、地图或显示服务，必须逐项保留其边界。例如生命周期探针注入将领加成；不能把其整段通过数作为已核实本版将领查表的证据。该仓库架构文档说明尚未选定源码许可证，当前仅作研究定位来源，不整包移植其实现。

另一来源[Pyogenics/easytech-btl-editor](https://github.com/Pyogenics/easytech-btl-editor)是MIT的BTL编辑工具，README注明未工作、格式表未完成。可作格式线索；本项目已解析冻结101份BTL，当前未发现它能替代剩余运行机制调查的证据。

结论：找到的是有实际价值的逆向/重写工程，值得用于加速定位；尚未确认存在与手机完全匹配、可直接代替本合同交付的完整C++工程。其现代规则、第三方完整性声明和旧阶段记录均不能代替本项目验收。
