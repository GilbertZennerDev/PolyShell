# Usage: pwsh quine.ps1 <input.cpp> [output.cpp]
# Wraps any C++ source as payload into a generated quine: the program prints
# its own complete source (including your code, byte for byte).
param([Parameter(Mandatory)][string]$Path, [string]$Out = ([IO.Path]::ChangeExtension($Path, '.quine.cpp')))

function New-Quine([string]$code) {
    # Heuristic: pick raw-string delimiters that do not occur in the payload.
    $tag = 'QP'; $i = 0
    while ($code.Contains(")$tag`"")) { $i++; $tag = "QP$i" }
    $ttag = 'QT'; $j = 0
    while ($ttag -eq $tag -or $code.Contains(")$ttag`"")) { $j++; $ttag = "QT$j" }

    $nl = "`n"
    # Logic first, strings last: the template (t) must not contain its own closer,
    # so the program appends the closer itself.
    $a = "#include <iostream>${nl}#include <string>${nl}extern const char *p, *t;${nl}int main() {${nl}" +
         "std::string s = t, o;${nl}" +
         "for (size_t k = 0; k < s.size(); ++k) { if (s[k] == '\1') o += p; else if (s[k] == '\2') o += t; else o += s[k]; }${nl}" +
         "std::cout << o << `")$ttag\`";\n`";${nl}}${nl}" +
         "const char* p = R`"$tag("
    $b = ")$tag`";${nl}const char* t = R`"$ttag("
    $template = $a + [char]1 + $b + [char]2
    $a + $code + $b + $template + ")$ttag`";${nl}"
}

$src = [IO.File]::ReadAllText($Path) -replace "`r`n", "`n"
[IO.File]::WriteAllText($Out, (New-Quine $src), [Text.UTF8Encoding]::new($false))
Write-Host "wrote $Out"
