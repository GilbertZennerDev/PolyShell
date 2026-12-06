// Corpus test for detectSyntax / planTranslation. Build: see CMakeLists.txt
// (target detect_test) or `g++ -std=c++17 -Isrc tests/detect_test.cpp src/SyntaxDetect.cpp`.
#include "SyntaxDetect.h"

#include <iostream>
#include <string>
#include <vector>

struct Case { const char* line; Syntax expected; };

int main() {
    const std::vector<Case> cases = {
        // Bash
        {"export FOO=bar", Syntax::Bash},
        {"FOO=bar make build", Syntax::Bash},
        {"sudo apt install git", Syntax::Bash},
        {"grep -rn TODO src | wc -l", Syntax::Bash},
        {"ls -la | grep x", Syntax::Bash},
        {"find . -name '*.log' 2>/dev/null", Syntax::Bash},
        {"if [[ -f a ]]; then echo hi; fi", Syntax::Bash},
        {"for i in 1 2 3; do echo $i; done", Syntax::Bash},
        {"echo $((1+2))", Syntax::Bash},
        {"echo `date`", Syntax::Bash},
        {"[ $a -eq 1 ] && echo yes", Syntax::Bash},
        {"chmod +x run.sh", Syntax::Bash},
        {"rm -rf build", Syntax::Bash},
        {"cat file.txt > out.txt 2>&1", Syntax::Neutral},
        {"echo $PATH", Syntax::Bash},
        // PowerShell
        {"Get-ChildItem -Recurse", Syntax::PowerShell},
        {"Get-ChildItem -Recurse | Where-Object {$_.Length -gt 1MB}", Syntax::PowerShell},
        {"echo $env:PATH", Syntax::PowerShell},
        {"$env:FOO = 'x'", Syntax::PowerShell},
        {"if ($x -eq 1) { Write-Host hi }", Syntax::PowerShell},
        {"gci | ? { $_.PSIsContainer }", Syntax::PowerShell},
        {"$a = @(1,2,3)", Syntax::PowerShell},
        {"[int]$x = 5", Syntax::PowerShell},
        {"Set-Location C:\\Dev", Syntax::PowerShell},
        {"ls -Recurse", Syntax::PowerShell},
        {"Get-Process | ForEach-Object { $_.Name }", Syntax::PowerShell},
        {"$x -like 'a*'", Syntax::PowerShell},
        // Neutral: exists in both shells, no evidence
        {"cd foo", Syntax::Neutral},
        {"pwd", Syntax::Neutral},
        {"ls", Syntax::Neutral},
        {"cat file.txt", Syntax::Neutral},
        {"echo hello", Syntax::Neutral},
        {"echo $HOME", Syntax::Neutral},
        {"cd $PWD", Syntax::Neutral},
        {"mkdir x && cd x", Syntax::Neutral},
        {"git status", Syntax::Neutral},
        {"", Syntax::Neutral},
    };

    int failed = 0;
    for (const Case& c : cases) {
        Syntax got = detectSyntax(c.line);
        if (got != c.expected) {
            ++failed;
            std::cout << "FAIL  [" << c.line << "]  expected " << syntaxName(c.expected) << ", got "
                      << syntaxName(got) << "\n";
        }
    }

    auto expectPlan = [&](Syntax s, bool win, std::optional<Direction> want, const char* label) {
        auto got = planTranslation(s, win);
        bool ok = got.has_value() == want.has_value() && (!got || *got == *want);
        if (!ok) { ++failed; std::cout << "FAIL  plan " << label << "\n"; }
    };
    expectPlan(Syntax::Bash, true, Direction::BashToPowerShell, "win/bash");
    expectPlan(Syntax::Neutral, true, Direction::BashToPowerShell, "win/neutral");
    expectPlan(Syntax::PowerShell, true, std::nullopt, "win/ps");
    expectPlan(Syntax::PowerShell, false, Direction::PowerShellToBash, "linux/ps");
    expectPlan(Syntax::Bash, false, std::nullopt, "linux/bash");
    expectPlan(Syntax::Neutral, false, std::nullopt, "linux/neutral");

    std::cout << (failed == 0 ? "all detect tests passed\n" : "detect tests FAILED\n");
    return failed == 0 ? 0 : 1;
}
