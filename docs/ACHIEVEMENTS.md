# 本地成就、总部评分与收藏

2026-11-11，instrumented-62。主菜单已接通累计战役星数、总部军衔/爵位等级和评分、三洲最高统治年数、八位公主的解锁与领取状态。收藏按钮复用现有总部领取路径。在线成就和排行榜明确显示未接入，不伪造服务成功；最终离线替代策略仍待 Owner 裁决。

## 原版依据与实现

冻结 x86_64 原厂库 SHA-256：`9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b`。

| 项目 | 证据 | C++ 对应与边界 |
| --- | --- | --- |
| 本地入口 | 静态 0xa4dd0 打开 SceneAchivement，0x98590 加载 form_achivement | 主菜单本地页与外部服务分开 |
| 累计星数 | 0x2c200 汇总 8×20 个任务成绩；原程序三组受控输入 | 读取 campaign.best_stars，不读取已消费的科技星章库存 |
| 星数上限 | 静态 0x2c240 / 0x6a890 按每条战役连续任务名计数，每关 5 星；冻结数据 84 个主任务 | 当前 420 星，国家分支不重复计数；上限来自静态链和数据，未单独运行原 getter |
| 总部经验 | 0x54d20 / 0x54f40：300/60 基值、当前经验和此前等级门槛之和 | 复用既有等级表，计入待命和已上阵总部将领，排除普通关卡将领 |
| 军衔等级/评分 | 0x53e80：100 起点、121 门槛、单精度 1.214 倍递增；0x53f80：总经验除以 10 | 保留截断及整数语义，不改变实际晋升/成长 |
| 爵位等级/评分 | 0x53f00：50 起点、56 门槛、1.125 倍递增；0x53fe0：总经验乘以 4 | 同上 |
| 统治与公主 | SceneAchivement 读取三个最高值及八个解锁标志 | 复用已验证征服进度；显示限制 0–999 年，领取走既有权威状态提交 |

原程序运行覆盖 108 组名册和 3 组星数，包括空名册、等级变化、稀疏槽位、满名册及不同经验值。没有替换原函数被调者，未启动原版 APP，原库和原版三档哈希保持。观察矩阵 SHA-256：`f08894d5ad451cb5aaaf77e93f2fa78a3da4ea666491bc3da935f8d394b31231`。

`runtime/achievements` 从唯一 CareerState 派生只读摘要，经 native_game JSON 提供给 ScenarioMenu。查看不抽随机数、不写成绩、不新增存档字段；收藏领取后用既有状态回传刷新成就页。

## 实际验证

所有本地证据位于 `work/ew4-runtime/instrumented-62/artifacts`，指向 `D:/Codex-EW4/20261110/runtime62`。

| 验证 | 结果与证据 |
| --- | --- |
| 规则 | 基础断言和原版 108/3 对照通过：logic-v2.txt、reference-achievement-v1.json |
| 空白生涯 | 0/420、等级 1、评分 0；菜单→成就→收藏→返回的整份生涯保持：fresh-v2-readonly.txt |
| 战役成绩 | 复用已验证土伦通关档副本，显示 5/420；查看前后完整状态相等：campaign-readonly.txt |
| 征服记录 | 复用先前受控 400 年记录，显示正确、查看不改状态：conquest-ready-readonly.txt；不计新增自然通关 |
| 收藏领取 | 成就→索菲娅收藏→领取→返回；状态立即变为已领取，军衔等级/评分 11/63、爵位 25/2880。完整状态恰等于一次既有领取规则：v3-claim-exact.txt |
| 冷启动 | 候选升级和领取后的冷启动均保留完整生涯：v3-upgrade-restart-readonly.txt、restart-readonly.txt |
| 外部入口 | 排行按钮明确显示在线服务尚未接入，本地页可继续使用：online-unavailable-ready.xml |
| 主包 | 实际查看成就后继续法国第 2 回合，资源 237/112/469。菜单无状态变化；进入战场仅有既有的一次音乐随机选择：main-after-menu/compare.log、main-after-entry/compare.log |

失败没有跳过：最初用要求存在战斗的旧比较器检查空白生涯，失败后补上支持无战斗的完整 CareerState 比较；不同生涯负例确实被拒绝，见 fresh-readonly-v2.txt / readonly-negative.txt。初次征服操作赶在初始化完成前，保留记录并在同一进程菜单就绪后重新取基线。主包被 QA 专用驱动的包名限制拒绝后，改用显式指定主包的 UIAutomator 操作，未放宽驱动保护。

## 构建、复用与保护

最终包：`artifacts/build-v3/ew4-independent-dev.apk`，SHA-256：`764dbed247c5c9ae51ce856fc94b03aaa9f75ca1bbb355989e7c2f0f9c02e598`。两 ABI 构建、最终 ZIP 和签名检查通过，已安装 org.ew4.rebuild；运行目标 emulator-5582 / API 36 / x86_64，本增量没有取得新 ARM64 实机资格。

352 个资源与 phase60 相同；本阶段 v1→v3 的资源及两 ABI 库相同，后两次仅调整 Java 文本与位置，规则对照直接复用。最终截图 v3-achievement-updated.png、main-achievements.png。成功构建已自动删除两份中间 APK，保留最终包与收据。

protection-final.json 确认主进度、37 个保护文件、24 份历史存档、选项及原版槽 3/5/6 保持；没有格式变更或新迁移。QA 已停止，原版继续保持停止状态。

本地成就接入不代表全游戏验收。自然完整征服、多设备/P95、外部服务裁决与 Owner 签收仍未完成。

模式调查旁证：Android SO 加载 form_mainmenu；多人按钮只存在于 layout-1024.xml 的 form_mainmenu_mac，相关回调仍存在。科技布局只有 cbtn_0..4，第六经济组回调存在而没有对应控件。均为静态可达性线索，不据此删除合同范围；继续沿用 Issues #2/#3。
