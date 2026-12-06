#pragma once
#include <string>
#include <vector>

struct DirIndex {
    std::vector<std::string> paths;
};

std::vector<std::string> defaultScanRoots();

DirIndex loadDirIndex(const std::vector<std::string>& roots);

DirIndex rebuildDirIndex(const std::vector<std::string>& roots);

std::vector<std::string> findDirMatches(const DirIndex& index, const std::string& name,
                                        const std::string& cwd, bool& exact);
