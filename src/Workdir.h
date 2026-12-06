#pragma once
#include <string>
#include <vector>

namespace workdir {

std::string gitBranch(const std::string& dir);

std::vector<std::string> loadRecent(const std::string& file);
void pushRecent(const std::string& file, const std::string& dir, size_t keep = 15);

std::string titleText(const std::string& raw);

}
