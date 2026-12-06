#pragma once
#include <string>
#include <vector>

bool isCrossPlatformCommand(const std::string& name);

std::vector<std::string> crossPlatformCommands();
