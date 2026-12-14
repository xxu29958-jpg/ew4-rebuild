# 运行与复核

在研究仓库的 PowerShell 中完成项目既有磁盘预检。首次初始化使用 `GAME_BUILD_SCRATCH` 的同级目录 `GeminiResearch`，必须位于 E 盘且远离项目。安装过程在项目本地写入被 Git 忽略的 `research-root.local`，供下次直接定位。运行要求 Windows x64、Python 3.11+、Node 24+。计算工具由 npm ci 从锁定版本安装，禁用安装脚本，核对全部运行库的摘要。用户电脑上的编辑器、默认模型和系统代理保持原状。

```powershell
$skill = (Resolve-Path .agents/skills/gemini-research).Path
$run = Join-Path $skill 'scripts/research.py'
python -B -I -S -X utf8 "$skill/scripts/bootstrap.py"
python -B -I -S -X utf8 $run doctor
$lab = (Get-Content "$skill/research-root.local" -Encoding utf8 -Raw).Trim()
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
```

默认固定 Gemini 4 Neon Extra High。启动时检查可用性并核对实际模型，不降档。用户指定其他直接模型时可传 `--model`。下例使用自编数学题，真实 run 会占用配额。一般无需重复执行示例。

```powershell
$job = @('--model','gemini-4-neon-xhigh','--kind','derivation',
         '--task','证明任意三个连续整数之积是六的倍数，给出可独立复核的理由。')
$draft = python -B -I -S -X utf8 $run preview @job | ConvertFrom-Json
if (-not $draft.ok) { throw $draft.error }
$draft.preview | ConvertTo-Json -Depth 12
```

由 Codex 检查实际题目、片段、会话设置及模型。确认只包含可发材料后，使用同一组参数及刚审阅的摘要。无需用户再点批准。

```powershell
$r = python -B -I -S -X utf8 $run run @job --reviewed $draft.request_sha256 --timeout 1800 | ConvertFrom-Json
if (-not $r.ok) { throw $r.error }
$r.answer
$r.usage
```

- `--kind` 可用 derivation、counterexample、design、review。任务可以换为 `--task-file question.txt`。重复 `--context lemma.md --context excerpt.cpp` 提供至多四份单独批准的摘录。文件均为 approved 下的平面文件名，禁用目录、链接与特殊路径。文件名使用字母、数字、下划线或连字符。只传内容与编号。任务至多 4 KiB，每个摘录 12 KiB，总问题含结构至多 24 KiB。任务中的路径、邮箱、高风险名称及疑似凭据会被拒绝。优先用任务文件保护命令历史。
- preview 全程离线。摘要包含模型、角色、指令、任务、片段、结构和会话设置。内容改变需重新检查。run 只在 Google 签名、OAuth、直接模型、工作目录、权限和配置身份核对后经标准输入发送一次。默认超时 1800 秒，可设为 1 至 7200 秒，包含启动检查。用户进程、桌面编辑器和全局配置不参与结束操作。
- 每次为新会话，设置私有临时用户目录与最小环境，允许不含凭据的本机回环代理。模型仅注册 mathlab.compute 供独立 JavaScript 计算与笔记操作。使用 [Google 定制会话](https://antigravity.google/docs/subagents/?app=cli) 的空工具表和 [MCP](https://antigravity.google/docs/mcp/) 显式加载计算器。无须确认，仅限此会话。会话规则拒绝主机文件、命令和网址，关闭额外积分，禁用斜杠命令。[Windows 内置隔离](https://antigravity.google/docs/sandbox/)允许读取用户目录之外的一些文件，因此不依赖这一层保护其他磁盘。已签名 CLI 自身仍需联网和读取既有登录凭据。
- 计算器使用 [QuickJS WebAssembly](https://github.com/justjake/quickjs-emscripten)，无主机桥接。每次执行限 2 秒、16 MiB 虚拟机内存，每个服务进程至多 12 次。笔记名是 JSON 的键。只允许固定的 notebook.json。模型不能指定主机路径、导入模块或调用系统命令。此限制针对研究工具，与游戏节点预算无关。
- 返回一个 JSON。成功答复含 conclusion、basis、checks、limitations，后面三项是字符串数组。校验单轮与字段，拒绝重复键、未知结构与越权工具事件。以 [流式结果](https://antigravity.google/docs/cli/headless/) 的 init.model 记录模型，保留能取得的 token 字段和 CLI、进程、总耗时。计数如实列出，不能把 thinking_tokens 再加一次。账户余量随其他客户端活动变化，不能反推本次金额。
- 本地 `runs/<run>/receipt.json` 存成功或失败回执。CLI 自身可能在该次 profile 中写本机日志与身份信息。结束后尝试清除这份一次性目录，profile_removed 报告结果。严禁分享 profile、整份运行目录、个人配额或原始流。仅在明确授权后分享脱敏摘要。
- 失败返回非零并含 error。按 blocked_content、unsafe_path、review_changed 重新准备材料。auth、quota、unavailable_model、network、timeout 先查看原因。模型、权限、签名、工具或回执不合规即停用该次输出。超时只结束本次进程树。错误时 disclosed 表示是否已发送题面，可能已占用额度。禁止静默换模型、开启积分或自动循环重试。
- 离线回归使用 `python -B -I -S -X utf8 "$skill/scripts/verify_local.py" -v`。不发出模型请求。版本变更时先用独立题目验证权限、协议和用量。
