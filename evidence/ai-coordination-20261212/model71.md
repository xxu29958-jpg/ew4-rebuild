# 贝叶斯模型的跨任务迁移

[23627ff](https://github.com/xxu29958-jpg/ew4-rebuild/commit/23627ffa17717e50013f36405b0794f7c933148c) 对照 5640ede。Windows x64 Release。未开启对局、修改正式权重或扩充求解预算。

## 1805

[原训练入口](../../tools/calibrate_combat_model.py) 给出 26 个特征的顺序、标签、对照模型、区域与种子。共用[求解与校准](../../tools/strategy_lab/bayesian.py)、[分组比较](../../tools/strategy_lab/calibration.py)和[导出](../../tools/strategy_lab/cpp_export.py)。训练集拟合标准化和参数，验证集调正则与温度。独立种子留出和留一区域外推分开，后者允许不同区域共享种子。最终留出标签不再决定训练哪些头。对非法维度、重叠分组、无效标签、非有限导出参数显式报错。

[C++ 推断](../../src/algorithms/bayesian.hpp) 按模板维度执行原标准化、截断、Cholesky 二次型、概率、岭回归与不确定性计算。[1805 模型](../../src/rules/calibrated_combat_model.cpp) 仍拥有五项预测的用途与权重。调用来自 [战线状态](../../src/rules/theater_forward_state.cpp)、[撤退](../../src/rules/theater_forward_model.cpp)与[紧迫性](../../src/rules/theater_joint_intel.cpp)。源权重 Git 对象为 `69a3d4d6962fffd5602481afcbc03b43207bd265`，前后相同。

|核验|实际结果|
|---|---|
|[每 41 行取一行的配对训练](model71.py)|278/108/107 行训练、验证、测试。四类模型、五项输出、五个区域、导出的参数字节均相同。区域对照固定正则网格为 [1]，独立留出使用原完整网格|
|[C++ 推断](model71.cpp)|20,199 条归档特征加 8 组边界，每组 27 个设计值、15 个预测与不确定性数值、1 个综合值，前后 868,901 个 float32 逐字节一致|
|[原归档模型与 C++ 对读](model71-restore.py)|20,199 条均未触及 ±12 截断。五项预测的最大绝对差为 8.527×10⁻⁸ 以内。超出训练分布时仍须单独检查 C++ 的截断和小方差回退|
|现有消费者|模型、联合树、信念搜索、依赖检查与 Python 校准自检均通过|

同档摘要 SHA-256 如下，原始样本与未脱敏运行文件保留本地。

|内容|SHA-256|
|---|---|
|原特征表|`777e0e19dea88b476e3a5cd35268a0e15bd01b54f6503c0dee87ffa37270f5ec`|
|493 行的参数、指标、分组和标准化|`74e65cc6c3a025c1d42878de12b2191f39f5eff3898e50d47a7d68a57e972ae0`|
|493 行导出参数|`a3d69fe147a5fedc2a7bfa7049ea20852a72b1ddc997313849cf7c71699ae6f8`|
|新旧 C++ 每行 43 项的二进制输出|`3ae2326dff5e03583cefe41544e8635870ef042b2dc6a6c56329321f5f2dc93f`|

## 独立队列任务

[Python 测试](../../tests/portable_calibration.py)用 21 天、每天 14 次到达模拟排队和额外工作，按整天分组。三个输入为到达时间、服务时长、期限余量。二分类预测能否按时，连续头预测负载。新目录中只放公共 Python、[一个计算头文件](../../src/algorithms/bayesian.hpp)和[测试消费者](../../tests/portable_calibration_test.cpp)等测试源码。关闭用户包和站点包，训练并导出另一个 C++ 模型，再由 MSVC C++20 /W4 /WX 编译执行。56 条留出、168 项跨语言对照，最大误差 6.12×10⁻⁸。

调换同类型特征顺序的副本在消费者第 10 行静态断言失败。保留完整特征顺序时，翻转留出标签改变指标但不改变部署头文件。重叠样本、缺列、错误模型维度、重复特征名、缺少模型、非有限导出均有负例。

可独立运行 `cmake --build build --target portable-calibration-test` 和 `ctest --test-dir build -R portable-calibration -V`。该结果验证拟合到推断的迁移，不能推出所有决策和研究工具已经迁移，也不说明实战变强。
