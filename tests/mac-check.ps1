# Prüft unter Windows, ob die Befehle, die PolyShell auf dem Mac (zsh + BSD-Werkzeuge) ausgeben würde, gültig sind.
# Stufe 1: Syntax mit zsh -n und bash -n (Docker)
# Stufe 2: shellcheck
# Stufe 3: Suche nach GNU-only-Optionen, die es auf macOS (BSD) nicht gibt
# Das Echte (macOS-Programme laufen lassen) macht nur .github\workflows\mac.yml auf einem Mac in der Cloud.
param(
    [string]$TranslateTest = "$PSScriptRoot\..\build-c\Release\translate_test.exe",
    [string]$Cases = "$PSScriptRoot\translate_cases.txt"
)
$ErrorActionPreference = 'Stop'

# 1) alle PowerShell-Eingaben holen und mit der echten Übersetzung nach Bash umsetzen
$inputs = Get-Content $Cases -Encoding utf8 | Where-Object { $_ -match '^p2b\t' } | ForEach-Object { ($_ -split "`t", 3)[0..1] -join "`t" }
$tmpIn = Join-Path ([IO.Path]::GetTempPath()) 'polyshell-mac-in.txt'
[IO.File]::WriteAllLines($tmpIn, $inputs, (New-Object Text.UTF8Encoding $false))
$rows = & $TranslateTest --dump $tmpIn brew | ForEach-Object { $p = $_ -split "`t", 3; [pscustomobject]@{ In = $p[1]; Out = $p[2] } }
Write-Host "$($rows.Count) Mac-Befehle übersetzt."

$fail = 0
$lines = $rows | ForEach-Object { $_.Out }

# 2) Syntax: jede Zeile einzeln, zsh und bash
$dir = Join-Path ([IO.Path]::GetTempPath()) 'polyshell-mac'
New-Item -ItemType Directory -Force $dir | Out-Null
$i = 0
foreach ($r in $rows) {
    $i++
    $f = "$dir\c$i.sh"
    [IO.File]::WriteAllText($f, $r.Out + "`n", (New-Object Text.UTF8Encoding $false))
}
# Docker-Bild mit zsh + shellcheck (einmalig gebaut, ca. 10 MB)
if (-not (docker images -q polyshell-mac-lint)) {
    "FROM alpine`nRUN apk add --no-cache zsh bash shellcheck" | docker build -q -t polyshell-mac-lint - | Out-Null
}
$mnt = $dir.Replace([string][char]92, '/')
$script = @'
cd /w
for f in c*.sh; do
  zsh -n "$f" 2>&1 | sed "s|^|ZSH  $f: |"
  bash -n "$f" 2>&1 | sed "s|^|BASH $f: |"
done
'@
$syn = docker run --rm -v "${mnt}:/w" polyshell-mac-lint sh -c ($script -replace "`r", '')
foreach ($s in $syn) { if ($s) { Write-Host "SYNTAX  $s" -ForegroundColor Red; $fail++ } }

# 3) GNU-only-Optionen, die macOS nicht kennt (nur wenn sie wirklich ausgegeben werden)
$gnu = @(
    @{ Re = '\breadlink\s+-f\b';          Why = 'readlink -f gibt es auf macOS nicht (realpath/greadlink)' },
    @{ Re = '\bdate\s+.*-d\b';            Why = 'date -d ist GNU, macOS nutzt date -j -f' },
    @{ Re = '\bstat\s+-c\b';              Why = 'stat -c ist GNU, macOS nutzt stat -f' },
    @{ Re = '\bsed\s+(-\w*r\w*|--regexp-extended)\b'; Why = 'sed -r ist GNU, macOS nutzt sed -E' },
    @{ Re = '\bsed\s+-i\s+(?!'''')';      Why = 'sed -i braucht auf macOS ein Suffix-Argument ("")' },
    @{ Re = '\bxargs\s+-r\b';             Why = 'xargs -r ist GNU' },
    @{ Re = '\bps\s+.*--sort\b';          Why = 'ps --sort ist GNU' },
    @{ Re = '\bgrep\s+(-\w*P\w*)\b';      Why = 'grep -P gibt es auf macOS nicht' },
    @{ Re = '\bfind\s+.*-printf\b';       Why = 'find -printf ist GNU' },
    @{ Re = '\bls\s+.*--color\b';         Why = 'ls --color ist GNU (macOS: ls -G)' },
    @{ Re = '\bhead\s+-n\s+-\d';          Why = 'head -n -N (negativ) gibt es auf macOS nicht' },
    @{ Re = '\bbase64\s+.*-w\b';          Why = 'base64 -w ist GNU' },
    @{ Re = '\b(md5sum|sha1sum|sha256sum|sha512sum)\b'; Why = 'macOS hat md5/shasum statt *sum' },
    @{ Re = '\bfree\b|\bnproc\b|\bxdg-open\b|\bapt(-get)?\b|\bsystemctl\b|\bip\s+addr\b|\bhostname\s+-I\b'; Why = 'Linux-only Programm' },
    @{ Re = '\bcp\s+.*--parents\b|\bmkdir\s+.*--parents\b|\brm\s+.*--(recursive|force)\b'; Why = 'Lange GNU-Optionen gehen auf macOS meist nicht' },
    @{ Re = '\bsort\s+.*-V\b|\bsort\s+.*--version-sort\b'; Why = 'sort -V ist auf älteren macOS nicht da' }
)
foreach ($r in $rows) {
    foreach ($g in $gnu) {
        if ($r.Out -match $g.Re) { Write-Host "GNU     $($r.In)  =>  $($r.Out)   [$($g.Why)]" -ForegroundColor Yellow; $fail++ }
    }
}

# 4) shellcheck (nur Fehler, keine Stilhinweise)
$scOut = docker run --rm -v "${mnt}:/w" polyshell-mac-lint sh -c 'cd /w; for f in c*.sh; do shellcheck -S error -s bash -f gcc "$f" 2>&1; done'
foreach ($s in $scOut) { if ($s) { Write-Host "SHELLCHECK  $s" -ForegroundColor Red; $fail++ } }

if ($fail) { Write-Host "$fail Befunde." -ForegroundColor Red; exit 1 }
Write-Host "Alles sauber: Syntax (zsh+bash), shellcheck, keine GNU-only-Optionen." -ForegroundColor Green
