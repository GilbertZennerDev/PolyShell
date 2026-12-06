#pragma once
#include <optional>
#include <string>

#include "Direction.h"

enum class Syntax { Neutral, Bash, PowerShell };

inline const char* syntaxName(Syntax s) {
    switch (s) {
        case Syntax::Bash: return "bash";
        case Syntax::PowerShell: return "powershell";
        default: return "neutral";
    }
}

Syntax detectSyntax(const std::string& line);

std::optional<Direction> planTranslation(Syntax detected, bool hostIsWindows);
