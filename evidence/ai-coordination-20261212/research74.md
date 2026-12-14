# 离线研究迁移与复现

[迁移 a222b0f](https://github.com/xxu29958-jpg/ew4-rebuild/commit/a222b0f515e7bb0656df8ee4bb66ffd07880864a) 与两次修复分开。没有发起 1805 对局，也没有导入新游戏权重。

## 保持数学与计算次数

[数值核验](research72.py)覆盖 2D 网格与 3D CVT 的 MAP-Elites、拉丁超立方和 Iso+LineDD、CVaR 下行风险、代表方案提取、分项区间损失、CMA-ES、单群与多群 α-Rank、Hodge、强连通分量、排名稳定性、重采样、配对与非参数统计。[通用代码](../../tools/strategy_lab/)不读 1805 文件。1805 保留八维参数、先验、目标与评价，原脚本入口仍能调用。

固定串行连续输入下每种档案 13+4×9=49 次评价，CMA-ES 1+7×6=43 次。迁移前后及 #103 修后，完整比较结果均为 13,153 字节，SHA-256 为 `193e7767d7c9bfddb62ba7e8823815f0cf4df5ca07cdb611793a0ba9cc6f1ca5`。可在仓库根运行 `python -B evidence/ai-coordination-20261212/research72.py <新文件.json>` 比较。

## 两个复现缺陷

- [#103](https://github.com/xxu29958-jpg/ew4-rebuild/issues/103) 经 [b8c99e4](https://github.com/xxu29958-jpg/ew4-rebuild/commit/b8c99e42f4688fb694084ff68f0c0627863e8172) 修复。[延迟先提交的同分项](restart73.py)时，串行/并行保留的编号由 1/2 变为 1/1。12 次评估中第 9 次后续跑，提案差异从 3 次变为 0。档案保存随机状态、未用的高斯样本、格子插入顺序和任务身份，写完后再替换。旧版档案可读，缺失随机状态时通用库显式警告，不能认定为连续运行。
- [#104](https://github.com/xxu29958-jpg/ew4-rebuild/issues/104) 经 [62da695](https://github.com/xxu29958-jpg/ew4-rebuild/commit/62da695e8eebfe8cc3276d8b834147fce19dcfea) 修复。原两个入口仅凭 rounds.tsv 复用结果，向旧种子 1805、36 回合的目录请求 9011、999 回合和不同策略也被接受。新入口由[通用收据](../../tools/strategy_lab/artifacts.py)校验输入与完整文件，再按[本作规则](../../tools/observation_runs.py)核对参数、种子、席位、V29 存档、步数和结束状态。训练档案和独立验证互验数据与种子，未知身份的历史档案仍可单独分析。
- [实际 V29 副本核验](identity74.py)使用 f07076c 的已结束记录，种子 3939080997，席位 2。拦截运行入口，只在新目录复制一次既有输出，另一调用方成功复用。10 次非法参数、输入不符、缺证或输出被改均拒绝，原记录完整。此项没有启动游戏，无法由此判断是否曾污染某份旧报告。

## 独立使用与负例

- [四维分配问题](../../tests/portable_research.py)分别运行两种档案，各比较 34 次连续评价与 16+18 次分段评价，中途重排 JSON 字段。两个终档、提案顺序、统计一致。另验不同维度、身份、损坏检查点、两个目标区域、排名、优化、非独立重复样本和区间估计。
- [结果复用](../../tests/observation_identity.py)检查输出变更、构建不同、留出重叠、缺少结果和缺失身份。两项在 CTest 中可用 `ctest --test-dir build -R "portable-research|observation-run-identity" -V`。原排名、世界终局、观测器和 MAP-Elites 自检通过，读取原 R7 记录。旧自检改变了续跑批次，已按设计警告。
- 对局矩阵中的 `applied_doctrines` 指示是否传入指定风格，未用 `--use-tuning` 的标准对照不能解释成各风格实力。以上验证没有比较新旧游戏强度。
