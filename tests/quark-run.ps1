# Runs a shell script inside the quark-cli Linux VM (QEMU) and prints its output and exit code.
# The VM boots with a tiny Busybox. By default the plugin "polyshell" (quark-cli\plugins\q-plugins\polyshell.sh)
# is installed first: bash + full Busybox (tr, sort, awk, sed, diff, xargs ...) + g++ and make. No pwsh, no cmake (the kernel has no threads).
# The VM gets 2 GB RAM (needed for g++) and the fast network kernel (out\cli-net2.elf, ~1 MB/s instead of 30 KB/s).
# With -Plain the script runs on the tiny Busybox sh only (fast, no package download).
#
# Usage:
#   pwsh tests/quark-run.ps1 -Script ./x.sh
#   pwsh tests/quark-run.ps1 -Command 'echo hi | tr a-z A-Z; ls /'
# Optional: -Plain, -Timeout 60 (seconds for the script), -Elf <path to kernel>, -QuarkRoot <quark-cli folder>
param(
    [string]$Script,
    [string]$Command,
    [int]$Timeout = 60,
    [int]$InstallTimeout = 1800,
    [int]$MemMb = 2048,
    [switch]$Plain,
    [string]$QuarkRoot = $(if ($env:QUARK_CLI) { $env:QUARK_CLI } else { 'C:\Dev\my-own-vms\quark-linux\quark-cli' }),
    [string]$Elf
)
$ErrorActionPreference = 'Stop'
if (-not $Script -and -not $Command) { throw 'Give -Script <file> or -Command <text>' }
if (-not $Elf) { $Elf = Join-Path $QuarkRoot 'out/cli-net2.elf' }
. (Join-Path $QuarkRoot 'tests/qtest.ps1')

$body = if ($Script) { [IO.File]::ReadAllText((Resolve-Path $Script)) } else { $Command }
$body = ($body -replace "`r`n", "`n").TrimEnd("`n")
if ($body -match '(?m)^QEOF$') { throw 'The script contains a line "QEOF", which is the transfer marker' }

$pkgPid = 0
if (-not $Plain) {
    $plugin = Join-Path $QuarkRoot 'plugins/q-plugins/polyshell.sh'
    if (-not (Test-PortFree 8000)) { throw 'Port 8000 is busy (another package server?)' }
    $pk = Start-Process python -ArgumentList (Join-Path $QuarkRoot 'tests/pkgsrv.py'), (Join-Path $QuarkRoot 'out/srv-gross'), '8000' -WindowStyle Hidden -PassThru
    $pkgPid = $pk.Id; Start-Sleep -Milliseconds 1200
}
if (-not $Plain) { $env:QUARK_MEM = "$MemMb" }
$null = Start-Vm $Elf 'polyshell'
try {
    if (-not (Wait-Shell 60)) { throw 'The VM shell did not answer within 60 s' }

    # Type the script into /tmp/t.sh through a quoted heredoc, then run it.
    $send = "cat > /tmp/t.sh <<'QEOF'`n$body`nQEOF`n"
    $bytes = [Text.Encoding]::UTF8.GetBytes($send)
    $script:Vm.Stream.Write($bytes, 0, $bytes.Length); $script:Vm.Stream.Flush()
    Start-Sleep -Milliseconds ([Math]::Max(500, $bytes.Length / 20))

    $runner = 'sh'
    if (-not $Plain) {
        $pl = ([IO.File]::ReadAllText($plugin) -replace "`r`n", "`n").TrimEnd("`n")
        $b = [Text.Encoding]::UTF8.GetBytes("cat > /tmp/pl.sh <<'QEOF'`n$pl`nQEOF`n")
        $script:Vm.Stream.Write($b, 0, $b.Length); $script:Vm.Stream.Flush(); Start-Sleep -Seconds 1
        $q2 = ([IO.File]::ReadAllText((Join-Path $QuarkRoot 'out/q.pipe')) -replace "`r`n", "`n").TrimEnd("`n")   # q.pipe unpacks big packages through a pipe (the built-in q hangs above ~8 MB)
        $b = [Text.Encoding]::UTF8.GetBytes("cat > /tmp/q2 <<'QEOF'`n$q2`nQEOF`n")
        $script:Vm.Stream.Write($b, 0, $b.Length); $script:Vm.Stream.Flush(); Start-Sleep -Seconds 1
        $i = Invoke-Sh 'R=/tmp/r; . /tmp/pl.sh; for k in $plugin_pkg; do sh /tmp/q2 add $k || echo ADD-FAILED $k; done; plugin_post; echo PLUGIN-READY' $InstallTimeout
        if (-not $i.Ok -or $i.Out -notmatch 'PLUGIN-READY' -or $i.Out -match 'ADD-FAILED') { Write-Host $i.Raw; throw 'Installing the polyshell plugin failed' }
        $runner = 'PATH=/tmp/pb:/bin bash'
    }
    $r = Invoke-Sh "$runner /tmp/t.sh" $Timeout
    if (-not $r.Ok) { Write-Host $r.Raw; throw "No end marker within $Timeout s (script hangs or needs input)" }
    $r.Out
    Write-Host ("exit code: {0}" -f $r.Rc) -ForegroundColor $(if ($r.Rc -eq 0) { 'Green' } else { 'Yellow' })
    exit $r.Rc
}
finally { Stop-Vm; if ($pkgPid) { Stop-Process -Id $pkgPid -Force -ErrorAction SilentlyContinue } }
