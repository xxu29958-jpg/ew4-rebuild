# 战役线完成奖励与完成画面

2026-11-11，instrumented-63。最后一个普通任务的单关结果确认后，独立 C++ 发放战役线的一次性奖励，提交领取标记和收据，再显示完成画面。重复通关显示零新增奖励；退出重进显示已保存的收据。此增量补齐原有单关结算之后缺失的消费者，不改变关卡、AI 或胜负算法。

## 原版依据

冻结 x86_64 原库 SHA-256：`9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b`。

| 规则 | 证据和实现 |
| --- | --- |
| 进入完成场景 | 静态 `0x4a980` 将当前任务与 `0x6aa10` 返回的最后一个非隐藏任务比较，再进入 `SceneComplete` 模式 0；隐藏附加关不替代普通末关。C++ 使用同一目录中的 `originally_hidden`。 |
| 六条奖励 | `0x99c30` 的战役分支及 `0x9a211..0x9a2cc` 表为下表；单关奖励仍按已有星级算法单独结算。 |
| 一次性标记 | 原 getter `0x2c460` / setter `0x2c450` 读写总部 `+0x854+line`；已领取时三个显示值均为零。独立状态保存 `completion_claimed`。 |
| 勋章与徽章 | 原 `0x2bdc0` / `0x2be80` 的整数加法及负值归零语义；银行来源仍是当前权威总部和 CareerState。 |
| 军校刷新 | 原 `0x2bfd0` 每次增加 150 点，最高 450；界面显示奖励次数 1，即使现有余额已满。 |
| 完成图片 | `image_complete_hd` 中六幅战役结束图；新增到现有展示加载器，不作为原厂代码执行。 |

| 战役线 | 勋章 | 徽章 | 军校刷新次数 |
| --- | ---: | ---: | ---: |
| 帝国雄鹰 | 0 | 1 | 1 |
| 反法同盟 | 50 | 0 | 1 |
| 神圣罗马帝国 | 50 | 0 | 1 |
| 东方霸主 | 0 | 1 | 1 |
| 美国的崛起 | 50 | 0 | 1 |
| 日不落帝国 | 0 | 1 | 1 |

战役名称由既有本地化目录显示。奖励表、场景分支和图片选择来自静态链；另外运行原库领取标记端点 12 次、刷新端点 9 次，C++ 对照全部一致。没有把这些受控端点实验描述成原版整段 UI 实测。原探针不替换被调函数，只写合成对象；未启动原版 APP，原版三档保持。

## 运行和保存

`campaign_progress` 提供资格与结算；JNI 在候选 CareerState 上执行，保存成功后才发布状态。`CompletionMenu` 复用原征服结果窗口的尺寸、绘制和确认逻辑，新增战役分支；征服计算与奖励代码未改。

独立生涯格式从 9 升为 10，新增每条战役领取标记及当前完成收据；独立战斗格式仍为 5。旧生涯载入时新字段缺省未领取，不猜测原版存档迁移语义。保存器与编解码器共用当前格式常量，第一次轮换旧槽前保存其原始字节。原版玩家存档兼容结论没有因此改变。

## 验证与复用

证据目录为 `work/ew4-runtime/instrumented-63/artifacts`，指向 `D:/Codex-EW4/20261110/runtime63`。

| 检查 | 证据与结果 |
| --- | --- |
| 六条规则与例外 | `campaign-completion-test` 覆盖首次、重复确认、再次通关、普通末关/隐藏关、失败及刷新上限；原程序矩阵见 `completion-v1.txt`、`reference-completion-v1.json`、`reference-check-v1.log`。 |
| 相关回归 | `related-regression-v1.log`：战役完成、战役进度、生涯、成就、保存编解码和保存器六项通过；未重跑无变化的战斗/AI 原版矩阵。 |
| 旧格式 | `fixtures-v3.log`、`fixtures-v3/migration`：旧 v9 副本转 v10 完整状态相等，保留旧字节备份。 |
| 保存失败与重试 | `line-0-error-confirmed.xml/png`、`line-0-failure-unchanged.txt`、`line-0-retry-match.txt`：QA 专用 pending 路径故障显示真实失败、状态不变，移除故障后恰好发一次徽章/刷新奖励。 |
| 退出重进与再次通关 | `completion-restart-match.txt`、`completion-confirm-match.txt`、`line-0-repeat-full-match.txt`：恢复同一收据、确认回菜单不改变生涯，再次完成显示 0/0/0。 |
| 勋章分支 | `line-1-pending-full-match.txt`：反法同盟完成额外获得 50 勋章、0 徽章、1 次刷新，整份生涯与重放一致。 |
| 共用征服窗口 | 复用已验收 400 年受控征服副本；`conquest-result-match.txt`、`conquest-confirm-state-match.txt` 核对结果→既有公主提示→菜单，全状态一致。 |
| 最终候选 | v3 只给浅色面板上的刷新图标增加深色着色；两 ABI 库及全部资源与 v2 相同，见 `candidate-reuse.json`。升级状态不变、已领奖记录恢复及实际画面见 `qa-v3-upgrade-match.txt`、`v3-line-1-restored-match.txt`、`v3-line-1-completion.png`。 |
| 主安装 | v3 已安装 `org.ew4.rebuild`；成就显示保持，继续法国第 2 回合，资源 237/112/469。`main-after-menu/compare.log`、`main-after-entry/compare.log` 核对完整状态。原 37 个保护文件、24 份历史档及原版三档保持，另保留两份 v9 槽原字节，共 39 个保护文件；见 `protection-final.json`。 |

Android 终局使用隔离测试生涯中的真实末关数据 `campaign1_17.btl` / `campaign2_17.btl`，仅将测试胜负和回合置于终局；不计为自然打完整条战役。比较包含资源、领取标记、收据、完整战场及两套随机流；进入时按已有规则同步战役科技并消费一次音乐随机值。不同战役生涯的负例确实被拒绝，见 `comparator-negative.log`。

发现并修正的失败保留：最初旧格式备份阈值漏随版本升级，主机旧档副本检查拒绝后改为共用常量，未将该候选安装主包；夹具写入未关闭就回读、比较器漏模拟已有科技同步、UI 驱动初次连接未就绪及征服确认后漏等待公主提示均保留原失败记录，并修正对应测试步骤。没有放宽实际状态比较或跳过保存失败。

最终 APK：`artifacts/build-v3/ew4-independent-dev.apk`，SHA-256：`8874e504e260ef10654adb3764176e0754caf4d6702e379bb5cdca53ab2aedf4`。签名、最终 ZIP 和两 ABI 构建通过；只包含自研 `libew4_android.so`，原 352 项资源中 351 项保持、1 项目录更新，新增 1 张完成图集。运行资格来自 emulator-5582 / API36 / x86_64；本增量未取得新的 ARM64 实机资格。

完整自然征服、代表性整条战役、多设备/P95、外部服务裁决与 Owner 签收仍未完成，M2–M4 不因此宣布完成。美术隔离由独立 meishu 对话施工，现有结束图保留在游戏工程中，不进入其原创工作包。
