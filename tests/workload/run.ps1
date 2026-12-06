# Runs a workload file through PolyShell AND through real bash in a throw-away
# folder and compares the output step by step.
#   Steps are blocks separated by blank lines ("#" lines are comments).
#   A trailing "# @loose" on a line = only check that PolyShell prints no error.
# Usage: pwsh tests/workload/run.ps1 [-Workload dev-day.txt,ops-day.txt] [-Show] [-Only 7,9]
param(
    [string[]]$Workload = @('dev-day.txt', 'ops-day.txt'),
    [string]$Exe = (Join-Path $PSScriptRoot '..\..\out\vs\Release\polyshell.exe'),
    [int[]]$Only,
    [int]$TimeoutSec = 90,
    [switch]$Show
)
$ErrorActionPreference = 'Stop'
$utf8 = New-Object Text.UTF8Encoding $false
$stepMark = '@@STEP'

function Read-Steps([string]$file) {
    $steps = @(); $cur = @()
    foreach ($l in (Get-Content $file -Encoding UTF8)) {
        if ($l.StartsWith('#')) { continue }
        if ($l.Trim() -eq '') { if ($cur.Count) { $steps += , $cur; $cur = @() }; continue }
        $cur += $l
    }
    if ($cur.Count) { $steps += , $cur }
    $steps
}
function Read-Shared([string]$f) {
    $fs = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite'); $sr = New-Object IO.StreamReader($fs, $utf8)
    try { $sr.ReadToEnd() } finally { $sr.Dispose() }
}
function Norm([string]$t) {
    $t = $t -replace "`r", '' -replace "`e\[[0-9;?]*[A-Za-z]", ''
    (($t -split "`n") | ForEach-Object { $_.TrimEnd() } | Where-Object { $_ -ne '' }) -join "`n"
}

# bash by absolute path; PolyShell then runs WITHOUT Git's usr\bin etc. on PATH (like a clean Windows box)
$bashExe = (Get-Command bash -ErrorAction Stop).Source
$cleanPath = (($env:PATH -split ';') | Where-Object { $_ -and $_ -notmatch '(?i)\\Git\\(usr|bin|mingw64)|miniconda3\\Library\\usr' }) -join ';'
$timedOut = 0
$total = 0; $same = 0; $diffs = @(); $psMsAll = 0; $bashMsAll = 0
foreach ($wl in $Workload) {
    $steps = Read-Steps (Join-Path $PSScriptRoot $wl)
    $loose = @{}; $clean = @()
    for ($i = 0; $i -lt $steps.Count; $i++) {
        $block = @()
        foreach ($l in $steps[$i]) {
            if ($l -match '\s#\s*@loose\s*$') { $loose[$i] = $true; $l = $l -replace '\s#\s*@loose\s*$', '' }
            $block += $l
        }
        $clean += , $block
    }
    $run = 0..($clean.Count - 1)
    if ($Only) { $run = $run | Where-Object { ($_ + 1) -in $Only } }

    $base = Join-Path ([IO.Path]::GetTempPath()) ('ps-workload-' + [guid]::NewGuid().ToString('N').Substring(0, 8))

    # ---- real bash
    New-Item -ItemType Directory $base | Out-Null
    $sb = New-Object Text.StringBuilder
    foreach ($i in $run) { [void]$sb.Append("echo '$stepMark $i@@'`n" + ($clean[$i] -join "`n") + "`n") }
    $script = Join-Path $base '..\ps-bash-script.txt'
    [IO.File]::WriteAllText($script, $sb.ToString().Replace("`r`n", "`n"), $utf8)
    Push-Location $base
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $bashRaw = (& $bashExe $script 2>&1 | ForEach-Object { "$_" }) -join "`n"
    $bashMs = $sw.ElapsedMilliseconds; $bashMsAll += $bashMs
    Pop-Location
    Remove-Item $base -Recurse -Force -ErrorAction SilentlyContinue

    # ---- PolyShell
    New-Item -ItemType Directory $base | Out-Null
    $in = New-Object Text.StringBuilder
    foreach ($i in $run) { [void]$in.Append("echo $stepMark $i@@`n" + ($clean[$i] -join "`n") + "`n") }
    [void]$in.Append("exit`n")
    $inFile = Join-Path $base '..\ps-input.txt'
    [IO.File]::WriteAllText($inFile, $in.ToString(), $utf8)
    Push-Location $base
    $sw.Restart()
    $outFile = Join-Path $base '..\ps-output.txt'
    $savedPath = $env:PATH; $env:PATH = $cleanPath
    $proc = Start-Process -FilePath $Exe -RedirectStandardInput $inFile -RedirectStandardOutput $outFile `
        -RedirectStandardError (Join-Path $base '..\ps-error.txt') -NoNewWindow -PassThru
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) { $proc.Kill($true); Start-Sleep -Milliseconds 700; $timedOut++; "  !! TIMEOUT: polyshell haengt nach $TimeoutSec s" }
    $env:PATH = $savedPath
    $psRaw = (Read-Shared $outFile) + "`n" + (Read-Shared (Join-Path $base '..\ps-error.txt'))
    $psMs = $sw.ElapsedMilliseconds; $psMsAll += $psMs
    Pop-Location
    Remove-Item $base -Recurse -Force -ErrorAction SilentlyContinue

    # strip prompts and translation echo lines from the PolyShell transcript
    $psLines = foreach ($l in (($psRaw -replace "`r", '' -replace "`e\[[0-9;?]*[A-Za-z]", '') -split "`n")) {
        $x = $l -replace '^(polyshell> ?)+(> ?)*', ''
        if ($x -match '^\s+↳ ') { continue }
        if ($x -match '^\s+(PolyShell  Bash|OS: |Package manager:|Available shells:|Default translation|Type Bash or|New here)') { continue }
        $x
    }
    $psText = $psLines -join "`n"

    function Split-Steps([string]$text) {
        $map = @{}; $cur = $null; $buf = @()
        foreach ($l in ($text -split "`n")) {
            if ($l -match '^\s*@@STEP (\d+)@@\s*$') { if ($null -ne $cur) { $map[$cur] = $buf -join "`n" }; $cur = [int]$Matches[1]; $buf = @(); continue }
            $buf += $l
        }
        if ($null -ne $cur) { $map[$cur] = $buf -join "`n" }
        $map
    }
    $b = Split-Steps $bashRaw; $p = Split-Steps $psText

    "== $wl   bash $bashMs ms   polyshell $psMs ms   steps $($run.Count)"
    foreach ($i in $run) {
        $total++
        $bo = Norm ($b[$i]); $po = Norm ($p[$i])
        $label = ($clean[$i] -join ' ⏎ ')
        if ($label.Length -gt 90) { $label = $label.Substring(0, 90) + '...' }
        $isErr = $po -match '(?m)^(\S+: )?(Get-|Set-|Select-|Sort-|Where-|ForEach-|Copy-|Move-|Remove-|New-|Write-|Measure-|Out-|Test-|Invoke-|Join-|Split-)\S*: |Fehler|ParserError|is not recognized|wurde nicht als|ParseException|Unexpected token|Missing '
        $ok = if ($loose[$i]) { -not $isErr } else { ($bo -eq $po) }
        if ($ok) { $same++; if ($Show) { "  ok    [$($i + 1)] $label" } }
        else {
            $diffs += [pscustomobject]@{ File = $wl; N = $i + 1; Cmd = $label; Bash = $bo; Poly = $po }
            "  DIFF  [$($i + 1)] $label"
        }
    }
}
""
foreach ($d in $diffs) {
    "---- $($d.File) [$($d.N)] $($d.Cmd)"
    "  bash:     " + ($d.Bash -replace "`n", "`n            ")
    "  polyshell:" + ($d.Poly -replace "`n", "`n            ")
}
""
"RESULT: $same / $total steps match real bash   (bash $bashMsAll ms, polyshell $psMsAll ms)" + $(if ($timedOut) { "   TIMEOUT x$timedOut" } else { "" })
if ($timedOut -or $same -ne $total) { exit 1 }
