#pragma once
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Direction.h"

struct Config {
    std::unordered_map<std::string, std::string> aliases;
    std::unordered_map<std::string, std::string> cdAliases;
    std::optional<Direction> direction;
    bool verbose = false;
    std::vector<std::string> indexRoots;
    std::string startDir;
    std::vector<std::string> scriptDirs;
    int notifyAfter = 30;
    int clearAfter = 0;
};

Config loadConfig();

std::string homeDirectory();

std::string normalizeConfigPath(const std::string& raw);

bool saveAlias(const std::string& name, const std::string& value);

bool removeAlias(const std::string& name);

bool saveStartDir(const std::string& dir);

bool saveScriptDir(const std::string& dir);

bool removeScriptDir(const std::string& dir);

bool saveCdAlias(const std::string& name, const std::string& target);

bool removeCdAlias(const std::string& name);
