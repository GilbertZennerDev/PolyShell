# Checks that every b2p expectation in translate_cases.txt is valid PowerShell
# syntax. Nothing is executed - pwsh only parses the text.
param([string]$Cases = (Join-Path $PSScriptRoot 'translate_cases.txt'))

$bad = 0; $n = 0
foreach ($line in Get-Content -Encoding utf8 $Cases) {
    if ($line -eq '' -or $line.StartsWith('#')) { continue }
    $p = $line -split "`t"
    if ($p.Count -lt 3 -or $p[0] -ne 'b2p') { continue }
    $n++
    $errors = $null
    [void][System.Management.Automation.Language.Parser]::ParseInput($p[2], [ref]$null, [ref]$errors)
    if ($errors.Count -gt 0) {
        $bad++
        Write-Host "SYNTAX [$($p[1])] -> $($p[2])"
        Write-Host "   $($errors[0].Message)"
    }
}
Write-Host "$($n - $bad)/$n PowerShell translations parse cleanly"
exit ([int]($bad -gt 0))
