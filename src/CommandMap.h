#pragma once
#include <string>
#include <vector>

#include "Direction.h"
#include "MappingConfig.h"

void setExternalMappings(const MappingConfig& config);
void setPackageTarget(const std::string& target);

std::string translateSimpleCommand(const std::string& name, const std::vector<std::string>& args,
                                    Direction dir);

std::vector<std::string> knownCommands(Direction dir);
