# 独立战斗内容加载与国家身份修正

冻结XML中的已分类战斗定义现在导入自研格式，由C++ `ew4_content`读取，再交给既有伤害输入解析器。运行时不需要Python、原厂SO或DEX。Python标准库仅用于构建前转换；原始XML、生成数据、原版查询和完整反汇编保存在本地work，不进入Git。

这是战斗内容加载能力，不是完整游戏内容系统。战斗局面初始化与兵力换算已接入，见 [POSITION-LOADING.md](POSITION-LOADING.md)；经济/事件/总部成长、行动提交、AI和界面仍需接通。M0继续，M1尚未达到。

## 国家身份错误及修复

此前查询器把`country+0`写成ID，导致五个国家压成三个条目。ARM64加载函数`0x592b8`在`0x59318/0x5932c`将国家记录+16复制到对象+0；名称从记录+24/+40复制到对象+0x30/+0x40。记录+12控制AI标志+0x54，记录+60复制到防御参数+0x28。邻格消费者比较的是两国对象+0值，国家资源和防御参数则属于各自对象。

在同一原版进程、暂停的回合3局面重新按**对象身份**分配查询序号，读取有界NUL终止名称，得到五个独立国家：

| 名称 | 关系分组（对象+0／记录+16） | AI标志 | 本局额外防御 |
| --- | --- | --- | --- |
| fra | 1 | 0 | 0 |
| gbr | 2 | 1 | 0 |
| spa | 2 | 1 | 0 |
| pie | 2 | 1 | 0 |
| che | 4 | 1 | 0 |

名称、分组、控制字段和防御与冻结回合3存档逐项对应；441格归属按名称转换后也全部一致。查询序号仅标识本次对象，不能当成存档国家数组下标。这里确认的是邻格效果使用的关系分组，不据此宣称完整外交或敌友判断已还原。

`CombatCountrySnapshot`分别保存关系分组、AI和防御；`countries`按独立国家身份索引。邻格加成比较双方关系分组；减免始终读取目标格所属国家。新增非零合成例证：两个不同国家共用分组时共享邻格装备加成，但其中一国的0.2防御不会传给另一国。原版当前所有邻格加成及额外防御仍为0，非零跨国效果的证据级别是静态消费者加合成回归。

旧查询夹具v1不足以还原国家身份，当前验证器明确拒绝，要求重新取证；旧文件和历史receipt保持不变。本轮首次名称读取错误地按固定16字节解码，夹带NUL后的填充，已保留失败脚本/记录并排除。改为在16字节界内找NUL、只解码有效ASCII后才用于成功证据。这是观察器问题，不是游戏异常。

## 定义消费者与原版查询

以下地址除注明外均为冻结x86_64 SO：

- `0x662d0`将22种兵种名称映射到类型0–21；`0x6fe60`读取国家、ref、army字段，并以`type*3+grade`存储。类别依次为infantry/cavalry/artillery/warship/fort；武器依次为gun/guns/mgun/cannon/rocket/cold，编号0–5。不能按XML行号把不同等级当不同类型。
- `0x6f150`按国家名称查定义集，未找到时在`0x6f203`使用`others`，再按类型/等级读取。XML有9个实体集、24个别名；pie不在两者中，实际走others。合法类型/等级的槽位为空时返回空，不能私自降级或换兵种。
- 在专用AVD逐一调用只读查询，覆盖33个XML名称加pie、22类型、3等级：共2244次，其中1394有定义、850为空。C++从XML导入的结果逐字段匹配全部有效定义和空槽，含11个已分类整数；原版定义+0x1c未分类，没有把观察到的0包装为业务字段。
- `0x6b5c0`读取全部10个地形ID的类型；独立导入的10项映射全部匹配。地形减免、建筑avoid、工事减免继续通过区域查询核对。
- ARM64将领初始化`0x55c6c`复制基础能力、军衔/爵位及物品，并统计非负技能槽数量。后续消费者使用该长度的前缀；实现保留顺序，不重排技能。当前10名场景将领的能力、两物品和活动数量，与从XML独立初始化的结果一致。总部将领的成长、共享对象及升级路径不在此初始化器的资格范围。

查询属于主动调用已静态检查的getter，不是自然操作轨迹。查询前后内部RNG均为`db0ef178ba9ed30c`；原版源槽5和结果槽6哈希保持，所有附加会话已退出。

## 自研数据与真实消费者

`tools/compile_combat_catalog.py`当前导出`EW4-COMBAT-CATALOG 4`；`src/content/combat_catalog.*`以C++20读取。覆盖369条兵种、588名将领、228件物品、7种地形类型、10个地形ID及59个variant的n、5种建筑的20个等级及3种工事。v4在v3建筑supply基础上加入三资源收益和12项首都税，并将兵种粮耗移到唯一ArmyDefinition；国家回合直接消费这些定义。详见[COUNTRY-TURN.md](COUNTRY-TURN.md)。旧v3需从保留XML重新导出，原文件保留。只导入已分类字段；数量代表加载覆盖，不代表全部功能语义验收。

别名共享同一份不可变兵种定义。缺失国家按已证实规则回退others；缺失等级返回空；越界类型/等级、重复ID、别名断链、将领引用缺失物品、截断及尾随数据明确失败。格式中军衔、爵位、训练和地形移动费用已保存，尚未接入完整成长/移动消费者。

集成验证读取完整目录，以每支观察部队的国家兵种集、类型、等级重新选择定义，再计算有效攻击、抽样数、装备/邻格项和减免。此路径不拿原版捕获的定义值当实现数据：定义来自XML导入，预期来自独立原版getter。34支部队、4410个float减免、459组邻格、324对距离均一致。

## 验证及复现

内容加载首轮（catalog v1）Windows完整12项CTest通过；该段及content-validation.json为历史资格，后续14项及catalog v2历史资格见POSITION-LOADING。Android x86_64模拟器通过完整目录、2244次查找、10地形映射及加载内容后的全查询对照；手机ARM64通过内嵌内容解析/错误输入、五组既有伤害和国家关系反例。手机仅运行独立测试ELF，没有读取玩家数据或放入原版资源。两个ABI测试只依赖libc/libm/libdl。

重复导出得到字节相同目录；将法国机枪weapon由2故意改成5，原版对照在`fra/5/0`报错并退出1。没有放宽断言或跳过失败。精确源文件、二进制、输入与日志哈希见`evidence/baseline/content-validation.json`。

```powershell
python tools/compile_combat_catalog.py <冻结assets> <新的combat-catalog.txt>
python tools/compile_army_lookup_fixture.py <catalog-terrain-query.jsonl> <新的army-lookups.txt>
python tools/compile_combat_fixture.py <冻结assets> <catalog-terrain-query.jsonl> <新的combat-query.txt>
cmake -S . -B <build> -DEW4_COMBAT_CATALOG=<绝对catalog路径> -DEW4_ARMY_LOOKUPS=<绝对lookup路径> -DEW4_REFERENCE_COMBAT_INPUTS=<绝对query路径>
cmake --build <build> --config Release
ctest --test-dir <build> -C Release --output-on-failure
# 单独执行：combat-catalog-test <catalog> <lookups>
# 集成执行：combat-inputs-test <query> <catalog>
```

本地查询源为`../../work/ew4-tools/catalog_terrain_query.py/.js`，输入冻结于`../../work/ew4-runtime/instrumented-04/`。脚本绑定已取证的进程生命周期及对象，重启后不得直接复用地址。后续已完成战斗/移动初始化子集与读档对照，见POSITION-LOADING；下一步补齐权威局面行动状态并接通实际行动。唯一账本继续为[Issue #3](https://github.com/xxu29958-jpg/ew4-rebuild/issues/3)及[Issue #1](https://github.com/xxu29958-jpg/ew4-rebuild/issues/1)。


后续目录v5增加`DIALOGUES`（ID/commander/textid/left），保留v4全部字段。原版运行目录336条定义逐项核对通过，left缺省0亦核对；消费者为回合事件的对白暂停点。对白文本/画像尚未接UI，此目录不代表完整素材展示。旧v4不能作为现行运行时输入，保留旧文件后从冻结XML另导出v5。证据及命令见[BATTLE-TURN.md](BATTLE-TURN.md)。


当前目录已升v6，新增卡牌和建筑招募表，旧目录必须从保留XML重新生成；47张卡牌与20组建筑等级招募数据已与实际初始化原进程逐字段核对。新增规则消费者、格式入口和验证限制见 [PRODUCTION-INPUTS.md](PRODUCTION-INPUTS.md)，下述/此前各版本记录保留其历史资格范围。


现行目录v7新增五种建筑的明确最高等级，原进程查询与XML maxlevel一致；城市数据行数7、升级上限6。兵种集/别名现归属CombatDefinitions，原CombatCatalog.find_army委托同一查询；局面加载与新招募共享定义。将领training已有内容值现在进入运行时训练消费者。命令与证据见 [CARD-PURCHASES.md](CARD-PURCHASES.md)，旧目录仍须从冻结XML重新导出。
