# Claude 美术交接

2026-11-11 更新：[D013](DECISIONS.md) 和 [隔离合同](ART-ISOLATION-CONTRACT-v1.0.md) 的独立工作包已发布到 [meishu](https://github.com/xxu29958-jpg/meishu)，当前生产入口为 [CLAUDE.md](https://github.com/xxu29958-jpg/meishu/blob/main/CLAUDE.md)。Claude 只读该仓库，按拿破仑时代题材自由设计，交付 PNG、动画、清单和来源声明。自研接口、工具与测试内容均明确声明来源；正式美术由 Claude 生产。

同一预览器/校验器已加载两批不同结构的技术资源，不需要修改代码；Android 同一程序也已读取两批。第二批复用技术图，不是 Claude 成品，两个真实原创批次的验收仍待交付。内部映射、构建命令、实际验证和限制见 [原创资源接入](ORIGINAL-ART-INTEGRATION.md)。Claude 网页新对话连接超时，未提交制作委托，不声明外部任务已启动。

## 历史交接，仅供内部追溯

以下旧交接不再是 Claude 的要求或素材入口。旧包保留在内部，不搬入 meishu，也不要求 Claude 研究或下载它。

Owner 于 2026-11-11 确认：当前美术有大概、可用即可；Claude 负责世界地图、兵模、特效和组件，Codex 负责合并、Android 构建及实际接入。独立 C++ 游戏规则保持。详见 [D012](DECISIONS.md)。

## 在虚拟机取得素材

- [私有素材分支](https://github.com/xxu29958-jpg/ew4-rebuild/tree/art-handoff-20261111/art-reference)
- [下载素材 ZIP](https://github.com/xxu29958-jpg/ew4-rebuild/raw/refs/heads/art-handoff-20261111/art-reference/ew4-art-reference-20261111.zip)
- [文件清单与校验](https://github.com/xxu29958-jpg/ew4-rebuild/blob/art-handoff-20261111/art-reference/manifest.json)

需要已有的仓库读取权限；不必访问 Codex 的本机路径，不必重新提取 APK。登录 GitHub 后可下载 ZIP，也可在已有克隆里执行：

```sh
git fetch origin art-handoff-20261111
git show origin/art-handoff-20261111:art-reference/ew4-art-reference-20261111.zip > ew4-art-reference-20261111.zip
```

请在 Git Bash / Linux shell 执行上述二进制重定向；Windows PowerShell 5 不使用文本重定向导出 ZIP。浏览器下载不受此限制。

## 已经取得的内容

参考来自已安装的 phase60 构建，源码基线 `8fe84388c39d2d15b628e808d058374f9a34a598`。冻结 assets 已提取；本包是已接入的展示数据，并非原始 APK 全部文件。

`visual/` 共 229 个文件：194 PNG、13 JSON、6 PKM、10 WAV、5 MP3、1 字体描述。包括两张世界地图的纹理块及拼接索引、25 组图集、12 组兵种动画数据、877 条动作配置、100 条特效时间线、9 种粒子定义和8套位图字体。计数只说明可复用资源，不代表全游戏验收。

`visual/catalog.json` 保存图集切片、地图索引、动作与窗口布局；`visual/army_*.json` 保存动作的层/关键帧/变换；`visual/bitmap-fonts.txt` 对应字体 PNG。`presentation-manifest.json` 绑定原输入和当前展示输出。`preview/` 提供当前独立游戏截图与便于查看的整图参考；精确构成见 manifest。

已知14个动画叶名称在各自图集中未匹配，另有遗留试玩关的样式0农田；缺口保留在现有 Issue #3 和清单中。无需先补齐这些小部件才能制作替换美术，也不能把这些缺口解释成尚未提取素材。

## 接入位置与最省事的提交方式

| 工作 | 现有数据/代码 | 提交要点 |
| --- | --- | --- |
| 世界地图 | `catalog.maps`、`map1_*.png` / `map2_*.png`；`BattlefieldArt.coast/worldX/worldY` | 可提交完整 PNG；保留像素尺寸、地理对齐与透明区域。欧洲画布4993×3583、美洲3457×4015；规则格网79/55列。地块、城市和邻接关系仍由 C++ 数据决定。 |
| 兵模 | `army_*.png` / `army_*.json`、`catalog.atlases/motions`；`BattlefieldArt.unit/Animation` | 当前是2D图集与层级动画。替换图集优先保留切片名/锚点；另交帧图时注明兵种、方向、ready/attack/reload/finish、帧率和落脚点，由 Codex 适配。3D源文件可附带，须同时交可接入的2D导出。 |
| 特效 | `eff.png`、`catalog.effectTimelines/particles`；`BattleEffects` / `BattlePresentation` | 提交透明图、时间/尺寸/锚点与混合方式；音效沿用现有数据即可。显示随机数不消费规则随机流，命令只由规则内核提交一次。 |
| 组件 | `image_ui`等图集、catalog内窗口布局；`BattleHud`及各`*Menu.java` | 提供正常/按下/禁用态、尺寸与拉伸边界；点击目标、价格/兵力等内容继续读取真实快照。 |

代码都在 `android/java/org/ew4/rebuild/`；素材编译入口是 `tools/presentation_assets.py`，打包入口是 `tools/build_android.py`。当前地图纹理以64像素小块的62像素内区绘制；格坐标为 `x=64*列-(偶数行?32:0)`、`y=54*(行-1)`。改变画布或缩放时请注明转换关系，Codex 负责保持绘制与触控一致。

从最新 `main` 建立 `art/…` 分支，将新资源放到 `artwork/claude/` 并附简短映射说明；修改显示代码时一起提交。参考包分支用于取素材，不需要合并回 main。不要直接编辑构建输出目录，它会在下一次打包时重新生成。可以先提交一组可查看成果，不要求虚拟机安装 NDK、模拟器或逆向工具；HTML/图片预览可作为附件，Android显示接入仍由 Codex 完成。

提交 PR 到 main，或提供分支及提交号。Codex 检查资源与接口、接入构建、实际操作后合并；只验证受影响的显示/操作/状态边界，复用未变玩法证据。最终游戏验收另按现行矩阵执行。
