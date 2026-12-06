# Rebuilds PolyShell from this source folder and replaces the installed copy.
# Called by 'update' inside PolyShell (or run it by hand):
#   pwsh update.ps1 [-Target <path to the polyshell executable to replace>]
param(
    [string]$Target = ""
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$isWin = $IsWindows -or ($env:OS -eq "Windows_NT")
$exeName = if ($isWin) { "polyshell.exe" } else { "polyshell" }
$buildDir = Join-Path $root (Join-Path "out" ($isWin ? "vs" : "build"))

Write-Host "==> Konfiguriere ($buildDir)" -ForegroundColor Cyan
cmake -S $root -B $buildDir
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }

$built = if ($isWin) { Join-Path $buildDir "Release\$exeName" } else { Join-Path $buildDir $exeName }

# A running .exe can be renamed on Windows but not overwritten. Free a name next
# to $path: remove the old leftover, or fall back to a unique name if that one
# is still running.
function Get-OldName([string]$path) {
    $old = "$path.old"
    if (Test-Path $old) { Remove-Item $old -Force -ErrorAction SilentlyContinue }
    if (Test-Path $old) { $old = "$path.$([DateTime]::Now.ToString('yyyyMMddHHmmss')).old" }
    return $old
}

# Running the freshly built file itself (typical while developing): the linker
# cannot overwrite it, so step it aside first and put it back if the build fails.
$running = $null
if ($Target -and (Test-Path $built) -and (Test-Path $Target) -and
    ((Resolve-Path $built).Path -eq (Resolve-Path $Target).Path)) {
    $running = Get-OldName $built
    Move-Item $built $running -Force
}

Write-Host "==> Baue" -ForegroundColor Cyan
cmake --build $buildDir --config Release
$buildOk = ($LASTEXITCODE -eq 0) -and (Test-Path $built)
if (-not $buildOk -and $running -and (Test-Path $running) -and -not (Test-Path $built)) {
    Move-Item $running $built -Force
    $running = $null
}
if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
if (-not (Test-Path $built)) { throw "Build-Ergebnis nicht gefunden: $built" }

if (-not $Target) { Write-Host "==> Fertig: $built (kein Ziel angegeben, nichts kopiert)" -ForegroundColor Green; return }
if ($running) { Write-Host "==> Fertig. Die laufende Datei wurde ersetzt (alte Version: $running)." -ForegroundColor Green; return }
if ((Resolve-Path $built).Path -eq (Resolve-Path $Target -ErrorAction SilentlyContinue)?.Path) {
    Write-Host "==> Laufende Version ist schon die frisch gebaute." -ForegroundColor Green; return
}

Write-Host "==> Ersetze $Target" -ForegroundColor Cyan
if (Test-Path $Target) { Move-Item $Target (Get-OldName $Target) -Force }
Copy-Item $built $Target -Force
Write-Host "==> Fertig. Bitte PolyShell neu starten." -ForegroundColor Green
