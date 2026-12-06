#pragma once

enum class Direction {
    BashToPowerShell,
    PowerShellToBash,
};

inline const char* directionName(Direction d) {
    return d == Direction::BashToPowerShell ? "bash->powershell" : "powershell->bash";
}
