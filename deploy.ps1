# Builds polyshell.exe (Release) and runs all tests. Since 2026-11-15 there is no
# website, no Docker and no server any more (the web version lives in
# C:\Dev\WebApps\_archive\PolyShell-web). Run from the repo root in PowerShell.
#
# Usage: .\deploy.ps1          (pull, build, test)
#        .\deploy.ps1 -NoPull  (skip git pull)

param([switch]$NoPull)

$ErrorActionPreference = "Stop"
$sw = [Diagnostics.Stopwatch]::StartNew()
$IsWin = $IsWindows -or ($env:OS -eq "Windows_NT")

function Invoke-Step {
    param([string]$Description, [scriptblock]$Command)
    $t = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "==> $Description" -ForegroundColor Cyan
    & $Command
    if ($LASTEXITCODE -ne 0) {
        Write-Host "✘ Failed: $Description (exit code $LASTEXITCODE)" -ForegroundColor Red
        exit $LASTEXITCODE
    }
    Write-Host ("    done in {0:n1}s" -f $t.Elapsed.TotalSeconds) -ForegroundColor DarkGray
}

if (-not $NoPull) { Invoke-Step "Pulling latest code" { git pull --ff-only } }

if ($IsWin) {
    Invoke-Step "Building polyshell.exe (Release)" {
        cmake -S . -B out/vs
        if ($LASTEXITCODE -ne 0) { return }
        cmake --build out/vs --config Release
    }
    Invoke-Step "Testing" {
        & ./out/vs/Release/translate_test.exe tests/translate_cases.txt
        if ($LASTEXITCODE -ne 0) { return }
        Push-Location out/vs; try { ctest -C Release --output-on-failure } finally { Pop-Location }
    }
    Write-Host "    exe: out/vs/Release/polyshell.exe" -ForegroundColor DarkGray
} else {
    Invoke-Step "Building polyshell (Release)" {
        cmake -S . -B out/rel -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE -ne 0) { return }
        cmake --build out/rel
        if ($LASTEXITCODE -ne 0) { return }
        Push-Location out/rel; try { ctest --output-on-failure } finally { Pop-Location }
    }
}

Write-Host ("==> Done in {0:n0}s" -f $sw.Elapsed.TotalSeconds) -ForegroundColor Green
