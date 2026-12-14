# 空间、分配、预测、进化和运动

[合同 D026](../../docs/ALGORITHM-PORTABILITY.md) 的同输入保护。全部使用研究分支，正式调用方与独立测试共享代码。

| 提交 | 可复用算法 | 1805 保留的规则和数据 |
|---|---|---|
| [8f5d084](../../src/algorithms/graph.hpp) | 有向有限距离、视野半径、连通分区、双中心和整数势场 | 视角、地形边、转运、可达上限与据点价值 |
| [8e80fb4](../../src/search/assignment.hpp) | 去重、可行指派与回填、多维资源占用、进度估计和库存调节 | 预备队资格、可用经费与粮食、到达时点、实际扣费 |
| [1568ae5](../../src/search/adversary.hpp) | 节点扣账、对方回应、延伸、价值分解和[概率预测](../../src/algorithms/forecast.hpp) | 任务、目标、行动合法性、损耗依据和局面权重 |
| [df1d4fe](../../src/search/permutation.hpp) | 顺序交叉、成对继承、变异和前置资源释放 | 备选行动、换防与协同条件、原六项概率和实际提交 |
| [同次](../../src/algorithms/motion.hpp) | 圆角、横移、阻尼和弧线插值 | 屏幕坐标、停靠、美术参数和渲染，无结算写入 |

## 预报下界

[7b61eed](https://github.com/xxu29958-jpg/ew4-rebuild/commit/7b61eede07f0afeab76673fc14181f899d0a34a6) 单独处理 [#106](https://github.com/xxu29958-jpg/ew4-rebuild/issues/106)。旧版在受威胁的低后验分支允许下界 0.04 高于上界，违反夹取函数的前提。改用一个下界，保留原 MSVC Release 的 0.04。四类任务、14×12 组强度、64 组组合和 3 种抵达时间共 129,024 个构造输入，其中 332 个进入该边界。修复前、修复后和预测抽取后每行特征、两种预测、动量、余量与标记均一致。不能按这些构造比例估计实战发生率。

## 验证

- [空间](../../tests/spatial_test.cpp)与全对最短路独立核对 384 张图。[分配](../../tests/allocation_test.cpp)覆盖多维预算、回填与 462,000 组库存边界。[预测](../../tests/forecast_test.cpp)覆盖不同节点余量及接续。[顺序与运动](../../tests/methods_test.cpp)用装卸资源、重复位置与停靠作为独立例子。生产算子原有零堆分配检查通过。
- 用 [methods80.cpp](methods80.cpp) 对照 1568ae5 和 df1d4fe。8,192 次组合的顺序、主次选择、签名和随机状态相同。4,096 组路径和 4,096 组弧线共 207,299 个点，位置、转角及视觉参数逐位相同。
- 对照 2f9990b 与 df1d4fe，复用 [439 份 V29 输入和同一观察口径](transfer75.md)。3,165 个候选，382 次联合选择，合计 32,469 节点，单次不超过 96。422 个真实首令有结算。除了计时，逐列差异为零，有序摘要 `b8e08b16f16d813caea8b50fa3ac5fd27ba1637c1c77dcfa9ebdd10dfc3970ed`。同机 x64 中位 6.694→6.641 ms，P95 17.617→17.537 ms，本次观察进程峰值 90,071,040 字节。相关样本的一次计时不足以说明提速。也没有据此推断长局胜负。
- 独立 CTest 名为 `spatial-independent`、`allocation-independent`、`forecast-independent`、`methods-independent`。以同一 x64 Release、C++20、验收配置编译 [forecast79.cpp](forecast79.cpp) 和 [methods80.cpp](methods80.cpp)，链接相应版本的规则库，后者另链接表现库。分别保留标准输出。对照程序会核对次序、覆盖、内容和边界。可加 `--msvc-reference` 核对本次编译的摘要。其他工具链按同工具链前后比较。

```text
python -B -I -S verify-methods80.py --forecast before79.tsv after79.tsv --operators before80.txt after80.txt
```

此阶段只验证以上边界。跨规则完整决策、独立数据训练与交付、额外候选的预算敏感性另验。未更新既有试玩包，未合主线。
