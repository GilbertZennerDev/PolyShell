#pragma once
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

inline std::string completeWord(const std::string& line, const std::string& cwd,
                                std::vector<std::string>* matches = nullptr) {
    namespace fs = std::filesystem;
    size_t ws = line.find_last_of(" \t");
    std::string head = ws == std::string::npos ? "" : line.substr(0, ws + 1);
    std::string word = ws == std::string::npos ? line : line.substr(ws + 1);
    if (word.empty()) return line;

    size_t sep = word.find_last_of("/\\");
    std::string dirPart = sep == std::string::npos ? "" : word.substr(0, sep + 1);
    std::string prefix = sep == std::string::npos ? word : word.substr(sep + 1);

    std::error_code ec;
    fs::path base = dirPart.empty() ? fs::path(cwd) : fs::path(dirPart);
    if (!base.is_absolute() && !dirPart.empty()) base = fs::path(cwd) / base;
    if (base.empty()) base = fs::current_path(ec);

    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::vector<std::string> names;
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::string n = it->path().filename().string();
        if (lower(n).rfind(lower(prefix), 0) != 0) continue;
        std::error_code e2;
        if (it->is_directory(e2)) n += "/";
        names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    if (matches) *matches = names;
    if (names.empty()) return line;

    std::string common = names[0];
    for (const auto& n : names) {
        size_t k = 0;
        while (k < common.size() && k < n.size() && lower(common.substr(k, 1)) == lower(n.substr(k, 1))) ++k;
        common.resize(k);
    }
    if (common.size() < prefix.size()) return line;
    return head + dirPart + common;
}
