#include "Workdir.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

std::string firstLine(const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

bool sameDir(const std::string& a, const std::string& b) {
#if defined(_WIN32)
    auto norm = [](std::string s) {
        for (char& c : s) if (c == '/') c = '\\';
        while (s.size() > 3 && s.back() == '\\') s.pop_back();
        return lower(s);
    };
    return norm(a) == norm(b);
#else
    return a == b;
#endif
}

} // namespace

namespace workdir {

std::string gitBranch(const std::string& dir) {
    if (dir.empty()) return "";
    std::error_code ec;
    fs::path p = fs::absolute(dir, ec);
    if (ec) return "";
    for (int depth = 0; depth < 40; ++depth) {
        fs::path dot = p / ".git";
        fs::path head;
        if (fs::is_directory(dot, ec)) {
            head = dot / "HEAD";
        } else if (fs::is_regular_file(dot, ec)) {
            // Worktree or submodule: ".git" is a file saying "gitdir: <path>".
            std::string l = firstLine(dot);
            if (l.rfind("gitdir:", 0) == 0) {
                size_t s = l.find_first_not_of(' ', 7);
                if (s != std::string::npos) {
                    fs::path g = fs::path(l.substr(s));
                    if (g.is_relative()) g = p / g;
                    head = g / "HEAD";
                }
            }
        }
        if (!head.empty()) {
            std::string l = firstLine(head);
            const std::string ref = "ref: refs/heads/";
            if (l.rfind(ref, 0) == 0) return l.substr(ref.size());
            if (l.rfind("ref: ", 0) == 0) return l.substr(5);
            return l.size() >= 7 ? l.substr(0, 7) : l;
        }
        fs::path parent = p.parent_path();
        if (parent == p || parent.empty()) break;
        p = parent;
    }
    return "";
}

std::vector<std::string> loadRecent(const std::string& file) {
    std::vector<std::string> out;
    std::ifstream in(file);
    std::string l;
    while (std::getline(in, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
        if (!l.empty()) out.push_back(l);
    }
    return out;
}

void pushRecent(const std::string& file, const std::string& dir, size_t keep) {
    if (dir.empty()) return;
    std::vector<std::string> all = loadRecent(file);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string& d) { return sameDir(d, dir); }), all.end());
    all.insert(all.begin(), dir);
    if (all.size() > keep) all.resize(keep);
    std::ofstream out(file, std::ios::trunc);
    for (const auto& d : all) out << d << "\n";
}

std::string titleText(const std::string& raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (c < 0x20 || c == 0x7f) continue;
        out += static_cast<char>(c);
    }
    if (out.size() > 80) out = out.substr(0, 77) + "...";
    return out;
}

} // namespace workdir
