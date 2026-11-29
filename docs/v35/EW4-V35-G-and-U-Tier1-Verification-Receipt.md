# 《1805》V3.5 G／U 第一层验收回执

**通过。** 分支 `feature/v33-game-ai-topconf-excellence`，基础提交 `2dd1a0433b07414fc070bb59fa199369a846fb55`。工作树候选指纹 `2bd215bd1ba0c1221ca52061e3c926994e2420d863320f99639843db92af6ff5`，主机 SHA-256 `8271c404af6b6071e6d9e16e782d87ed89cc9c6d966ba0c2f4f09c96312c9a83`。全部变更留在工作树，等待协调者复核。

## 门禁

|项目|实测结果|
|---|---|
|串行 CTest|119/119 通过，99 项基线、2 项 Stage 0b、18 项 Stage 3。失败、跳过、停用均为 0，耗时 167.09 秒。|
|法国 1823 冻结回放|同一初档，543 步。现场运行绑定 2a4c919 的独立裁判，默认及显式 00 的命令、真实单位行动、逐步三路 RNG、初末 v28 字节相等。U=0/1 两种条件下，λ=0 与绕过 G 均一致。|
|雾战|00、10、01、11 各 33/33，隐藏泄漏各 0，六个可见阳性对照各 6/6。每个隐藏案例都有可比 tick。|
|ISMCTS p95|原负载 6.6621 ms，U 拒绝负载 7.0673 ms，三角色 U 提案实际入树的负载 2.8758 ms。阈值 <15 ms。|
|OEP p95 与 A3N|基线 all／pivotal 0.0790／0.0920 ms，2.855×。G+U 为 0.0333／0.0461 ms，5.400×。两项 p95 均须 <1 ms，配对中位数须 ≥2×。|
|堆、栈、未定义行为|分配阳性对照 1，三个 rollout 层及重排分别 0／0／0／0。独立栈采样峰值 8000 B，按阶段记录于 JSON。11 个实际参与计算的 TU 以 UBSan 插桩，14 个规则用例通过，整数溢出对照触发陷阱。|
|源码与环境|211 个 src 文件全部 ≤1,000 个 LF，最大 968。仓库及本阶段物理 Python 文件逐个 <900 行。全部改动文件为 LF。依赖脚本退出 0。51 个原 fixture 逐值核对，另加 2 个 Stage 0b fixture。|
|Stage 1／Stage 0b|settlement_witness 原件保留，world_endgame 自测通过。法国 R1–R3 的 6 份旧探针、命令、逐步 RNG 和终档与 Stage 2 均逐字节相同。旧有 6 处冷读续跑门禁通过。|

## v28 结算与身份

7×5 棋盘以 v=2、e=1 绑定。两臂攻击前的守军同为 40 HP。同一待攻击状态仅替换 BattleRandom 的输入，7 清除守军，1 使其幸存。三角色的独立子例先实际结算准备炮击，并验证守军幸存时解除本次接应。

|实际结算|接应结果|
|---|---|
|步兵从 16 到 9 并清除 17 的守军|e 经 15→16→17 入城，实际路径和身份与独立行军裁判相等。|
|原守军幸存|撤销突破接应，改策结果与相同局面关闭 U 的普通规划相等。|
|骑兵在 16 击杀并另行从 16 占领 17|e 仅沿 15→16 屏护，城内占领者仍为 v。|

以上两种前锋、两种战果均覆盖即时和排队，共八个攻击结算后切点。每个切点执行连续推进、v28 编解码推进、另起进程恢复推进。逐分支核对同一 e、命令、路径、完整终态与三路 RNG。另测待攻击、待接应、换人、再占、耗尽、改派、提示与重复结算。v28 编码字段保持原顺序。

## G 与 U 的实测暴露

real_genomes=72 unordered_pairs=2556 roots=8 H3=54 different_endpoints=2250；slots=8 scores=+2.25,-2.25 difference=4.5 bound=6 ordered_pairs=4096。 material leaves=10368 artillery_deaths=10109 vanguard_deaths=1040 held_after_reply=213 safe=378 unpaid=-400 paid=760 pair_results=11。负势折扣对照 +1.9，深度偏差对照 1.71，无折扣闭走精确为 0。

|法国 R1–R3|评审行|规划机会|实际动作／结算|G 建表|U 检查／合格提案|
|---|---:|---:|---:|---:|---:|
|00|231|1221|549／549|0|0／0|
|10|231|1221|549／549|20|0／0|
|01|231|1221|549／549|0|3／0|
|11|231|1221|549／549|20|3／0|

乌尔姆公开地块 6797，威尼斯 8314。按真实行动席归属。三回合观察窗内各臂分别记录 8 和 1 次以两城为落点的行动。此窗口没有自然兑现的 U。受控夹具固定已获准的候选与种子；这些结果验证执行语义，不能估计自然盘胜率。

## 五个规则实现文件

|文件|LF 行|
|---|---:|
|`src/rules/ai_oep_wavefront.cpp`|194|
|`src/rules/theater_surge_entry.cpp`|151|
|`src/rules/theater_joint_surge.cpp`|89|
|`src/rules/ai_oep_surge.cpp`|120|
|`src/rules/ai_surge_execution.cpp`|120|

## 近上限源文件与新增验收源码

|文件|LF 行|
|---|---:|
|`src/rules/theater_joint_intel.cpp`|968|
|`src/rules/theater_joint_tree.cpp`|951|
|`src/rules/theater_forward_state.cpp`|938|
|`src/rules/theater_diplomacy.cpp`|923|
|`tests/operator_fixture.hpp`|167|
|`tests/operator_genome_oracle.hpp`|148|
|`tests/operator_joint_timing.cpp`|96|
|`tests/operator_matched_resume.py`|40|
|`tests/operator_oep_timing.cpp`|124|
|`tests/operator_surge_test.cpp`|423|
|`tests/operator_wavefront_test.cpp`|280|
|`tests/operators_off_replay.py`|78|

## 可复核材料

- [机器可读总账和逐文件哈希](../wave64-stage3-gu-operators/stage3_gu_verification_summary.json)
- [完整串行 CTest XML](../wave64-stage3-gu-operators/ctest-release.xml)
- [八个冷读分支及存档哈希](../wave64-stage3-gu-operators/build-host/surge-matched-zaopfs_a/receipt.json)
- [冻结回放哈希](../wave64-stage3-gu-operators/build-host/operators-off-2wbop5zy/receipt.json)
- [四臂雾战逐案例结果](../wave64-stage3-gu-operators/fog/8271c404af6b-giail7b3/result.json)
- [四臂两城读回](../wave64-stage3-gu-operators/smoke/8271c404af6b-r8fvbawe/result.json)
- [Stage 0b 逐字节对照](../wave64-stage3-gu-operators/stage0b_passive_parity.json)
- [G+U OEP 原始样本](../wave64-stage3-gu-operators/timing-active-oep.log)
- [U 可行提案 ISMCTS 原始样本](../wave64-stage3-gu-operators/timing-positive-ismcts.log)
- [UBSan](../wave64-stage3-gu-operators/build-host/operator-ubsan/receipt.json) 与 [栈采样](../wave64-stage3-gu-operators/build-host/operator-stack/receipt.json)
