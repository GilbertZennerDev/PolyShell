#pragma once
#include <string>
#include <vector>

#include "Direction.h"

struct EnvironmentInfo {
    std::string osName;
    std::string distroId;
    std::string distroName;
    std::string packageManager;
    bool isWSL = false;

    std::vector<std::string> availableShells;

    std::string unixShell = "bash";

    Direction defaultDirection = Direction::BashToPowerShell;
};

inline std::string chooseUnixShell(const std::string& osName, const std::vector<std::string>& available) {
    if (osName == "macOS") {
        for (const auto& s : available) {
            if (s == "zsh") return "zsh";
        }
    }
    return "bash";
}

EnvironmentInfo detectEnvironment();

std::string describeEnvironment(const EnvironmentInfo& env);
