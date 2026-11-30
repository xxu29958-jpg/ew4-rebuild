# Stage 0 旧实盘复核 · 乌尔姆的步炮换序与威尼斯的预备队改派

**历史数据能复原谁在何时对哪一格动手，也能找回国家当时审过的方案。** 法国 1823 全开在乌尔姆先出步兵，关 OEP 后先出炮兵。奥地利先派 u26 守威尼斯，下一轮同一部队的分配目标换成了恢复补给。两案都缺单位 tick 的合法备选、最终接手规划器，以及能把新情报绑定到具体选择的记录。这三项逐字段发 `null + unknown_reason`（原因未知）。下文的实结易主与守军击杀仍保留。

## 1　输入、样本身份和可复核坐标

- **P** 为 `D:\Codex-EW4\20261110\paired-ai-strength-20261127-161208-537`。**T** 为 `P/trace-runs`。案例表的 run 名、文件名、L 行号合起来就是原始文件坐标，如 `T/fra-1823-full/commands.tsv` L7。TSV/CSV 从表头 L1 起数；step 是引擎步，R 是游戏 round；u 后为 `unit_identity`。快照轮号按开轮读，18 个实玩轮的截止帧为 R19。城名取 `P/inputs/assets/theater/settlements.json` L1 的零基数组项 310（乌尔姆 6797）、38（威尼斯 8314）。两城开局均属奥地利 2。
- **R** 为 `C:\Users\Xy172\Documents\Codex\2026-11-10\4-c-v0-1-owner-2026-2\outputs\ew4-rebuild`。**E** 为 `D:\Codex-EW4\20261110\v34-paper-research`。`P/plan.json` 的 288 个 job 均有对应目录；282 个 18R 统一模式观测和 6 个霸权对局，加 `P/role-swap/` 的 8 个交换对照，共 296 局。192 个核心局按三国、8 个共同种子、8 个 D/J/O 掩码配组。D 为 DBN 信念，J 为联合树，O 为局部 OEP。`off-DJO` 与另设的 `all-switches` 是不同处理。方差的独立种子数为 8。
- `P/inputs/ew4-playthrough.exe` 实读 SHA-256 `5c3411c504ec29d6f1d5c32ba13f06186eaa35fc0b43512fe099b3a414801981`；`P/inputs/assets/world1805-theater.btl` 为 `567d4dd71a561bf2cf1f1d8b9d8f89ffb19cdc21538b1d61f3bf010ba50db3f9`，均与 plan 相符。`P/trace.py` L15–40、49–66 在既有调用处读国家评审与实际身份，1823 三臂的原盘来自 `E/wave21-unseen-eval/`，1841 三盘来自 `P/runs/`。本次重算各 `equivalence.json` 所指双方的开局、命令、易主、国家轮账、战区轮账、终存，6 盘 × 6 文件逐字节摘要一致。追踪重录给同一轨迹增列，不能增加独立种子数。历史完整回放覆盖预定的 75 个主实验局及 8 个换席对照，范围见 `P/analysis/棋力实验.md` L107–113。
- `P/analysis/棋力实验.md` L61–103 记载干预、因子及 trace 口径；`P/analysis/32国全开走向.md` L3、11–13、48–50 给两盘叙事索引；`P/analysis/六局各国决策.csv` 是国家/轮摘要。`P/analysis/配对比较.csv` L194–205 为两个局部消融组；`P/analysis/因子与交互.csv` L4、L7 的 O 主效应与 J×O 交互是持城差。单位选择、结算和改令原因各自回原始表核实。

## 2　乌尔姆 · 首发、击杀与入城是三件事

法国 1823 三臂的 `initial.ew4save` 均为 `982800e25d5f54295c34de9977cba338fde99e351ddbd9a3483d5edf468ff52a`。在全开盘 R1，u5 从 6798 打 6797，u2 炮随后开火；在 `fra-1823-off-O` 的同一 step 4，u5 从 6798 移到 7230，step 10 从 7230 打 7015（`unit-actions.tsv` L3、L9）。原城的首发于是变成 u2。两臂的 u2 都先于 u11 攻城。要看**同一对步炮的相对次序真的翻转**，`fra-1841-full` 的 R1 是 u11→u2，R2 是 u2→u11。跨轮已有状态变化，不能据此给求解器记功。

表中列出法国向 6797 发出的全部攻击，至第一次易主为止，并列实际入城者。每项为“step、身份/兵种、起落格（commands 行 / unit-actions 行）”。入城项为 move，其他为 attack；自动席数值 kind=1/3 分别对应 move/attack，见 `R/src/rules/ai_execution.hpp` L15。末列取同盘 `cities.tsv`。旁国在同一窗口可另有攻击。

|T 下的 run|轮|攻击与入城命令（原行号）|易主行、席位|
|---|---|---|---|
|`fra-1823-full`|R1|4 u5步 6798→6797（4/3）、7 u2炮 6364→6797（7/6）、8 u11步 6796→6797（8/7）|—|
|同盘|R2|549 u5步 6798→6797（214/179）、551 u2炮 6366→6797（216/181）、552 u11步 6796→6797（217/182）、554 u3骑 7011→6797 入城（218/183）|L16，2→0|
|`fra-1823-off-O`|R1|9 u2炮 6364→6797（9/8）、11 u11步 7013→6797（11/10）|—|
|同盘|R2|553 u2炮 6364→6797（216/181）、557 u11步 6796→6797（220/185）|—|
|同盘|R3|1152 u2炮 6364→6797（439/356）、1155 u5步 6798→6797（442/359）、1158 u3骑 6580→6797 入城（444/361）|L24，2→0|
|`fra-1823-off-JO`|R1|9 u2炮 6364→6797（9/8）、11 u11步 7013→6797（11/10）|—|
|同盘|R3|1151 u3骑 6796→6797（439/354）|—|
|同盘|R4|1821 u1炮 6795→6797（681/551）、1823 u3骑 6796→6797 入城（682/552）|L29，2→0|
|`fra-1841-full`|R1|3 u5步 6798→6797（3/2）、6 u11步 6796→6797（6/5）、7 u2炮 6580→6797（7/6）|—|
|同盘|R2|554 u2炮 6580→6797（217/182）、555 u11步 6796→6797（218/183）、557 u3骑 7013→6797（220/185）|—|
|同盘|R3|1158 u5步 7015→6797 入城（438/356）|L22，2→0|
|`aus-1841-full`|R2|484 u11步 6796→6797（183/150）、488 u2炮 6795→6797（185/152）|—|
|同盘|R3|1115 u2炮 6795→6797（417/338）、1117 u5步 6798→6797（418/339）、1121 u11步 6581→6797（420/341）、1125 u3骑 6796→6797（422/343）、1498 u102骑 7014→6797 入城（554/449）|L28，2→14|
|`gbr-1841-full`|R2|531 u11步 6796→6797（201/167）、533 u5步 6798→6797（202/168）、541 u2炮 6795→6797（206/172）|—|
|同盘|R3|1161 u2炮 6795→6797（433/353）、1163 u11步 6796→6797（434/354）、1166 u3骑 7011→6797 入城（435/355）|L25，2→0|

**能绑定到结算的事实。** 乌尔姆开局驻军是奥方 u23，strength 290/290。`merit-ledger.tsv` 以 `kill:0:u23` 记被击杀的实体。法国 1823 全开是 R2 的 u11（L23），关 O 是 R3 的 u5（L48），关 J/O 是 R4 的 u1 炮（L77）；分别与上表同轮、同攻方、同目标且该身份唯一的攻令相合。三盘入城功勋分别见 L24、L49、L78。奥席 1841 的 R3 则是法国 u3 在 step 1125 打掉驻军（功勋 L47），巴伐利亚 u102 到 step 1498 才夺城（L70）。在法国 1823 全开，`unit-lineage.tsv` L3、L4、L6、L12、L24 给 u2、u3、u5、u11、u23 的国家和 army_type；其累计参战数不含逐发 HP。

**存档能证明的 HP 与耐久变化。** 表中为实际存档的乌尔姆/威尼斯 `construction.durability` 和 `construction.level`。两个格在各盘首尾的 `installation` 均为空；槽内默认耐久 100 没有实体含义。单位 HP 读 `CombatUnitSnapshot.strength`。法国 1823 全开，u2 从开局 6362 格 193/193 到终局 6373 格 183/205（当前 HP 净 −10），u11 从 7011 格 169/169 到 6157 格 88/179（净 −81）。守军 u23 的整局去向由击杀行给出；最后一击之前剩多少 HP、每发造成多少伤害、其间建设耐久在哪一手下降，旧表没有逐击前后态。

|T 下的 run|乌尔姆建设耐久，等级|威尼斯建设耐久，等级|
|---|---|---|
|`fra-1823-full`|100→80，3→3|100→41，4→4|
|`fra-1823-off-O`|100→70，3→3|100→92，4→4|
|`fra-1823-off-JO`|100→70，3→3|100→51，4→4|
|`fra-1841-full`|100→90，3→3|100→100，4→5|
|`aus-1841-full`|100→80，3→3|100→64，4→4|
|`gbr-1841-full`|100→83，3→3|100→100，4→4|

法国 1823 全开的 `initial.ew4save` 中 6797/8314 两个格记录的字节区间分别为 [305270,305522)、[375900,375974)；`final.ew4save` 分别为 [320672,320924)、[393780,393854)。按 `R/src/persistence/game_save.cpp` L193–226、303–315、436–477 的 v28 小端布局及 CRC 读回，字段类型见 `R/src/rules/combat_inputs.hpp` L201–245、419–452。附录提供只读解码。§2.2 的 A · $X_t$ 需要逐交战见证，不能拿首尾耐久净差填入某轮。

**单开关对照。** `P/runs/domination-{fra,gbr,aus}-{1841,1842}-{full,ablate-breach-seq,ablate-combined-arms}/` 是可展开的 18 个目录。逐对复哈希 `commands.tsv`、`final.ew4save`，单关破防次序与 full 为 6/6 两件同字节；关 combined-arms 为 6/6 两件均不同。后者同时改变屏护与破防次序。例如 `domination-fra-1841-ablate-breach-seq` 与 `domination-fra-1841-ablate-combined-arms` 的 `cities.tsv` L22 均为 R3 step 1158 法国取乌尔姆，L34 分别为 R4 step 2254、2247 巴伐利亚取威尼斯。普通盘缺少 `unit-actions.tsv`；仅可在已核命令和状态完全相同的 trace 对上回查身份。

|乌尔姆诊断|已能由旧实盘回答的事实|当前须标 `unknown_reason` 的缺口|V3.5 最小探针|
|---|---|---|---|
|当时有哪些合法备选|全开与关 O 两盘法国 R1 `national-decisions.tsv` L2–12 都有 11 个可行 COA；L4 选 candidate 2 `flank_diversion_hold_primary`，所列目标无 6797。关 J/O 盘 L2 是 `ablate_joint_tree` 回退。|国家可行集有记录；u2 当时可打哪些格，u5 是否也有另一个合法射位，国家令是否传到这个玩家战区单位，均缺单位见证。|I 在实际消费处存版本/意图/目标；II 存本席合法命令键、射程/状态约束、候选 digest 及可回查清单。|
|OEP 是否实际接手|关 O 配置可排除受测法国席使用 OEP；全开和关 O 的命令带及首发不同。|单盘该步选手、是否进过 OEP、是否 Routine 跳过或回退未知。`delegated=0` 也不能把顾问自动落子认成人手。|II 保存返回分支与 `planner_owner`、原 anchor、`chosen_lead_tile / lead_unit_id` 及回退原因；III 用实际提交者 ID 检查。|
|哪条新情报促成改令|u5 的另一路径和另一个攻击目标可逐步找到。|缺对当时观察者可知的新接触/信念变化的消费引用，不能把 step 4 的移动命名为新敌情改道，更不能判抗令。|存接触/可见集前后版本、发生时点和实际决策分支；核实例外后才记 `tactical_retarget_on_new_contact`。|
|这一发有何效果|击杀 u23、首次易主、首尾 HP 与建设耐久各有独立依据。|归于 u2 某一发的 HP/工事差、反击损失及本发是否零伤均未知。|III 先封存合法射击或接近射位的语义，IV 以同一 `command_id` 写目标实体前后态、移除和反击。|

## 3　威尼斯 · 权威改派、预测中的敌情和真实行军

**主案 `T/fra-1823-full`，观察奥地利席 2。** `national-decisions.tsv` 未存提交 step。下表通过 `country-turns.tsv` 定位该国当轮行动区间。历史 `P/trace-build/observer.cpp` L268、277 先送边界再递增 step，`R/tools/duel_record.hpp` L670–680 以已走步数封口。实际动作步满足 `first_step < step ≤ next_step`；国家评审的时点精度只到轮/席。兵力分配直接读 chosen 行 `reserves/execution_bindings` 的 ply1。`rounds.tsv` 与 `theater-metrics.tsv` 的下一开轮快照可交叉核对在役目标和分配总数。

|国家评审|可行备选与所选 COA|当轮的预备队分配与下一开轮状态|
|---|---|---|
|R1，行动窗 (67,79]，turns L4|national L25–34，10/10 可行。L28 的 candidate 3 `consolidate_supply_and_rear` 被选，total_score 395；L32 的 candidate 7 为可行，显示分 592。以 chosen 列读选择。|战区 6 `defend@8314`，u26 从 7238 指向威尼斯，ETA 4；另有 s0←u28、s12←u27。R2 开轮 rounds L36 主目标 8314，theater L36 的 `assigned_reserves=3`。|
|R2，行动窗 (605,620]，turns L36|national L276–286，10/11 可行。L276 选 candidate 0 `concentrate_primary_defend_secondary`，分 393；L277 的另案拒因 `unreachable_reserve`，L281 `maintain_prior_commitments` 仍可行。|战区 6 改为 `restore_supply@7018`，分入 u26、u25、u28、u27、u24；u26 起点仍是 7238，ETA 2。u28 从 s0 的分配转到 s6。R3 开轮 rounds L68 目标 7018，theater L68 的 `assigned_reserves=5`。|
|R3，行动窗 (1216,1238]，turns L68|national L549–560，11/12 可行。L550 选 candidate 1 `multi_theater_split_reserves`，分 598；L554 的维持旧令候选拒因 `missing_or_ineligible_reserve`。|s6 `defend@5509` 分 u28、u206，s0 `advance@4862` 分 u207，u26 不在该次名单。R4 开轮 rounds L100 主目标 5509，theater L100 分配数 3。|

同三次评审在 `P/analysis/六局各国决策.csv` L4、36、68；原盘 R4、R5 的奥方 chosen 另见 national L831、L1101。L277 的拒因解释候选 1 本身的可行性，不能推出选中候选 0 的触发情报。

**部队的实际行动。** u28 在 R1 step 74 从 6804 移至 6589（commands L37 / unit-actions L34），R2 step 617 从 6589 移回 6804（L244/L204），R3 step 1224 从 6804 移到 6802，step 1226 从 6802 攻 7018（L469/L380、L470/L381）。最新名单的 s6 目标已经是 5509。u26、u28 的身份分别见 `unit-lineage.tsv` L27、L29。仅凭起落格无法判定旧令的有效期或此次攻击的受令来源。

**预测 ID 所绑定的内容。** `joint-forecasts.tsv` L6 是 R1 奥方 candidate 3 的 ply2，id=5，搜索预期敌 u98 从 8307 沿路指向 8314，ETA 4；L7 是 ply3，id=6，己方 u26 `hold_line` 的终点是 7238。R2 L66–67，id=65/66，重估 u98 的反击与 u26 的原地坚守。`joint-command-results.tsv` L8、L84–85 显示 u26 `wait 7238→7238, applied=1, held_endpoint`。这证实等待符合该 **ply3 预测**，不能拿来证明执行了 **ply1 的威尼斯守令**。这些 wait 行没有 step；也不按国家行动窗猜一个。

R2 意方 u98 在 step 854 移动 8307→8309（commands L327 / unit-actions L264），results L130–131 分别给 id=5、65 各记一次 `followed_route`。它们共用同一个实际动作。R3 奥方预测 id=122 指向另一目标 7887（forecasts L123）；results L300 的 u95 却是实攻 8529→8314，`other_order`（step 1528，commands L577 / unit-actions L466）。R4 step 2242 同一部队再次攻城（L829/L671），R5 step 3038 **意大利王国席 13 的 u95** 移 8529→8314，cities L44、commands L1102、unit-actions L894、merit L123 共同确认易主。系统按预测 ID 发结果，表中 `other_order` 表达相对该预测的路径关系。绑定代码见 `R/tools/joint_execution_record.hpp` L24–39、47–84。

**可排除一条事后解释。** R1 step 278 奥地利失维罗纳 8311（cities L10），早于 R2 奥方行动窗；R2 step 856 失帕多瓦 8529（L21），晚于该窗末端 620。后一场实际易主不可能触发 R2 那次改派。是否先看见威胁、是否使用先前失城信息或分线/补给变化，旧表缺观察者输入与决策分支的绑定。

|并行对照|国家 COA、实际身份与城市流水|
|---|---|
|`T/fra-1841-full`，观察奥方|national L31 的 R1 candidate 6 `joint_missions_6` 给 s6 `advance@6803` 分 u26/u25/u28；R2 L273 攻 6800；R3 L552 改为 s0 `advance@6589` 给 u26/u25/u28。R4 L823 的 candidate 1 `multi_theater_split_reserves` 给 s6 守 5509。forecasts L175 的 id=174 是敌 u98 指向 8314，results L454 却记 u98 在 8526 等待。真正取威尼斯的是巴伐利亚席 14 的 u100，R4 step 2254，7881→8314（cities L34，commands L830 / unit-actions L673）。|
|`T/aus-1841-full`，奥地利为顾问席|R1 national L2–6，5/5 可行，L6 选 candidate 4 `joint_missions_4`，所列 0/5/12/8 四区均无预备队绑定。R2 L255 仍无 ply1 分配；R4 L799 的 candidate 6 为 s0 `advance@5509` 分 u249，R5 L1067 的 candidate 1 分 s0←u249/u206、s5←u295。威尼斯本地 u205 在 R3 step 1207、R4 step 1934 从 8314 攻 8529（commands L451、706 / unit-actions L369、575）。意方 u95 至 R9 step 7290 才从 8529 入 8314（cities L75，commands L2496 / unit-actions L2103）。本地确有防御行动，即使国家当轮名单没有对应调令。|
|普通消融盘|`P/runs/domination-aus-1841-ablate-breach-seq/cities.tsv` L75 与全开相同，意方 R9 step 7290 取威尼斯；`P/runs/domination-aus-1841-ablate-combined-arms/cities.tsv` L58 为意方 R7 step 5052。R7 那一盘没有身份 trace，不能把全开盘的 u95 移植过来。|

|威尼斯诊断|已能由旧实盘回答的事实|当前须标 `unknown_reason` 的缺口|V3.5 最小探针|
|---|---|---|---|
|当时有哪些合法备选|国家两次评审的候选 ID、可行/拒绝、预期反制、chosen、各部队目标与 ETA 可逐行复核。|u26/u28 在各自机会可走、可打、可等待的完整集合，是否有畅通射位、分配是否已经传到该单位，均缺单位见证。|I 保存旧新版本、接收身份、有效窗；II 留所用视野、行动点、合法集合和可验证路径。|
|OEP 是否实际接手|实际移动、等待、攻击及可比的预测路线已有证据。法国席关 O 不会同时关闭奥地利席。|从 reserve assignment、`held_endpoint`、`other_order` 或另一盘的结果都读不出该单位的返回分支与回退原因。|II 在实际返回点记 owner、attempt/skip/return、最终 lead；III 在提交时核对同一身份。|
|哪条新情报促成改令|可证明有效国家计划的目标及名单先后变化，也能排除晚到的易主作为原因。|对 u98 的 ply2 预判不等于发现新敌；缺新接触、己/盟城易手、断供或 SCSA 子线变化被哪个决策实际消费的证据。|保存 `observer + before/after revision + learned_at + delta_id + consumer_branch`，双向回链至旧/新令和实际行动。只有具备时间先后及消费证据才分类触发。|
|造成什么结果|取城者 u95 或 u100、取城时间与城建耐久端点可核。|是否由某次预备队改派“导致”失城、若维持原令会怎样，旧实盘无法回答。|IV 单存战果。即使探针补齐已消费的新情报，未运行的反事实继续标原因未知。|

国家发布与单位消费的源码边界在 `R/src/rules/theater_joint_tree.cpp` L724–746。`R/src/rules/ai_plan.cpp` L427–437、558–563、663–685 的不同入口可先问 OEP、再走接战回退。`R/src/rules/ai_oep_tactics.cpp` L40–43、75–79 有禁用与 Routine 空返回；L378–413 才能从成功返回路径及诊断中取 lead。`R/tools/playthrough.cpp` L405–437 对自动席在 tick 后记命令，对顾问席先记命令再 apply；`P/trace.py` L21–40 亦区分两个入口。单位动作表没有 owner、逐击数值或新情报外键；有权威提交/结算的判断必须回到对应来源。

## 4　Stage 0a 已读出的 A/B/C/D 基线

本次在 Python 内存中执行附录的 v2 历史读取子集，直接读原始目录。所有 192 个核心局的初终存摘要、配置与各自收据相符；每个国家–种子配组的 8 臂初存一致。统计以 R1 开局至 R19 开轮为 18R 窗口。每一掩码 24 局，分位数按 `(n−1)p` 线性插值；B 按席各取 8 个种子。下列 C 数字只代表快照。正式 v2 的多入口与截断回归另按规格签收。

|核心掩码|A 焦点夺入不同格数 p10/50/90|A 与同初态 full 的夺入格 Jaccard 距离 p10/50/90|B R2 方略熵 FRA / GBR / AUS（bit）|C R2 分配数 p10/50/90|D R18 期末城数配对差，本臂减 full，p10/50/90|
|---|---|---|---|---|---|
|`full`|3 / 5.5 / 9.4|参照|2 / 1.5 / 1.406|0 / 2 / 3|参照|
|`off-D`|3 / 6 / 10.7|0.479 / 0.646 / 0.823|2 / 1.5 / 1.406|0 / 2 / 2|−3.7 / 0.5 / 7|
|`off-J`|2 / 3.5 / 8|0.375 / 0.667 / 0.8|2 / 1.5 / 1.406|0 / 0 / 0|−8.7 / −1.5 / 5|
|`off-O`|2 / 5 / 6.7|0.625 / 0.8 / 1|2 / 1.5 / 1.406|0 / 2 / 3|−5.4 / −0.5 / 5.7|
|`off-DJ`|2 / 3.5 / 8|0.375 / 0.667 / 0.8|2 / 1.5 / 1.406|0 / 0 / 0|−8.7 / −1.5 / 5|
|`off-DO`|3 / 4 / 7.7|0.461 / 0.784 / 0.912|2 / 1.5 / 1.406|0 / 2 / 2|−4 / −1.5 / 4.7|
|`off-JO`|1 / 3 / 6.7|0.53 / 0.838 / 1|2 / 1.5 / 1.406|0 / 0 / 0|−7.7 / −2.5 / 3.4|
|`off-DJO`|1 / 3 / 6.7|0.53 / 0.838 / 1|2 / 1.5 / 1.406|0 / 0 / 0|−7.7 / −2.5 / 2.7|

A 对每个焦点席以 `new_seat` 取集合，同城重取只占一格；中立或他方转入均纳入此路径口径。逐轮核对两个方向事件数与下一开轮 `city_gains/city_losses` 及持城净变，得到焦点子域封口。B 的方略来自同一席在险状态及对应 R2 `theater-metrics.tsv/doctrine`。C 的 `assigned_reserves` 为该时点已分配数量；无需 unit 账即可测此项。D 只用同初态焦点截止帧；full 的自比未作为一对。B 在此开轮八个掩码相同，不能外推其余轮次方略不变。

|单独回填的 T 盘|A 夺入不同格数|B 焦点 R2 方略|C 焦点 R2 分配数|D 截止持城|唯一匹配命令的 unit-actions 行|
|---|---:|---|---:|---:|---:|
|`aus-1841-full`|6|continental_push|0|10|5765|
|`fra-1823-full`|8|continental_push|2|25|5957|
|`fra-1823-off-JO`|5|continental_push|0|23|6092|
|`fra-1823-off-O`|7|continental_push|2|32|5882|
|`fra-1841-full`|6|coalition_support|2|29|5929|
|`gbr-1841-full`|7|defensive_depth|3|35|5792|

在法国 1823 全开的 `rounds.tsv / theater-metrics.tsv / cities.tsv` 上，另做了内存中的前缀、缺表与中间行子集交叉裁切。441 组输入、4 格各验一次，679 格保留完整盘原值，1,085 格得到 `null + missing_witness_reason`；完整盘预先确定的焦点行集合给独立预期。此处实际执行的是历史目录读法，多入口验收仍在 §5。

身份追踪的 35,417 个动作行均以 `(step,round,seat,kind,source,target)` 在本盘命令带唯一匹配。这是已记录动作的覆盖数；等待、未发起的单位机会和未选备选的总量不能由此还原。逐盘扫描全部 TSV 表头，三项诊断在 192+6 个目录均无单位层权威列。六个追踪盘额外给国家 COA 及其可行性。对每个候选先验、未观测反事实或单位意图，不以跨局平均补齐。

|历史输出格|可核样本与输出|原因|
|---|---|---|
|单位 `legal_candidates / planner_owner / trigger_intel_delta`|每项 198 个 run 域均显式 `null + unknown_reason`|单位合法集、实际选手、触发消费引用分别缺失。关 O 可证功能禁用，仍不能给该步猜一个最终选手。|
|C · `directive_execution_compliance_rate`|198 个 run 的严格主率为 null；机会数未知|缺 I→单位机会和原令/可行动作/例外绑定，`missing_witness_reason`。命令顺序及已实证的转移继续发布。|
|C · `breach_effect_given_executed_fire`，A · `breach_capture_xcorr`|严格射击战果率与各滞后格为 null|前者缺 F 的封闭集合和逐发前后态；后者缺走廊逐交战/实结破口封口。已知单一击杀或易主仍可显示。|
|威尼斯 `tactical_retarget_on_new_contact`|两案事件归因数 null，显示“原因未知”|历史可排除晚到的事件；仍无法判哪条新敌情触发合法转火/改道。|

## 5　定点复演的交接与验收

本收据完成 0a 的单路旧盘读回和双案对账。下一步的正式 v2 读取器须从 native、single、batch、冻结导出复核以及 cohort_manifest 重现同一批可测值、分母和缺失原因。对每个必需账本测前缀、子集、缺表及独立可选账；依据 [规格 §2.1、§3.4](./EW4-V35-Operator-Ablation-Observatory-Spec.md) 的同一见证表验收。

0b 在 C++ 接入只读探针之后进行，预算为 2–6 次单局、目标墙钟 <10 分钟。优先覆盖 `fra-1823-full` R1 乌尔姆及 R1–R3 奥地利改派、`fra-1841-full` R1–R2 乌尔姆、`aus-1841-full` 威尼斯国家/顾问两条入口。由同一 `initial.ew4save` 和已核命令带恢复到所引动作前，在实际规划入口形成候选并选择，再以同截止步的无探针对照核对 `commands.tsv`、`final.ew4save` 全字节与 BattleRandom/PlatformRandom/StrategyRandom 三流。原盘仅有首尾存档；中间检查点需由同一前缀复原。法国顾问段的纯命令回放直接 apply，不能证明谁出手选择。中间存档若不含顾问的独立 RNG、`advisor_order`、`ignored`，须从初存重走真实顾问前缀；两条入口及状态见 `R/tools/playthrough.cpp` L364–366、621–648。记录必须能复指选手返回点、合法候选和实际消费的输入，已核无触发与未观测分开；真反事实继续标原因未知。该定点复演与正式多路测试均未在本次运行。96 局试点等待 0a+0b 签收，2,160 局主矩阵等待试点签收。

## 附录　只读复算

以下两段均可用 Python 3 从标准输入运行。第一段给出第 4 节分布、六个 trace 的四项读数和三项因果字段未知的 run 域计数。它只处理这批已绑定的历史格式。遇到声称要测的新格式会停止以便核对列合同。生产读取器的错误处理、其他指标和多入口封口契约见主规格。

<details>
<summary>历史目录读取与分布计算</summary>

```python
from pathlib import Path
import csv, hashlib, io, json, math
from collections import Counter
C = Path(r'D:\Codex-EW4\20261110\paired-ai-strength-20261127-161208-537')
def read(p):
    data = p.read_bytes().decode('utf-8-sig')
    lines = data.splitlines(keepends=True)
    if lines and not lines[-1].endswith(('\n','\r')):
        lines.pop()  # 这组 TSV 的 writer 不跨行引用字段
    return list(csv.DictReader(io.StringIO(''.join(lines)), delimiter='\t'))
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
def jread(p):
    return json.loads(p.read_text(encoding='utf-8-sig'))
def index(rows, seat):
    return {int(v['round']): v for v in rows if int(v['seat']) == seat}
def at(rows, seat, r):
    m = [v for v in rows if int(v['seat']) == seat and int(v['round']) == r]
    return m[0] if len(m) == 1 else None
def path_closed(t, s):
    rr = index(t['rounds'], s)
    if any(at(t['rounds'], s, r) is None for r in range(1,20)):
        return False
    gain = Counter(int(x['round']) for x in t['cities'] if x['new_seat'] == str(s))
    loss = Counter(int(x['round']) for x in t['cities'] if x['previous_seat'] == str(s))
    return all((gain[r], loss[r]) == (int(rr[r+1]['city_gains']), int(rr[r+1]['city_losses']))
               and gain[r]-loss[r] == int(rr[r+1]['cities'])-int(rr[r]['cities'])
               for r in range(1,19))
def doctrine_closed(t, s):
    r, m = at(t['rounds'], s, 2), at(t['theater-metrics'], s, 2)
    return r is not None and r['defeated'] == '0' and m is not None and bool(m['doctrine'])
def reserves_closed(t, s):
    m = at(t['theater-metrics'], s, 2)
    return m is not None and int(m['assigned_reserves']) >= 0
MEASURES = {
    'city_path': (('rounds','cities'), path_closed,
          lambda t,s: {int(x['tile']) for x in t['cities'] if x['new_seat'] == str(s)}),
    'doctrine_entropy': (('rounds','theater-metrics'), doctrine_closed, lambda t,s: at(t['theater-metrics'],s,2)['doctrine']),
    'assigned_reserves': (('theater-metrics',), reserves_closed, lambda t,s: int(at(t['theater-metrics'],s,2)['assigned_reserves'])),
    'final_cities': (('rounds',), lambda t,s: at(t['rounds'],s,19) is not None, lambda t,s: int(at(t['rounds'],s,19)['cities'])),
}
def cell(metric, tables, seat):
    ledgers, closed, value = MEASURES[metric]
    if any(k not in tables for k in ledgers) or not closed(tables, seat):
        return None, 'missing_witness_reason'
    return value(tables, seat), None
def record(d):
    e, = read(d/'experiment.tsv')
    tables = {k:read(d/(k+'.tsv')) for k in ('rounds','theater-metrics','cities') if (d/(k+'.tsv')).is_file()}
    return {k:cell(k,tables,int(e['seat'])) for k in MEASURES}
def q3(v):
    v=sorted(v)
    def q(p):
        a=(len(v)-1)*p; i=math.floor(a)
        return v[i]+(a-i)*(v[math.ceil(a)]-v[i])
    return [round(q(p),3) for p in (.1,.5,.9)]
def entropy(v):
    return round(-sum((n/len(v))*math.log2(n/len(v)) for n in Counter(v).values()),3) or 0
plan=jread(C/'plan.json')
masks=('full','off-D','off-J','off-O','off-DJ','off-DO','off-JO','off-DJO')
countries=('fra','gbr','aus')
cohort={}; starts={}; seen=set(); selected=[]
for j in plan['jobs']:
    d=C/'runs'/j['id']; assert d.is_dir() and j['id'] not in seen; seen.add(j['id'])
    if j['mode']!='domination' or j['config'] not in masks: continue
    e,=read(d/'experiment.tsv'); rc=jread(C/'receipts'/(j['id']+'.json'))
    key=j['seat'],j['seed']; h=digest(d/'initial.ew4save')
    assert rc['ok'] and rc['job']==j and h==rc['initial_sha256'] and digest(d/'final.ew4save')==rc['final_sha256']
    assert starts.setdefault(key,h)==h and e['seed']==str(key[1]) and int(e['seat'])==plan['countries'][key[0]]
    assert e['observation_rounds']=='18' and e['domination']=='1' and rc['game']['round']==19
    assert e['tuning']==rc['tuning']==(';'.join('seat-'+v+'='+e['seat'] for v in plan['configs'][j['config']]) or 'standard')
    cohort[key+(j['config'],)]=record(d); selected.append(d)
assert len(seen)==288 and len(starts)==24 and len(cohort)==192
for m in masks:
    a=[]; distances=[]; b={s:[] for s in countries}; c=[]; delta=[]
    for s in countries:
        for seed in plan['seeds']:
            z=cohort[s,seed,m]; ref=cohort[s,seed,'full']
            assert all(v[1] is None for v in z.values())
            x,y=z['city_path'][0],ref['city_path'][0]; a.append(len(x))
            distances.append(1-len(x&y)/len(x|y) if x|y else 0)
            b[s].append(z['doctrine_entropy'][0]);c.append(z['assigned_reserves'][0]);delta.append(z['final_cities'][0]-ref['final_cities'][0])
    print(m,q3(a),None if m=='full' else q3(distances),[entropy(b[s]) for s in countries],
          q3(c),None if m=='full' else q3(delta))
for d in sorted((C/'trace-runs').iterdir()):
    eq=jread(d/'equivalence.json'); original=Path(eq['original'])
    for name in ('initial.ew4save','commands.tsv','cities.tsv','rounds.tsv','theater-metrics.tsv','final.ew4save'):
        assert eq['checks'][name] and digest(d/name)==digest(original/name)
    v=record(d);assert all(err is None for _,err in v.values())
    print(d.name,len(v['city_path'][0]),v['doctrine_entropy'][0],v['assigned_reserves'][0],v['final_cities'][0]); selected.append(d)
# 旧格式的命令没有单位决策快照。先检查原始表头，再发布每项因果未知的域数。
causal = {'legal_candidates':'legal_action_count','planner_owner':'planner_owner',
          'trigger_intel_delta':'trigger_intel_delta'}
unknown = Counter()
for d in selected:
    fields = set()
    for p in d.glob('*.tsv'):
        with p.open(encoding='utf-8-sig') as f:
            fields.update(f.readline().strip().split('\t'))
    for name, column in causal.items():
        assert column not in fields  # 有新格式时应改用相应探针解码
        unknown[name,'unknown_reason'] += 1
print(sorted(unknown.items()))

# 只在内存中裁切同一组原始行，不触碰归档。
from itertools import product
d = C/'trace-runs'/'fra-1823-full'
original = {k:read(d/(k+'.tsv')) for k in ('rounds','theater-metrics','cities')}
def variants(rows, focus, steps):
    choices = [rows, None, []]
    for p in steps:
        choices.extend((rows[:p], rows[:p+1]))
    for test in (focus, lambda r:not focus(r)):
        idx = next(i for i,r in enumerate(rows) if test(r))
        choices.append(rows[:idx]+rows[idx+1:])
    return choices
seat0 = lambda x:x['seat']=='0'
def rd_pos(name, r):
    return next(i for i,x in enumerate(original[name]) if seat0(x) and int(x['round'])==r)
focal_city = lambda x:'0' in (x['new_seat'],x['previous_seat'])
last_city = max(i for i,x in enumerate(original['cities']) if focal_city(x))
variants_r = variants(original['rounds'], seat0, [rd_pos('rounds',2),rd_pos('rounds',19)])
variants_t = variants(original['theater-metrics'],seat0,[rd_pos('theater-metrics',2)])
variants_c = variants(original['cities'],focal_city,[last_city])
gold = {k:cell(k,original,0)[0] for k in MEASURES}
def focal_rows(rows):
    return {x['round'] for x in (rows or []) if seat0(x)}
def focal_events(rows):
    return [x for x in (rows or []) if focal_city(x)]
checks = Counter()
for rr, tt, cc in product(variants_r,variants_t,variants_c):
    tables = {k:v for k,v in zip(original,(rr,tt,cc)) if v is not None}
    # 独立预期来自完整盘事先确定的目标行集合与身份，不调用待验谓词。
    roster, theater = focal_rows(rr), focal_rows(tt)
    expected = {'city_path':roster==focal_rows(original['rounds']) and cc is not None and focal_events(cc)==focal_events(original['cities']),
                'doctrine_entropy':'2' in roster and '2' in theater,
                'assigned_reserves':'2' in theater, 'final_cities':'19' in roster}
    for k, closed in expected.items():
        assert cell(k,tables,0) == ((gold[k],None) if closed else (None,'missing_witness_reason'))
        checks['closed' if closed else 'missing'] += 1
print('cross-ledger',len(variants_r)*len(variants_t)*len(variants_c),dict(checks))
```

</details>

<details>
<summary>校验存档 CRC 并逐格解码 HP / 耐久</summary>

```python
from pathlib import Path
import struct
import zlib

def tile_records(path, wanted_tiles):
    data = path.read_bytes()
    offset = 8

    def read_field(layout):
        nonlocal offset
        codec = struct.Struct('<' + layout)
        values = codec.unpack_from(data, offset)
        offset += codec.size
        return values[0] if len(values) == 1 else values

    def present():
        value = read_field('B')
        assert value in (0, 1)
        return bool(value)

    def read_string():
        nonlocal offset
        size = read_field('I')
        assert size <= 4096
        value = data[offset:offset + size]
        offset += size
        return value

    assert data[:8] == b'EW4CPPS\0'
    assert zlib.crc32(data[:-4]) == struct.unpack_from('<I', data, len(data)-4)[0]
    version, generation = read_field('IQ')
    assert version == 28 and generation > 0
    read_string()  # content_id
    width, height, tile_count = read_field('iiI')
    assert width * height == tile_count
    selected = {}
    identities = set()
    tracked = {2, 5, 11, 23, 26, 28, 95}

    for tile in range(tile_count):
        start = offset
        present()                    # active
        read_field('ii')             # terrain_id, vegetation
        country = read_field('i') if present() else None
        city = read_field('iiiBiiii') if present() else None
        installation = read_field('i') if present() else None
        unit = None
        if present():
            definition, hp, maximum, morale, veteran, cooldown = read_field('Qiiiii')
            if present():            # CommanderSnapshot 和可选 traits
                read_field('13iB3i')
                if present():
                    read_field('4b')
                    read_string()
            read_field('iB5i2B5i2B')  # movement 至 attack_available_cached
            identity = read_field('Q')
            read_field('2B5i2H')     # v28 退役标志、装备/补给、参战/夺城数
            assert identity > 0 and identity not in identities and 0 < hp <= maximum
            identities.add(identity)
            unit = (identity, hp, maximum)
        read_field('2i5B2iB')        # movement_cost 至 industry_disrupted
        if present():
            read_field('i')          # guest_country
        durability, scars = read_field('iB')
        if tile in wanted_tiles or (unit and unit[0] in tracked):
            selected[tile] = (start, offset, country, city, installation, durability, unit)
    return selected
root = Path(r'D:\Codex-EW4\20261110\paired-ai-strength-20261127-161208-537\trace-runs')
for run in sorted(root.iterdir()):
    for filename in ('initial.ew4save','final.ew4save'):
        rows = tile_records(run / filename, {6797,8314})
        print(run.name, filename, rows)
```

返回的格记录按“字节起点、终点（不含）、领土席、建设元组、独立设施、设施槽耐久、单位元组”排列。建设元组的第 2/8 项分别为 level/durability；单位元组为 identity/strength/maximum_strength。相同 tile 上换人后，HP 只按同一单位身份作差。

</details>
