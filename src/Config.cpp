#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>

namespace {

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

} // namespace

std::string normalizeConfigPath(const std::string& raw) {
    std::string p = trim(raw);
    if (p.size() >= 2 && p.front() == '"' && p.back() == '"') p = trim(p.substr(1, p.size() - 2));
    if (p.empty()) return p;
#if defined(_WIN32)
    // Sloppy drive forms: "C/dev/webapps" and "/c/dev/webapps" mean "C:/dev/webapps".
    if (p.size() >= 2 && std::isalpha(static_cast<unsigned char>(p[0])) && (p[1] == '/' || p[1] == '\\'))
        p = std::string(1, p[0]) + ":" + p.substr(1);
    else if (p.size() >= 3 && p[0] == '/' && std::isalpha(static_cast<unsigned char>(p[1])) && (p.size() == 2 || p[2] == '/'))
        p = std::string(1, p[1]) + ":" + p.substr(2);
#endif
    if (p[0] == '~' && (p.size() == 1 || p[1] == '/' || p[1] == '\\')) p = homeDirectory() + p.substr(1);
    while (p.size() > 1 && (p.back() == '/' || p.back() == '\\') && !(p.size() == 3 && p[1] == ':')) p.pop_back();
    return p;
}

std::string homeDirectory() {
#if defined(_WIN32)
    const char* home = std::getenv("USERPROFILE");
#else
    const char* home = std::getenv("HOME");
#endif
    return home ? std::string(home) : std::string();
}

Config loadConfig() {
    Config config;

    std::string home = homeDirectory();
    if (home.empty()) return config;

    std::ifstream file(home + "/.polyshellrc");
    if (!file) return config;

    std::string line;
    while (std::getline(file, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;

        if (line.rfind("alias ", 0) == 0) {
            std::string rest = trim(line.substr(6));
            auto eq = rest.find('=');
            if (eq == std::string::npos) continue;
            std::string name = trim(rest.substr(0, eq));
            std::string value = trim(rest.substr(eq + 1));
            if (!name.empty()) config.aliases[name] = value;
            continue;
        }

        if (line.rfind("cdalias ", 0) == 0) {
            std::string rest = trim(line.substr(8));
            auto eq = rest.find('=');
            if (eq == std::string::npos) continue;
            std::string name = trim(rest.substr(0, eq));
            std::string value = trim(rest.substr(eq + 1));
            if (!name.empty() && !value.empty()) config.cdAliases[name] = value;
            continue;
        }

        if (line.rfind("index_root=", 0) == 0) {
            // Case preserved deliberately: unlike the generic key=value
            // handling below, a filesystem path must not be lowercased.
            std::string path = normalizeConfigPath(line.substr(11));
            if (!path.empty()) config.indexRoots.push_back(path);
            continue;
        }

        if (line.rfind("script_dir=", 0) == 0) {
            std::string path = normalizeConfigPath(line.substr(11));
            if (!path.empty()) config.scriptDirs.push_back(path);
            continue;
        }

        if (line.rfind("start_dir=", 0) == 0) {
            config.startDir = normalizeConfigPath(line.substr(10));
            continue;
        }

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLower(trim(line.substr(0, eq)));
        std::string value = toLower(trim(line.substr(eq + 1)));

        if (key == "direction") {
            if (value == "bash") config.direction = Direction::PowerShellToBash;
            else if (value == "powershell" || value == "ps") config.direction = Direction::BashToPowerShell;
        } else if (key == "verbose") {
            config.verbose = (value == "true" || value == "1" || value == "yes");
        } else if (key == "notify_after") {
            if (!value.empty() && value.find_first_not_of("0123456789") == std::string::npos && value.size() < 6)
                config.notifyAfter = std::stoi(value);
        }
    }

    return config;
}

namespace {

// Rewrites ~/.polyshellrc without the alias lines for `name`; appends `line` when not empty.
bool rewriteAlias(const std::string& name, const std::string& line, bool* removed, const std::string& kw = "alias ") {
    std::string home = homeDirectory();
    if (home.empty()) return false;
    std::string path = home + "/.polyshellrc";

    std::vector<std::string> keep;
    bool found = false;
    {
        std::ifstream in(path);
        std::string l;
        while (std::getline(in, l)) {
            std::string t = trim(l);
            if (t.rfind(kw, 0) == 0) {
                std::string rest = trim(t.substr(kw.size()));
                auto eq = rest.find('=');
                if (eq != std::string::npos && trim(rest.substr(0, eq)) == name) { found = true; continue; }
            }
            keep.push_back(l);
        }
    }
    if (removed) *removed = found;
    if (line.empty() && !found) return true;
    if (!line.empty()) keep.push_back(line);

    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    for (const auto& l : keep) out << l << "\n";
    return static_cast<bool>(out);
}

} // namespace

bool saveAlias(const std::string& name, const std::string& value) {
    return rewriteAlias(name, "alias " + name + "=" + value, nullptr);
}

bool saveStartDir(const std::string& dir) {
    std::string home = homeDirectory();
    if (home.empty()) return false;
    std::string path = home + "/.polyshellrc";

    std::vector<std::string> keep;
    {
        std::ifstream in(path);
        std::string l;
        while (std::getline(in, l))
            if (trim(l).rfind("start_dir=", 0) != 0) keep.push_back(l);
    }
    if (!dir.empty()) keep.push_back("start_dir=" + dir);

    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    for (const auto& l : keep) out << l << "\n";
    return static_cast<bool>(out);
}

namespace {

// Rewrites ~/.polyshellrc without the script_dir= lines for `dir`; appends one for it when `add`.
bool rewriteScriptDir(const std::string& dir, bool add, bool* removed) {
    std::string home = homeDirectory();
    if (home.empty()) return false;
    std::string path = home + "/.polyshellrc";

    std::vector<std::string> keep;
    bool found = false;
    {
        std::ifstream in(path);
        std::string l;
        while (std::getline(in, l)) {
            std::string t = trim(l);
            if (t.rfind("script_dir=", 0) == 0 && normalizeConfigPath(t.substr(11)) == dir) { found = true; continue; }
            keep.push_back(l);
        }
    }
    if (removed) *removed = found;
    if (!add && !found) return true;
    if (add) keep.push_back("script_dir=" + dir);

    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    for (const auto& l : keep) out << l << "\n";
    return static_cast<bool>(out);
}

} // namespace

bool saveScriptDir(const std::string& dir) { return rewriteScriptDir(dir, true, nullptr); }

bool removeScriptDir(const std::string& dir) {
    bool removed = false;
    return rewriteScriptDir(dir, false, &removed) && removed;
}

bool removeAlias(const std::string& name) {
    bool removed = false;
    return rewriteAlias(name, "", &removed) && removed;
}

bool saveCdAlias(const std::string& name, const std::string& target) {
    return rewriteAlias(name, "cdalias " + name + "=" + target, nullptr, "cdalias ");
}

bool removeCdAlias(const std::string& name) {
    bool removed = false;
    return rewriteAlias(name, "", &removed, "cdalias ") && removed;
}
