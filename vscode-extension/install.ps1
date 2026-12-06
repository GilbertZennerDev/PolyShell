# Installs the PolyShell Terminal helper into VS Code (and VS Code Insiders if present),
# so that "new" in PolyShell opens a new terminal tab inside VS Code.
# Run once, then reload the VS Code window (Ctrl+Shift+P -> "Reload Window").
#   pwsh C:\Dev\WebApps\PolyShell\vscode-extension\install.ps1
$ErrorActionPreference = "Stop"
$pkg = Get-Content (Join-Path $PSScriptRoot "package.json") -Raw | ConvertFrom-Json
$name = "$($pkg.publisher).$($pkg.name)-$($pkg.version)"
$home_ = if ($env:USERPROFILE) { $env:USERPROFILE } else { $HOME }
foreach ($dir in ".vscode", ".vscode-insiders") {
    $ext = Join-Path $home_ "$dir\extensions"
    if (-not (Test-Path $ext)) { continue }
    Get-ChildItem $ext -Directory -Filter "$($pkg.publisher).$($pkg.name)-*" | Remove-Item -Recurse -Force
    $target = Join-Path $ext $name
    New-Item -ItemType Directory -Path $target | Out-Null
    Copy-Item (Join-Path $PSScriptRoot "package.json"), (Join-Path $PSScriptRoot "extension.js") $target
    Write-Host "Installed into $target" -ForegroundColor Green
}
Write-Host "Now reload the VS Code window (Ctrl+Shift+P -> Reload Window)." -ForegroundColor Cyan
