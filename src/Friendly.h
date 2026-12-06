#pragma once
#include <optional>
#include <string>
#include <vector>

std::optional<std::string> friendlyError(const std::string& output, const std::vector<std::string>& knownCommands);

std::vector<std::string> closestCommands(const std::string& name, const std::vector<std::string>& known);

std::string stripAnsi(const std::string& s);
