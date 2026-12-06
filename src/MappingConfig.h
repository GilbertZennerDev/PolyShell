#pragma once
#include <string>
#include <unordered_map>

#include "Direction.h"

struct MappingConfig {
    std::unordered_map<std::string, std::string> bashToPowerShell;
    std::unordered_map<std::string, std::string> powerShellToBash;
};

MappingConfig loadMappingConfig();

bool parseMappingFile(const std::string& path, MappingConfig& out);
