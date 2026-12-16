#include "ScriptRunner.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <vector>
#include "Util.h"
using util::toLower;

namespace {

namespace fs = std::filesystem;

struct Launcher {
    const char* ext;
    const char* program;  // program that must be on PATH
    const char* prefix;   // what goes in front of the file
    bool windowsOnly;
};

const Launcher kLaunchers[] = {
    {".ps1", "pwsh", "pwsh -NoProfile -File", false},
    {".sh", "bash", "bash", false},
    {".bash", "bash", "bash", false},
    {".zsh", "zsh", "zsh", false},
    {".py", "python", "python", false},
    {".js", "node", "node", false},
    {".mjs", "node", "node", false},
    {".cjs", "node", "node", false},
    {".rb", "ruby", "ruby", false},
    {".php", "php", "php", false},
    {".pl", "perl", "perl", false},
    {".alb", "python", "python", false},  // albus: the prefix gets albus.py, see interpreterFor
    {".bat", "cmd", "cmd /c", true},
    {".cmd", "cmd", "cmd /c", true},
};

bool onPath(const std::string& prog, bool windows) {
    if (windows && prog == "cmd") return true;
    const char* p = std::getenv("PATH");
    if (!p) return false;
    std::string path = p;
    const char sep = windows ? ';' : ':';
    std::vector<std::string> exts = windows ? std::vector<std::string>{".exe", ".cmd", ".bat", ""}
                                            : std::vector<std::string>{""};
    std::error_code ec;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find(sep, start);
        if (end == std::string::npos) end = path.size();
        std::string d = path.substr(start, end - start);
        start = end + 1;
        if (d.empty()) continue;
        for (const auto& e : exts)
            if (fs::is_regular_file(fs::path(d) / (prog + e), ec)) return true;
    }
    return false;
}

// albus.py: ALBUS_HOME (folder or the file itself), then a few usual places.
std::string albusScript() {
    std::vector<fs::path> cands;
    if (const char* h = std::getenv("ALBUS_HOME")) {
        cands.push_back(fs::path(h) / "albus.py");
        cands.push_back(fs::path(h));
    }
    if (const char* home = std::getenv("USERPROFILE")) cands.push_back(fs::path(home) / "albus" / "albus.py");
    if (const char* home = std::getenv("HOME")) cands.push_back(fs::path(home) / "albus" / "albus.py");
    cands.push_back(fs::path("C:/Dev/coding-langs/albus/albus.py"));
    std::error_code ec;
    for (const auto& c : cands)
        if (fs::is_regular_file(c, ec)) return c.string();
    return "";
}

}  // namespace

std::string interpreterFor(const std::string& ext, bool hostIsWindows) {
    std::string e = toLower(ext);
    for (const auto& l : kLaunchers) {
        if (e != l.ext || (l.windowsOnly && !hostIsWindows)) continue;
        std::string prefix = l.prefix;
        if (!hostIsWindows && prefix == "python") prefix = "python3";
        if (e == ".alb") {
            std::string albus = albusScript();
            if (albus.empty()) return "";
            prefix += " \"" + albus + "\"";
        }
        return prefix;
    }
    return "";
}

std::optional<ScriptCall> scriptCallsIn(const std::string& line, const std::string& dir, bool hostIsWindows) {
    std::string cwd = dir;
    std::string out;
    std::string missing;
    bool changed = false;
    bool atStart = true;
    size_t i = 0;
    const size_t n = line.size();
    while (i < n) {
        char c = line[i];
        if (c == ' ' || c == '\t') { out += c; ++i; continue; }
        if (c == ';' || c == '|' || c == '&' || c == '(' || c == '{' || c == '\n') {
            out += c; ++i; atStart = true; continue;
        }
        if (c == ')' || c == '}') { out += c; ++i; continue; }
        // One word; quotes group, separators end it.
        size_t start = i;
        std::string word;
        char quote = 0;
        while (i < n) {
            char d = line[i];
            if (quote) {
                if (d == quote) quote = 0;
                else word += d;
            } else if (d == '"' || d == '\'') {
                quote = d;
            } else if (d == ' ' || d == '\t' || d == ';' || d == '|' || d == '&' || d == ')' || d == '}' || d == '\n') {
                break;
            } else {
                word += d;
            }
            ++i;
        }
        std::string raw = line.substr(start, i - start);
        if (!atStart) { out += raw; continue; }
        atStart = false;

        std::string lw = toLower(word);
        if (lw == "cd" || lw == "set-location" || lw == "sl") {
            // Remember the folder so "cd x && script.ps1" finds the file in x.
            size_t j = i;
            while (j < n && (line[j] == ' ' || line[j] == '\t')) ++j;
            size_t k = j;
            std::string target;
            char q = 0;
            while (k < n) {
                char d = line[k];
                if (q) { if (d == q) q = 0; else target += d; }
                else if (d == '"' || d == '\'') q = d;
                else if (d == ' ' || d == '\t' || d == ';' || d == '|' || d == '&' || d == ')') break;
                else target += d;
                ++k;
            }
            if (!target.empty()) {
                std::error_code ec;
                fs::path t(target);
                if (t.is_relative() && !cwd.empty()) t = fs::path(cwd) / t;
                if (fs::is_directory(t, ec)) cwd = t.string();
            }
            out += raw;
            continue;
        }

        size_t dot = word.find_last_of('.');
        size_t slash = word.find_last_of("/\\");
        if (word.find_first_of("$`") != std::string::npos || dot == std::string::npos ||
            (slash != std::string::npos && dot < slash) || dot + 1 == word.size()) {
            out += raw;
            continue;
        }
        std::string ext = toLower(word.substr(dot));
        const Launcher* hit = nullptr;
        for (const auto& l : kLaunchers)
            if (ext == l.ext && (!l.windowsOnly || hostIsWindows)) hit = &l;
        std::error_code ec;
        fs::path p(word);
        if (p.is_relative() && !cwd.empty()) p = fs::path(cwd) / p;
        if (!hit || !fs::is_regular_file(p, ec)) {
            out += raw;
            continue;
        }
        std::string prog = hit->program;
        if (prog == "python" && !hostIsWindows) prog = "python3";
        if (!onPath(prog, hostIsWindows) || (ext == ".alb" && albusScript().empty())) {
            if (missing.empty()) missing = ext == ".alb" ? "albus (set ALBUS_HOME)" : hit->program;
            out += raw;
            continue;
        }
        std::string quoted = word;
        if (quoted.find_first_of(" \t") != std::string::npos) quoted = "\"" + quoted + "\"";
        out += interpreterFor(ext, hostIsWindows) + " " + quoted;
        changed = true;
    }
    if (!missing.empty()) {
        ScriptCall miss;
        miss.interpreter = missing;
        miss.missing = true;
        return miss;
    }
    if (!changed) return std::nullopt;
    ScriptCall res;
    res.command = out;
    return res;
}

std::optional<ScriptCall> scriptCall(const std::string& line, const std::string& dir, bool hostIsWindows) {
    // Only a plain call: no pipes, redirects, chaining, substitutions.
    if (line.find_first_of("|;&<>`$()") != std::string::npos) return std::nullopt;

    // First word; a quoted path may contain spaces.
    std::string word, rest;
    if (!line.empty() && (line[0] == '"' || line[0] == '\'')) {
        size_t close = line.find(line[0], 1);
        if (close == std::string::npos) return std::nullopt;
        word = line.substr(1, close - 1);
        rest = line.substr(close + 1);
    } else {
        size_t sp = line.find_first_of(" \t");
        word = line.substr(0, sp);
        rest = sp == std::string::npos ? "" : line.substr(sp);
    }
    if (word.empty() || (!rest.empty() && rest[0] != ' ' && rest[0] != '\t')) return std::nullopt;

    size_t dot = word.find_last_of('.');
    size_t slash = word.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot + 1 == word.size())
        return std::nullopt;
    std::string ext = toLower(word.substr(dot));

    const Launcher* hit = nullptr;
    for (const auto& l : kLaunchers)
        if (ext == l.ext && (!l.windowsOnly || hostIsWindows)) hit = &l;
    if (!hit) return std::nullopt;

    // The file must really exist (an unknown word stays a normal command).
    std::error_code ec;
    fs::path p(word);
    if (p.is_relative() && !dir.empty()) p = fs::path(dir) / p;
    if (!fs::is_regular_file(p, ec)) return std::nullopt;

    ScriptCall out;
    out.interpreter = ext == ".alb" ? "albus (set ALBUS_HOME)" : hit->program;
    std::string prog = hit->program;
    if (prog == "python" && !hostIsWindows) prog = "python3";
    if (!onPath(prog, hostIsWindows) || (ext == ".alb" && albusScript().empty())) {
        out.missing = true;
        return out;
    }
    std::string quoted = word;
    if (quoted.find_first_of(" \t") != std::string::npos) quoted = "\"" + quoted + "\"";
    out.command = interpreterFor(ext, hostIsWindows) + " " + quoted + rest;
    return out;
}

std::optional<std::string> codeScriptLine(const std::string& line, const std::vector<std::string>& dirs,
                                          const std::string& cwd, bool hostIsWindows) {
    const size_t kw = 4;  // length of "exec"
    if (line.rfind("exec", 0) != 0 || line.size() < kw + 2 || (line[kw] != ' ' && line[kw] != '\t')) return std::nullopt;
    size_t i = line.find_first_not_of(" \t", kw);
    if (i == std::string::npos) return std::nullopt;

    std::string name, rest;
    if (line[i] == '"' || line[i] == '\'') {
        size_t close = line.find(line[i], i + 1);
        if (close == std::string::npos) return std::nullopt;
        name = line.substr(i + 1, close - i - 1);
        rest = line.substr(close + 1);
    } else {
        size_t sp = line.find_first_of(" \t", i);
        name = line.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
        rest = sp == std::string::npos ? "" : line.substr(sp);
    }
    // Options and bare dots are not script names.
    if (name.empty() || name[0] == '-' || name == "." || name == "..") return std::nullopt;
    if (!rest.empty() && rest[0] != ' ' && rest[0] != '\t') return std::nullopt;

    std::error_code ec;
    auto knownExt = [&](const std::string& ext) {
        for (const auto& l : kLaunchers)
            if (ext == l.ext && (!l.windowsOnly || hostIsWindows)) return true;
        return false;
    };
    size_t dot = name.find_last_of('.');
    size_t slash = name.find_last_of("/\\");
    bool hasExt = dot != std::string::npos && (slash == std::string::npos || dot > slash) && dot + 1 < name.size() &&
                  knownExt(toLower(name.substr(dot)));

    std::vector<fs::path> bases;
    fs::path np(name);
    if (np.is_absolute()) {
        bases.push_back(np);
    } else {
        for (const auto& d : dirs) bases.push_back(fs::path(d) / np);
        if (!cwd.empty()) bases.push_back(fs::path(cwd) / np);
    }
    for (const auto& b : bases) {
        std::vector<fs::path> cands;
        if (hasExt) {
            cands.push_back(b);
        } else {
            for (const auto& l : kLaunchers)
                if (!l.windowsOnly || hostIsWindows) cands.push_back(fs::path(b.string() + l.ext));
        }
        for (const auto& c : cands) {
            if (!fs::is_regular_file(c, ec)) continue;
            std::string full = c.string();
            if (full.find_first_of(" \t") != std::string::npos) full = "\"" + full + "\"";
            return full + rest;
        }
    }
    return std::nullopt;
}
