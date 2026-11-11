# 独立状态保存与恢复

当前已实现独立 C++ 状态快照、磁盘提交、恢复和规则续行，并已接入独立Android开发APK。保存范围是当前已建模状态，不是完整原版存档兼容，也没有把未解析原字段当作已经恢复。

## 状态与格式

`runtime::GameState` 组合已有权威局面、战斗事件/酒馆、国家游标/对白、总部已建模数值、AI排队/待续行动、搜索边界和两套随机源。规则仍直接修改这些既有对象；读取快照不重新加载部队、不重新附着将领、不重新播种，因此不会重复发生原加载时的兵力截断或行动重设。

独立格式4采用 `EW4CPPS\0` 魔数、显式版本、64位代次、内容标识、按字段编码的little-endian负载及IEEE CRC-32。float按位保存；索引统一编码为64位，与指针宽度无关。CRC用于发现损坏，不提供防篡改认证。输入有64MiB文件上限、集合/字符串边界、严格布尔值及结构检查；重复国家/单位身份、领土索引冲突、错误随机游标、缺少兵种等拒绝读取。

`content_id` 必须与调用方加载的内容清单标识精确相等，避免兵种索引在不同内容包之间错位。Android加载入口已用数据清单哈希绑定该标识；单元测试另用固定夹具标识。

格式2增加总部将领经验、名单与reserve，格式1继续读取。轮换旧记录前保留并核对原字节备份，冲突时停止迁移；APK升级及真实HQ恢复见[HEADQUARTERS-INTEGRATION](HEADQUARTERS-INTEGRATION.md)。

格式3增加待确认的国家灭亡提示，生涯格式7嵌入该战斗格式；生涯1–6仍按战斗格式2读取。旧格式槽位在轮换前逐字节备份。instrumented-56验证14份历史战斗副本（格式1/2）迁移、主生涯6→7升级、提示冷启动及保存失败恢复，见[BATTLE-MESSAGES](BATTLE-MESSAGES.md)。

## 磁盘提交与恢复

调用方提供独立应用拥有的既存槽位目录，使用 `slot-a.ew4save`、`slot-b.ew4save`、`slot.pending`、`slot.lock` 及格式升级的 `format-vV-generation-N.ew4save` 备份。原厂 `game*.sav` 和玩家原目录不作为写入目标。

1. 获取进程锁，检查已提交的两份记录；调用方期望代次必须仍匹配，否则拒绝旧状态覆盖新进度。
2. 将新状态写入pending并刷盘，然后发布到较旧/无效的那一槽。最新的有效记录在此次提交中保持不动。
3. 读取选择最高有效代次，明确报告另一份损坏以及pending残留。首次写入中断时可同时返回“没有已提交状态”和“存在未完成写入”，不假装恢复成功。
4. 两份均损坏时明确失败并保留文件；未知版本或内容不匹配也不自动回退并覆盖。有效上一份恢复后可以继续保存，保留该有效记录。
5. 发布后若无法确认持久化/完成通知，返回 `commit_uncertain`，要求重新读取确认，不把它报告成肯定未保存而直接重试。

Windows使用文件刷新及同目录替换；Android/POSIX使用文件fsync、rename、目录fsync。进程退出释放OS锁，残留锁文件不永久阻止恢复。平台依据：[FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers)、[MoveFileExW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexw)、[fsync](https://man7.org/linux/man-pages/man2/fsync.2.html)、[rename](https://man7.org/linux/man-pages/man2/rename.2.html)。当前证明的是规定阶段的进程异常退出，尚未做设备断电和文件系统故障实测；尤其不把Windows名称替换等同于已证明整条存储栈断电持久性。

格式4增加已抽样的将领语句，生涯格式8使用该战斗模式；生涯7仍使用战斗格式3，1–6仍使用格式2。instrumented-57的三类实际提示、冷启动与保存失败重试通过，主生涯7→8保留两份v7原字节，14份历史副本状态保持；详见[BATTLE-MESSAGES](BATTLE-MESSAGES.md)。

## 验证与复用

Windows 67项CTest通过。内嵌状态给现有字段赋非默认值，直接比较完整模型，不仅检查编码再编码；独立CRC算法核对，逐截断点/负载单字节改动均拒绝，另有合法校验和下的集合边界/随机游标错误以及版本/内容/身份拒绝。

Windows与Android x86_64分别用新进程读取排队中的移动，继续攻击、完成玩家交接并再保存，完整状态及随机续流与不中断执行相等；两代快照跨平台逐字节相同。另在写入、刷盘、提交三个位置直接退出进程，重新启动核对选中代次/资金/中断标记，再从未提交中断继续原行动。首次保存中断也单独核对。腐坏恢复、并发/陈旧代次、无法写入、未知版本保护及提交结果不确定均有断言。

真实冻结回合8存档初始化为5372格/五国的当前模型，独立快照191230字节，完整字段读回一致；在2786→2943与2953→2955两次既有真实地图移动之间插入保存/恢复，最终局面、领土顺序、事件和随机状态与不中断路径一致。这是已解析状态的独立恢复，不能外推原版玩家存档完整迁移。

本节历史构建为instrumented-26的v2。生产代码在runtime-v1之后没有改变，仅补充真实地图连续移动案例：已有进程恢复/中断/损坏资格直接复用，Android只追加新地图案例，未重跑整套运行矩阵。ARM64只有构建/依赖资格。原版PID及槽3/5/6保持；未写手机或桥接AVD。工具/日志/版本哈希见`evidence/baseline/independent-save-validation.json`。

## 接入与边界

`encode_game_save`/`decode_game_save`供内存快照和诊断；`save_game`/`load_game`供应用私有目录使用。保存代次只在成功后前移，`commit_uncertain`先读回；UI必须消费恢复/未完成写入标记，不能静默隐藏。

模式1/2/4的已建模局面可保存，网络模式不在此实现内。HQ成长、独立格式升级、Android操作/生命周期已接入；总部完整库存、未解析事件与记录、原始随机播种/保存习惯、画面/选择/动画恢复、原版玩家迁移仍未完成。存档唯一账本仍为[#1](https://github.com/xxu29958-jpg/ew4-rebuild/issues/1)。


## 跨关卡总部（instrumented-28）

新增`CareerState`与`save_career/load_career`，独立魔数EW4CPPC、版本1、profile内容哈希；当前战斗使用格式2字段，空闲总部与战斗总部不能同时有值。与既有GameState共用磁盘实现，旧战斗格式与备份规则保留。整个总部/当前战斗一次提交；历史开发槽单独保存，返回历史槽不能覆盖当前总部。真实招募、上阵成长、换关、强制结束恢复及中断反例见[CAREER-INTEGRATION](CAREER-INTEGRATION.md)。
