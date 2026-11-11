# 商品发放与离线入口裁决

2026-11-11，phase73。当前独立版只初始化4个总部栏位，之前没有扩栏的生产消费者。原桥接版的八类实际发放已经取证，详见 [桥接资格](BRIDGE-QUALIFICATION.md) 和 `evidence/baseline/bridge-validation.json`；本轮复用该证据，不重复运行原包。

| 原结果编号 | 发放内容 |
| --- | --- |
| 0–3 | 385、1200、3600、10000勋章 |
| 4–6 | 5、10、30徽章 |
| 7 | 增加1个可用将领栏位 |

自研 `runtime/product_grants` 将这些数据接入现有CareerState：当前战斗存在时，勋章只写入战斗所拥有的总部；闲置时才写入闲置总部。徽章和总栏位仍由生涯单独持有，未增加第二份余额、随机源或存档格式。查询不改变状态，未知编号、满12栏位及超出已支持整数范围的发放明确拒绝；拒绝保持整个状态不变。整数上界属于独立存档的安全约束，不声称新增了原程序溢出行为取证。

phase73完成C++发放核心，随后phase76补齐下述Android内部保存交易。**玩家领取入口仍未启用，也不表示真实支付成功**。从4栏位到第5栏位的实际消费者已在C++验证：原第5次招募受容量限制，扩栏后招募成功并完成整份状态序列化恢复。八类原观测余额、有效/无效边界均通过；另从phase72的真实阿尔及利亚第2回合副本依次发放八类产品，整个生涯仅改变对应余额/容量，两路随机状态保持，序列化前后完全相等。

运行入口：`product-grant-test`；真实生涯副本使用 `product-grant-test --qualify <compiled-assets> <career> <new-directory>`；后续Android整份状态比较使用 `product-grant-test --compare <compiled-assets> <before> <after> <product-id>`。收据为 [product-grant-core-validation.json](../evidence/baseline/product-grant-core-validation.json)，私有输出在 `D:/Codex-EW4/20261110/runtime73`。

## 待Owner裁决的入口方案

已向Owner提交二选一，尚未收到选择；默认选中项或等待时间不构成批准。合同第二条及第八条要求单列外部服务的替代方式。

- **建议：明确标注的本地领取。** 八类产品沿用上述数量与现有招募/成长消费者，不收现实货币、不创建订单。广告停用，在线排行保留不可用说明，本地记录继续可查。Codex补界面、原子保存交易与实际Android操作后交付。
- **暂不开放领取。** 充值和扩栏保持不可用说明；单机既有奖励继续有效，但总部暂只能使用4个栏位。这是未启用的能力，不冒称已经还原全部取得途径。

本次没有用核心测试替代Android玩家入口和最终验收，也没有把桥接包的本地发放自动当成独立版离线方案已经获批。其他已授权的构建、设备和规则工作可以继续。

## phase76：Android内部保存交易

`nativeGrantProduct`复制当前权威生涯，在副本应用既有发放规则，保存成功后才发布内存状态与提示；未初始化、历史会话及无效商品明确拒绝。Java仅声明私有方法，当前没有玩家界面调用点，也没有订单、付款或商业服务接入。

专用5586/API36的`org.ew4.rebuild.artgrants76`运行独立JNI测试。对八类商品逐一制造实际`slot.pending`目录写入失败，确认返回错误、完整发布快照及两份落盘记录均未变化；移除本次空故障目录后重试一次。八份实际保存结果全部与宿主独立数量预期逐字段相等，包括战斗、HQ及两路随机状态。另一冷进程重新加载后实际再领取385勋章，整份状态再次匹配，证明后续消费者读到前八次结果，而非仅保留了文件。

构建：`D:/Codex-EW4/20261110/runtime76/build-v1/ew4-independent-dev.apk`，SHA256 `db371993fb8a88fbe6f844c13f76c11aab6d89ab11b5b117fcb4d5dc262f30b5`。两ABI库已构建，385个资源条目与phase74完全相同；仅在独立QA包执行x86_64事务，没有更新5582主安装，也未做实体ARM64或玩家领取界面验收。QA结束已停止。收据：[android-product-grant-validation.json](../evidence/baseline/android-product-grant-validation.json)。八类核心及第五栏位的既有消费者证据复用。
