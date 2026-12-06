# Installs a "PolyShell" profile in Windows Terminal: Cascadia Code font,
# the "PolyShell Night" colour scheme and a slightly see-through background.
# Uses a Windows Terminal "fragment" - your own settings.json is NOT touched.
# Remove it again by deleting the folder %LOCALAPPDATA%\Microsoft\Windows Terminal\Fragments\PolyShell
param([string]$Exe)

if (-not $IsWindows -and $PSVersionTable.PSVersion.Major -ge 6) {
    Write-Host 'This is for Windows Terminal. On Linux/Mac pick a font like "JetBrains Mono" in your terminal settings.'
    exit 0
}

if (-not $Exe) {
    $cmd = Get-Command polyshell -ErrorAction SilentlyContinue
    if ($cmd) { $Exe = $cmd.Source }
    else {
        $candidate = Join-Path $PSScriptRoot '..\build\Release\polyshell.exe'
        if (Test-Path $candidate) { $Exe = (Resolve-Path $candidate).Path }
        else { $Exe = 'C:\Users\User\Documents\PolyShell\build\Release\polyshell.exe' }
    }
}

$dir = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows Terminal\Fragments\PolyShell'
New-Item -ItemType Directory -Force -Path $dir | Out-Null

$fragment = [ordered]@{
    profiles = @(
        [ordered]@{
            name              = 'PolyShell'
            commandline       = $Exe
            guid              = '{6f5e1c3a-2d41-4b8e-9a77-5b1c0e9d4a10}'
            colorScheme       = 'PolyShell Night'
            font              = [ordered]@{ face = 'Cascadia Code'; size = 12 }
            useAcrylic        = $true
            opacity           = 90
            padding           = '12'
            cursorShape       = 'bar'
        }
    )
    schemes  = @(
        [ordered]@{
            name = 'PolyShell Night'
            background = '#0F111A'; foreground = '#D6DCF0'
            cursorColor = '#6EE7B7'; selectionBackground = '#2A2F4A'
            black = '#1B1E2E'; red = '#F87171'; green = '#4ADE80'; yellow = '#FBBF24'
            blue = '#60A5FA'; purple = '#A78BFA'; cyan = '#2DD4BF'; white = '#D6DCF0'
            brightBlack = '#7A81A0'; brightRed = '#FCA5A5'; brightGreen = '#86EFAC'; brightYellow = '#FDE047'
            brightBlue = '#93C5FD'; brightPurple = '#C4B5FD'; brightCyan = '#5EEAD4'; brightWhite = '#FFFFFF'
        }
    )
}

$file = Join-Path $dir 'polyshell.json'
$fragment | ConvertTo-Json -Depth 6 | Set-Content -Path $file -Encoding UTF8
Write-Host "Done. Profile written to: $file"
Write-Host 'Close and reopen Windows Terminal - "PolyShell" now appears in the dropdown.'
Write-Host 'Tip: the font "Cascadia Code" ships with Windows Terminal. For icons install a Nerd Font later if you want.'
