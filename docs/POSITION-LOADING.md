# 从原版文件初始化战斗局面

`content::initialize_combat_snapshot`现从解析后的BTL/存档、世界地图和独立战斗目录，生成既有伤害解析器直接使用的局面。国家按记录下标分别持有状态；所属国家从格归属解析，兵种由该国的army name、类型、等级查找。地图移动费用和部队剩余移动各存一处。输入取证记录保持不变。

当前输出只覆盖已验证的战斗/移动初始化字段，**不是完整存档恢复或独立游戏运行时**。经济资源、事件、总部成长、行动标志等仍保留在原始解析记录中，尚未成为可执行状态；输出API和测试名称明确这一范围。总部来源的将领（部队+18非零且将领ID非负）明确拒绝，不偷偷改成场景将领。M0继续，M1未达到。

## 证据与加载顺序

地址除特别注明外为冻结ARM64 SO，哈希见BATTLE-FORMAT。负载入口`0x7c658`先载地图、国家、归属和覆盖，再创建/加载部队。部队定义按当前格所属国家选择，不能从记录中猜一个不存在的国家字段。

| 来源/消费者 | 已实现行为 | 资格边界 |
| --- | --- | --- |
| 国家`0x592b8` | 记录+16为关系分组；+12非零为AI；+60按float位模式读取防御 | 关系分组不是国家ID；其他国家字段尚未全部执行 |
| 世界格`0x4fda8` | 两层terrain ID/variant计算植被与移动费 | 不是寻路、单位地形适应或触控规则 |
| 覆盖`0x51594 → 0x4e444` | +4建筑类型、+5等级、+9设施；255表示无 | +6是建筑字段，不能当植被；其他覆盖字段仍在原记录 |
| 部队`0x53760 → 0x52634` | 先恢复存储值，再按基础上限/将领上限分两次截断换算兵力；正移动值重设，非正值不补满 | 不等于恢复行动资格；HQ来源尚不支持 |
| 将领`0x55c6c / 0x564d4 / 0x6af14` | 场景基础能力/物品/技能前缀，军衔HP加成 | 总部升级及共享对象待接入 |
| 移动`0x56c98` | 非舰船用movement能力；炮兵活动技能6再+2；舰船仅技能18给1；装备function9按类别/all追加 | 活动技能保持原前缀规则，不重排 |
| 士气`0x53418` | byte14基础士气、byte15期限门槛；国家+176修正及技能22/3分支 | 国家+176经济含义未命名；运行时+0x48初始化为0，其后邻格消费者与回合到期见MORALE |

军衔0–14的HP加成来自`0x18f220`：`5,10,25,20,28,36,44,54,64,74,86,98,110,125,150`。保留rank2高于rank3的原始值，不主动平滑。等级越界、零/负上限或计算溢出明确失败；不声称异常输入行为与原版一致。

正的存储移动会重设为兵种基础值，基础值仍大于0时才加将领效果，即使没有将领也会重设；零和负的存储移动最终为0。士气期限不大于2时才加国家修正，修正最低-3、结果最低-3；技能22免除国家修正，技能3在最后清除负士气。加载器现共用运行时士气写入。非零国家修正及士气技能增加了隔离原版函数的组合对照；若干移动/物品分支仍为静态加合成测试，不能提升为自然玩法实测。新证据与边界见[MORALE.md](MORALE.md)。

## 地形叠层

12字节世界格中，+0/+1是第一层terrain ID/variant，+4/+5是第二层。第二层ID 11表示无；此分支植被为0，即使第一层本身为forest也如此。

两层均为forest时，将两个variant的XML `n`相加：大于2时植被2、费用取forest；否则植被1、费用取plant。其他组合费用取两层类型费用最大值；其中一层为forest时按该层n区分0、1–2、>2三档植被。定义缺省n为1。目录升级为`EW4-COMBAT-CATALOG 2`，新增10组共59个variant的n；旧v1目录须从冻结XML重新生成，历史文件不覆盖。

## 原版重新读档对照

专用AVD `EW4M0_20261110`中，从正常菜单读取冻结槽6（回合3，403/131/278），未进行部队行动。观察器在x86_64地图初始化`0x84910`自然调用中取得本次地图对象，再只读采样整张世界地图和已静态检查的getter。查询前后内部随机状态同为`db0ef178ba9ed30c`。源码/原始记录在`../../work/ew4-tools/loaded_position_query.py/.js`及`../../work/ew4-runtime/instrumented-05/load-query-v2.jsonl`。

从原始文件初始化的C++结果与该记录对照：

- 5,372格全部比较active、主地形、植被、移动费、国家归属、建筑及设施；其中441格active。观察器的对象序号按唯一国家名映射到存档下标，没有混用关系分组。
- 34支部队全部比较11个兵种定义字段、兵力/上限、士气、老兵级别、堡垒冷却、移动；10名将领比较ID、军衔/爵位、技能前缀长度、7项能力和两件装备。
- 同一加载结果交给原伤害输入解析器，比较每支部队的最小/最大攻击、抽样数、装备和邻格项；全地图53,720项防御查询按float位模式完全一致。
- Hood由存储149/244变为147/244，Claude由124/179变为122/179，Treville保持162/216。与先前回合2只加载掉兵实验共同支持两次截断规则。

失败采样保留为`load-query.jsonl`：它在读档前有一个有效快照，但读档后仍持有旧地图地址，访问失败；getter拦截未捕获自然加载中内联的查格路径。该读档后失败排除于资格证据，属于观察器缺陷。新观察器以实际初始化入口取得对象，避免复用地址；成功记录不依赖旧指针或固定PID。

槽5/6哈希分别保持`878b7f159a9bbf1270f76976392c3c6f3fdc420ed502f142ea71b6fda6c356c6`、`316bbf814bd1a45d6682568b3f131992fbd524b006ee654531b96b654072f84d`。正常退出会更新实验AUTOSAVE，受保护源槽未变。手机原版与玩家数据未访问。

## 验证与复现

Windows14项CTest通过。Android x86_64完整加载/目录/原版查询比较通过；手机ARM64只运行自研ELF内嵌合成初始化、目录错误输入和既有战斗案例。两ABI依赖仅libc/libm/libdl。两次导出目录和观察夹具字节一致；在存档副本中把Hood兵力149改150，比较器在unit3185报错并退出1。未覆盖原档。

精确源码、输入、工具、二进制和测试日志哈希见`evidence/baseline/position-validation.json`。此回执替代当前源树的测试说明，旧content-validation保留其历史资格。结构读取101个BTL的既有结果不等于本初始化器已对101关逐局动态验收。

```powershell
python tools/compile_combat_catalog.py <冻结assets> <新的catalog-v2.txt>
python tools/export_position_observation.py <load-query-v2.jsonl> <新的position-observation.txt>
cmake -S . -B <build> -DEW4_COMBAT_CATALOG=<绝对catalog路径> -DEW4_ARMY_LOOKUPS=<绝对lookup路径> -DEW4_REFERENCE_COMBAT_INPUTS=<绝对query路径> -DEW4_POSITION_WORLD=<绝对europe.bin路径> -DEW4_POSITION_SAVE=<绝对after-ai-turn.sav路径> -DEW4_POSITION_OBSERVATION=<绝对position-observation路径>
cmake --build <build> --config Release
ctest --test-dir <build> -C Release --output-on-failure
# 独立执行：combat-position-test <catalog> <world> <save> <observation>
```

下一步补齐行动状态与进攻资格，接入扣兵/死亡/占领和回合恢复，并继续HQ/事件/AI取证。唯一工作账本仍为Issues [#1](https://github.com/xxu29958-jpg/ew4-rebuild/issues/1)、[#3](https://github.com/xxu29958-jpg/ew4-rebuild/issues/3)、[#6](https://github.com/xxu29958-jpg/ew4-rebuild/issues/6)。
