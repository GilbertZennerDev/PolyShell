# Runs harmless Bash commands in bash AND (translated) in pwsh, inside a
# throw-away folder, and compares the output. Only a fixed safe list is run.
param(
    [string]$TranslateTest = (Join-Path $PSScriptRoot '..\out\vs\Release\translate_test.exe'),
    [string]$Bash = 'bash'
)

$cmds = @(
    'echo hello', 'cat a.txt', 'head -n 2 a.txt', 'tail -n 1 a.txt', 'wc -l a.txt', 'sort b.txt', 'sort -r b.txt',
    'sort b.txt | uniq', "grep -i ONE a.txt", "grep -c o a.txt", "grep -v two a.txt", "sed 's/one/ONE/' a.txt",
    "awk '{print `$1}' c.txt", "awk '{print `$2}' c.txt", "awk '{print `$NF}' c.txt", "cut -d, -f2 d.csv",
    'tr a-z A-Z < a.txt', 'basename /x/y/z.txt', 'dirname /x/y/z.txt', 'pwd', 'ls', 'ls sub', 'cat a.txt | wc -l',
    'echo hi > out.txt', 'cat out.txt', 'echo more >> out.txt', 'cat out.txt', 'mkdir -p n/m', 'ls n', 'touch t.txt',
    'cp a.txt copy.txt', 'cat copy.txt', 'mv copy.txt moved.txt', 'cat moved.txt', 'rm moved.txt', 'rmdir n/m', 'rm t.txt',
    'test -f a.txt && echo yes', 'test -d sub && echo dir', 'test -f nope.txt || echo missing',
    "printf '%s\n' hi", 'whoami', 'tee t2.txt < a.txt', 'diff a.txt a.txt', 'expr 1 + 2',
    'uniq b.txt', 'rev a.txt', 'tac a.txt', 'nl a.txt', 'find . -name "a.txt"', 'xargs echo < a.txt'
)

$work = Join-Path ([IO.Path]::GetTempPath()) ("polyshell-live-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
function Reset-Sandbox {
    New-Item -ItemType Directory -Force $work | Out-Null
    Get-ChildItem $work -Force | Remove-Item -Recurse -Force
    New-Item -ItemType Directory -Force "$work/sub" | Out-Null
    [IO.File]::WriteAllText("$work/a.txt", "one`ntwo`nthree`n")
    [IO.File]::WriteAllText("$work/b.txt", "pear`napple`napple`nfig`n")
    [IO.File]::WriteAllText("$work/c.txt", "a b c`nd e f`n")
    [IO.File]::WriteAllText("$work/d.csv", "x,y,z`n1,2,3`n")
    [IO.File]::WriteAllText("$work/sub/s.txt", "s`n")
}

$tmpIn = Join-Path ([IO.Path]::GetTempPath()) 'polyshell-live-in.txt'
[IO.File]::WriteAllLines($tmpIn, ($cmds | ForEach-Object { "b2p`t$_" }), (New-Object Text.UTF8Encoding $false))
$translated = @{}
foreach ($l in (& $TranslateTest --dump $tmpIn)) {
    $p = $l -split "`t", 3
    $translated[$p[1]] = $p[2]
}

# state-changing commands run in order inside one sandbox per side
function Run-Side($side) {
    Reset-Sandbox
    $res = [ordered]@{}
    $i = 0
    foreach ($c in $cmds) {
        $i++
        if ($side -eq 'bash') {
            $out = & $Bash -c $c 2>&1
        } else {
            $t = $translated[$c]
            $out = pwsh -NoProfile -Command $t 2>&1
        }
        $text = ((@($out) | ForEach-Object { "$_" }) -join "`n").Trim() -replace "`r", ''
        $res["$i $c"] = $text
    }
    $res
}

New-Item -ItemType Directory -Force $work | Out-Null
Push-Location $work
try {
    $b = Run-Side 'bash'
    $p = Run-Side 'pwsh'
} finally {
    Pop-Location
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}

# Known, intended differences: Windows shows tables / backslash paths / its own
# user name, and Git-Bash has no rev. They are counted separately, not as bugs.
$formatOnly = @('dirname *', 'pwd', 'ls*', 'mkdir *', 'find *', 'whoami', 'rev *')
$bad = 0; $format = 0
foreach ($k in $b.Keys) {
    # whitespace-insensitive compare (pwsh pads columns differently)
    $x = ($b[$k] -replace '\s+', ' ').Trim(); $y = ($p[$k] -replace '\s+', ' ').Trim()
    if ($x -ne $y) {
        $cmd = $k -replace '^\d+ ', ''
        if ($formatOnly | Where-Object { $cmd -like $_ }) { $format++; continue }
        $bad++
        Write-Host "DIFF  $k"
        Write-Host "  bash : $($b[$k] -replace "`n", ' / ')"
        Write-Host "  pwsh : $($p[$k] -replace "`n", ' / ')"
    }
}
Write-Host "$($b.Count - $bad - $format)/$($b.Count) commands give the same output in bash and pwsh ($format differ only in Windows-style display, $bad real differences)"
exit ([int]($bad -gt 0))
