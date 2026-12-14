# 核心数学题的双方案流程

Codex 和 Gemini 都是提案方。外部回复、同意率和模型档位都不能决定采纳。Codex 保管独立验证环境。只向 Gemini 提供可公开的数学题面与明确授权的最少片段。临时运行目录、隐藏测试、脚本、随机种子、校验答案及验收记录均不进入 approved。

1. 先按独立局面、任务或种子分组划分训练、探索与最终留出。冻结问题、计费单位、总预算、抽样、规则、评价指标、平局与失败口径。Codex 独立完成可检验的方案，记录假设、算法、适用范围和可能的反例。不要在 Gemini 的首轮题面里泄露任一方的结论。
2. `pair.py` 只在本地归档。取[调用方法](usage.md)中的 `$lab`、`$draft`、`$r`。在首次发送之前，存储本地题面预览、Codex 原稿与独立留出清单的承诺。下面案例名、预算与文件名仅为示例。保持 `$private` 在 approved、runs 以外。

```powershell
$pair = Join-Path $skill 'scripts/pair.py'
$id = 'one-comparison'
$private = Join-Path $lab 'private-work'
$utf8 = [Text.UTF8Encoding]::new($false)
[IO.File]::WriteAllText("$private/problem.json",($draft | ConvertTo-Json -Depth 20),$utf8)
python -I -B -S $pair independent --case $id --budget 96 --preview "$private/problem.json" --codex "$private/codex.md" --holdout "$private/split.txt"
```

3. 用新的独立会话完成盲解。保留失败记录。最高档失败时不自动降档。若用户另行指定直接模型，应明确记录原因、重新预览，`received` 可用 `--preview` 绑定同题面的新请求。原稿和原始回执都保留，后续意见不覆盖原件。归档程序按次序记录前一项摘要，禁止覆盖同名文件。它是本地审计记录，不能替代受信任的时间戳或权限隔离。

```powershell
python -I -B -S $pair received --case $id --run $r.run
```

4. 两份原稿都已固定后，Codex 先检验 Gemini 的推导，记录独立反例。把 Codex 方案可分享的数学部分单独提取到 approved，另起 review 调用请 Gemini 寻找反例。不要发送私有裁决依据。将新预览保存为 cross.json，令 `$cross` 为这次成功返回的回执。核对反例逐项成立的条件，记录修正，任何融合版都按新方案重新验证。

```powershell
python -I -B -S $pair reviewed --case $id --preview "$private/cross.json" --run $cross.run --codex "$private/codex-review.md"
```

5. 在统一实际预算下对照原方案、候选及必要的消融。只能用完整有效样本裁决，失败尝试真实计费，不能偷偷给某一方追加试算。用未向提案方泄露的局面和独立实现校验。再用真实对局复核规则正确性、双方行动、经济补给和后续影响。记录不等价、缺测和失败，严禁拿合成结果替代真实效果。已有且等价的证据直接复用。

```powershell
$seal = python -I -B -S $pair judged --case $id --holdout "$private/split.txt" --evaluation "$private/evaluation.md" --games "$private/games.md" --decision insufficient | ConvertFrom-Json
if (-not $seal.ok) { throw $seal.error }
python -I -B -S $pair verify --case $id --holdout "$private/split.txt" --expected $seal.sha256
```

将 judged 返回的摘要单独保存在案例目录之外。verify 只读复核四个阶段、两份实调原始回执、留出承诺和该摘要。它不能证明裁决内容本身正确，也不能代替对两个提案的计算和实战验证。

`--decision` 可为 neither、codex、gemini、combine 或 insufficient。两方都可被否决。证据不足时明确记作 insufficient。脚本检查材料与承诺，不代替 Codex 的数学判断和实证审查。它既不授权发布，也不修改项目行为。新证据单独存档，保留旧结论的适用范围。
