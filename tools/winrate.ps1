<#
  tools/winrate.ps1 —— 一条命令跑胜率矩阵（1v1 全对阵 + FFA 全组合）。

  例：
    .\tools\winrate.ps1 -Quick            # 每格 96 局（±10%），1v1 约 40 秒
    .\tools\winrate.ps1                   # 每格 384 局（±5%），1v1 约 3 分钟
    .\tools\winrate.ps1 -Mode 1v1 -Quick  # 只测 1v1
    .\tools\winrate.ps1 -Quick -Mode ffa  # 角色 > 8 个时自动只跑 3~4 球（14 角色约 7 分钟）
    .\tools\winrate.ps1 -Quick -Sizes 3,4,5   # 显式指定 FFA 人数，覆盖自动收敛
    .\tools\winrate.ps1 -Map all -Quick   # 三张图都测
    .\tools\winrate.ps1 -Resume           # 续跑：跳过结果文件里已有的格
    .\tools\winrate.ps1 -ReportOnly       # 不跑对局，只把最新结果重新出表
    .\tools\winrate.ps1 -Verify           # 抽几局和 orbduel.exe --headless 对账

  前提：build\bin\orbduel_tournament.exe 存在。没有的话先 .\build.ps1 -SkipRun，
  或按 tools/tournament/main.cpp 文件头的手动 g++ 命令编一个。
#>
param(
    [switch]$Quick,
    [switch]$Full,
    [int]$Seeds = 0,
    [string]$Mode = "both",
    [string]$Map = "duel-basic",
    [switch]$Verify,
    [switch]$ReportOnly,
    [switch]$Resume,
    [switch]$NoBuild,
    [string]$Sizes = ""
)

# 采集器把进度写在 stderr；PowerShell 会把它当成 NativeCommandError。
# 设成 Continue 才不会在第一条进度上就中断，真正的失败看 $LASTEXITCODE。
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$exe = Join-Path $root "build\bin\orbduel_tournament.exe"
$report = Join-Path $root "tools\tournament_report.py"

if ($Seeds -eq 0) {
    if ($Quick) { $Seeds = 96 } else { $Seeds = 384 }
}

# FFA 阵容数是组合数：14 个角色时 3 球以上共 16278 套，×96 seed 约 80 分钟，和「20~40 秒」
# 不是一个量级。所以 -Quick 在角色多、又没显式给 -Sizes 时，自动收到 3~4 球。
if (-not $Sizes -and $Quick -and $Mode -ne "1v1" -and (Test-Path $exe)) {
    $charCount = 0
    $charLine = & $exe --list 2>$null | Select-String -Pattern '^characters \((\d+)\)' | Select-Object -First 1
    if ($charLine -and $charLine.Line -match '\((\d+)\)') { $charCount = [int]$Matches[1] }
    if ($charCount -gt 8) {
        $Sizes = "3,4"
        Write-Host "角色 $charCount 个，-Quick 只跑 3~4 球（要全量就用 -Sizes 显式指定，比如 -Sizes 3,4,5）"
    }
}
if ($ReportOnly) {
    & python $report
    exit $LASTEXITCODE
}

if (-not (Test-Path $exe)) {
    if (-not $NoBuild -and (Test-Path (Join-Path $root "build\CMakeCache.txt"))) {
        Write-Host "构建 orbduel_tournament ..."
        & cmake --build (Join-Path $root "build") --target orbduel_tournament
    }
    if (-not (Test-Path $exe)) {
        Write-Host "找不到 $exe"
        Write-Host "先跑 .\build.ps1 -SkipRun，或按 tools/tournament/main.cpp 文件头的手动 g++ 命令编一个。"
        exit 1
    }
}

if ($Verify) {
    $dir = Join-Path $root "build\winrate\verify"
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $one = Join-Path $dir "one-vs-one.jsonl"
    $ffa = Join-Path $dir "ffa.jsonl"
    & $exe --mode 1v1 --seeds 5 --out $one | Out-Null
    & $exe --mode ffa --sizes 3,4,5 --seeds 1 --no-shuffle --out $ffa | Out-Null
    $code = 0
    & python $report --rows $one --verify 12
    if ($LASTEXITCODE -ne 0) { $code = 1 }
    & python $report --rows $ffa --verify 2
    if ($LASTEXITCODE -ne 0) { $code = 1 }
    exit $code
}

$toolArgs = @("--mode", $Mode, "--map", $Map, "--seeds", "$Seeds")
if ($Sizes) { $toolArgs += @("--sizes", $Sizes) }
if ($Resume) { $toolArgs += "--resume" }

Write-Host "跑 $Mode / $Map / 每格 $Seeds 局 ..."
$result = & $exe @toolArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$summary = $result | ConvertFrom-Json
Write-Host ("完成 {0} 局，{1} 秒（{2} ms/局）→ {3}" -f $summary.matches,
            $summary.wall_seconds, $summary.ms_per_match, $summary.out)

& python $report --rows $summary.out
exit $LASTEXITCODE
