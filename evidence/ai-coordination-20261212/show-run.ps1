# Windows PowerShell 5.1 or later. Read the supervisor's sidecar once, without polling.
param([string]$Receipt = (Join-Path $PSScriptRoot 'running.json'))
$ErrorActionPreference = 'Stop'

function Read-RunFile([string]$Path) {
    # A reader must never prevent the supervisor from opening its next append.
    $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $stream = [IO.File]::Open($Path, 'Open', 'Read', $share)
    try {
        $reader = [IO.StreamReader]::new($stream)
        try { $reader.ReadToEnd() } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}
function Get-RunTime($Value) {
    if ($Value -is [datetime]) { return $Value.ToLocalTime() }
    return [DateTimeOffset]::Parse($Value).LocalDateTime
}

$run = Read-RunFile $Receipt | ConvertFrom-Json
$timeline = Read-RunFile (Join-Path $run.output 'timeline.jsonl')
# Only newline-terminated records belong to this snapshot.
$lines = $timeline.Substring(0, $timeline.LastIndexOf("`n") + 1).TrimEnd() -split "\r?\n"
$begin = $lines[0] | ConvertFrom-Json
if ($begin.event -ne 'begin' -or $begin.release -ne 'final' -or
    $begin.manifest_sha256 -notmatch '^[0-9a-f]{64}$' -or $begin.manifest_sha256 -ne $run.manifest_sha256) {
    throw '运行回执和时间线不匹配。'
}
$proc = Get-Process -Id $run.pid -ErrorAction SilentlyContinue
$alive = $proc -and [Math]::Abs(($proc.StartTime - (Get-RunTime $run.began)).TotalSeconds) -lt 1
$ended = [Collections.Generic.List[string]]::new()
$game = $sample = $previous = $null
$last = $begin
$number = 0
for ($i = 1; $i -lt $lines.Count; ++$i) {
    $last = $lines[$i] | ConvertFrom-Json
    switch ($last.event) {
        'game_start' { $game = $last; $sample = $null; ++$number }
        'sample' { $sample = $last }
        'game_end' {
            $ended.Add($game.name)
            $result = '未判定'
            if ($last.result.player_won -is [bool]) {
                $result = if ($last.result.player_won) { '玩家胜' } else { '玩家败' }
            }
            $previous = "$($game.name)  R$($last.result.round)  $result"
            $game = $null
        }
    }
}
Write-Output "版本  $($begin.build)  G/U $($begin.operators)"
Write-Output ('开始  {0:yyyy-MM-dd HH:mm:ss}    最近事件  {1:yyyy-MM-dd HH:mm:ss}  {2}' -f
    (Get-RunTime $begin.utc), (Get-RunTime $last.utc), $last.event)
Write-Output ('累计清醒  {0:dd\.hh\:mm\:ss}    已记录结束  {1} 局' -f
    [TimeSpan]::FromSeconds($last.awake_s), $ended.Count)
if ($previous) { Write-Output "最近结束  $previous  （观察器记录，全球胜者另核）" }
if ($game) {
    $progress = '等待本局首个有效回合'
    if ($sample.round -gt 0) { $progress = "R$($sample.round)  初档 V$($sample.opening_version)" }
    $country = @('法国','英国','奥地利')[$game.seat]
    $label = if ($last.event -in 'finished','deadline_current_game_incomplete') { '未完成尾局' } else { '最近一局' }
    Write-Output "$label  第 $number 局  $country  席位 $($game.seat)  种子 $($game.seed)  $progress"
}
if ($last.event -ne 'finished') {
    if (!$alive) { Write-Output '未确认原监督进程，缺少结束记录。请保留现场。' }
    elseif (((Get-Date) - (Get-RunTime $last.utc)).TotalSeconds -gt 90) { Write-Output '超过 90 秒没有新记录，连续运行核验有中断风险。' }
    else { Write-Output '原监督进程在运行，最终核验待完成。' }
    return
}
Write-Output "停止原因  $($last.reason)"
$path = Join-Path $run.output 'report/summary.json'
try { $report = Read-RunFile $path | ConvertFrom-Json } catch { $report = $null }
if (!$report) {
    if ($alive) { Write-Output '结束记录已写入，等待核验报告。' }
    else { Write-Output "报告缺失或无法读取  $path" }
    return
}
if ($report.build -ne $begin.build -or $report.stop -ne $last.reason -or
    $report.wall_s -ne $last.wall_s -or $report.awake_s -ne $last.awake_s -or
    $report.final_run_verified -isnot [bool]) { throw '报告与本次运行不匹配或缺少核验结果。' }
if ($report.final_run_verified) {
    if ($report.stop -ne 'deadline' -or !$report.duration_ok -or !$report.frozen -or $report.errors.Count -or !$ended.Count -or
        ($report.games.name -join ',') -cne ($ended -join ',') -or $report.unfinished_game -ne $game.name) {
        throw '通过标记与本次时长、冻结状态或局次记录有冲突。'
    }
    Write-Output "连续运行与记录核验通过，核实终局 $($report.games.Count) 局。玩法仍需独立验收。"
} else {
    Write-Output "连续运行核验未通过。时长 $($report.duration_ok)  冻结 $($report.frozen)  核实终局 $($report.games.Count) 局"
    foreach ($problem in $report.errors) { Write-Output "问题  $problem" }
}
Write-Output "详细报告  $path"
