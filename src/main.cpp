#include <deque>

#include "CommandMap.h"
#include "Config.h"
#include "Direction.h"
#include "DirIndex.h"
#include "Environment.h"
#include "CommandClean.h"
#include "CommandCompiler.h"
#include "Friendly.h"
#include "LangGuide.h"
#include "LineEditor.h"
#include "Phrases.h"
#include "ScriptRunner.h"
#include "ShellBackend.h"
#include "SyntaxDetect.h"
#include "Theme.h"
#include "UpdateCheck.h"
#include "Translator.h"
#include "TypeAhead.h"
#include "Jobs.h"
#include "Next.h"
#include "Tools.h"
#include "NewWindow.h"
#include "Explain.h"
#include "Explainer.h"
#include "Workdir.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <thread>
#include <unordered_set>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <filesystem>
#include <functional>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "Util.h"
using util::trimBlanks;
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

struct CliOptions {
    std::optional<Direction> directionOverride;
    bool forceAuto = false;
    bool dryRun = false;
    bool verbose = false;
    std::string startDir;  // --cwd=DIR: used by "new" so the copy opens in the same folder
    bool once = false;     // --once=LINE: run one line quietly (the window uses it for PolyShell's own commands)
    std::string onceLine;
    std::string onceCwdFile;  // --once-cwd=FILE: the folder after the line is written there
};

CliOptions parseArgs(int argc, char** argv) {
    CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--to=powershell" || arg == "--to=ps") opts.directionOverride = Direction::BashToPowerShell;
        else if (arg == "--to=bash" || arg == "--to=sh") opts.directionOverride = Direction::PowerShellToBash;
        else if (arg == "--auto") opts.forceAuto = true;
        else if (arg == "--dry-run") opts.dryRun = true;
        else if (arg == "--verbose" || arg == "-v") opts.verbose = true;
        else if (arg.rfind("--cwd=", 0) == 0) opts.startDir = arg.substr(6);
        else if (arg.rfind("--once=", 0) == 0) { opts.once = true; opts.onceLine = arg.substr(7); }
        else if (arg.rfind("--once-cwd=", 0) == 0) opts.onceCwdFile = arg.substr(11);
    }
    return opts;
}

// Translated commands that failed in the real shell are noted in ~/.polyshell_unknown.log
// (tab separated: time, typed, translated, first error line). It never leaves the machine;
// it shows which commands or flags PolyShell still translates badly.
std::string failureLogPath() {
    return homeDirectory().empty() ? "" : homeDirectory() + "/.polyshell_unknown.log";
}

void appendLog(const std::string& typed, const std::string& translated, const std::string& error) {
    std::string path = failureLogPath();
    if (path.empty()) return;
    std::time_t now = std::time(nullptr);
    char stamp[32] = "";
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M", std::localtime(&now));
    auto oneLine = [](std::string s) {
        for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return s;
    };
    std::ofstream out(path, std::ios::app);
    if (out) out << stamp << '\t' << oneLine(typed) << '\t' << oneLine(translated) << '\t' << oneLine(error) << '\n';
}

void logFailure(const std::string& typed, const std::string& translated, const std::string& error) {
    // Only gaps in PolyShell (unknown flag / command), not typos like a missing file.
    std::string low = error;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    bool gap = false;
    for (const char* key : {"a parameter cannot be found", "kein parameter gefunden", "is not recognized as",
                            "nicht als name", "invalid option", "unrecognized option", "unknown option",
                            "illegal option", "ungültige option"})
        if (low.find(key) != std::string::npos) gap = true;
    if (gap) appendLog(typed, translated, error);
}

// Flags the Bash->PowerShell translation quietly drops. Only commands whose
// translator was read flag by flag are listed: `handled` are translated,
// `harmless` change nothing important (so they are not worth a log line).
// Long flags are matched whole; short flags letter by letter ("-lh").
struct FlagSpec {
    const char* cmd;
    const char* shortHandled;  // handled or harmless short letters
    const char* longOk;        // space separated handled/harmless long or single-dash words
};
const FlagSpec kFlagSpecs[] = {
    {"ls", "alRtSrhF1G", "--all --recursive --reverse --color --human-readable"},
    {"rm", "rRfvi", "--recursive --force --verbose"},
    {"cp", "rRvfipn", "--recursive --verbose"},
    {"mv", "vfinu", "--verbose"},
    {"mkdir", "pv", "--parents --verbose"},
    {"grep", "ivFolwcrREeHhsI", "--ignore-case --invert-match --fixed-strings --only-matching --files-with-matches --word-regexp --count --recursive --extended-regexp --color"},
    {"find", "", "-name -iname -type -maxdepth -mindepth -mtime -mmin -size -print"},
    {"head", "nq", ""},
    {"tail", "nf", "--follow"},
    {"wc", "lwcm", "--lines --words --bytes --chars"},
    {"sort", "run", "--reverse --unique --numeric-sort"},
    {"du", "hsdcxkm", "--human-readable --summarize --max-depth"},
    {"ln", "s", "--symbolic"},
    {"tee", "a", "--append"},
    {"echo", "n", ""},
    {"cut", "dfc", "--delimiter --fields --characters"},
};

std::vector<std::string> droppedFlags(const std::string& line) {
    std::vector<std::string> dropped;
    // Split into words, honouring quotes; a new segment starts after | ; & and ->.
    std::vector<std::string> words;
    std::string cur;
    char quote = 0;
    auto flush = [&] { if (!cur.empty()) { words.push_back(cur); cur.clear(); } };
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quote) { if (c == quote) quote = 0; else cur += c; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (std::isspace(static_cast<unsigned char>(c))) { flush(); continue; }
        if (c == '|' || c == ';' || c == '&' || (c == '-' && i + 1 < line.size() && line[i + 1] == '>' && cur.empty())) {
            flush();
            words.push_back("\x01");  // segment break
            if (c == '-') ++i;
            continue;
        }
        cur += c;
    }
    flush();

    const FlagSpec* spec = nullptr;
    bool atStart = true, afterDashDash = false;
    for (const auto& w : words) {
        if (w == "\x01") { atStart = true; spec = nullptr; afterDashDash = false; continue; }
        if (atStart) {
            atStart = false;
            for (const auto& s : kFlagSpecs) if (w == s.cmd) spec = &s;
            continue;
        }
        if (!spec || afterDashDash || w.size() < 2 || w[0] != '-') continue;
        if (w == "--") { afterDashDash = true; continue; }
        if (std::isdigit(static_cast<unsigned char>(w[1]))) continue;  // -5, -9 ...
        std::string longOk = std::string(" ") + spec->longOk + " ";
        if (longOk.find(" " + w + " ") != std::string::npos) continue;
        const std::string cmd = spec->cmd;
        if (w[1] == '-' || cmd == "find") { dropped.push_back(cmd + " " + w); continue; }
        const bool valueFlags = cmd == "head" || cmd == "tail" || cmd == "cut" || cmd == "du";
        for (size_t k = 1; k < w.size(); ++k) {
            if (std::isdigit(static_cast<unsigned char>(w[k]))) break;  // "-k2": the digits are a value
            if (!std::strchr(spec->shortHandled, w[k])) { dropped.push_back(cmd + " -" + w[k]); continue; }
            if (valueFlags && std::strchr("ndfc", w[k])) break;  // rest is the value ("-d,", "-n5")
        }
    }
    return dropped;
}

void printFailureLog() {
    std::ifstream in(failureLogPath());
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    if (lines.empty()) {
        std::cout << paint(Role::Dim, "Nothing logged yet. Failed translations are noted in " + failureLogPath()) << "\n";
        return;
    }
    size_t from = lines.size() > 20 ? lines.size() - 20 : 0;
    for (size_t i = from; i < lines.size(); ++i) {
        std::vector<std::string> f;
        std::stringstream ss(lines[i]);
        for (std::string part; std::getline(ss, part, '\t');) f.push_back(part);
        if (f.size() < 4) continue;
        std::cout << paint(Role::Dim, f[0]) << "  " << paint(Role::Typed, f[1]) << "  " << paint(Role::Dim, "\xE2\x86\xB3") << "  "
                  << paint(Role::Translated, f[2]) << "\n    " << paint(Role::Dim, f[3]) << "\n";
    }
}

// Expands a leading alias (as configured in ~/.polyshellrc) if the line's
// first word matches one exactly. Only the first word is considered, same
// as a shell alias.
std::string expandAlias(const std::string& line, const std::unordered_map<std::string, std::string>& aliases) {
    size_t spacePos = line.find(' ');
    std::string firstWord = spacePos == std::string::npos ? line : line.substr(0, spacePos);
    auto it = aliases.find(firstWord);
    if (it == aliases.end()) return line;
    // An alias that points to a folder jumps there: `sign` -> cd "c:\dev\_tools\sign".
    std::error_code ec;
    if (spacePos == std::string::npos && std::filesystem::is_directory(it->second, ec))
        return "cd \"" + it->second + "\"";
    return spacePos == std::string::npos ? it->second : it->second + line.substr(spacePos);
}

// `alias` (list), `alias name=value` (set + save to ~/.polyshellrc), `unalias name`.
// Handled by PolyShell itself so aliases survive restarts and work for folders too.
// Returns true when the line was an alias command.
bool handleAliasCommand(const std::string& line, std::unordered_map<std::string, std::string>& aliases) {
    if (line == "alias") {
        std::vector<std::string> names;
        for (const auto& kv : aliases) names.push_back(kv.first);
        std::sort(names.begin(), names.end());
        for (const auto& n : names) std::cout << "alias " << n << "=" << aliases[n] << "\n";
        return true;
    }
    if (line.rfind("unalias ", 0) == 0) {
        std::string name = trimBlanks(line.substr(8));
        bool had = aliases.erase(name) > 0;
        bool saved = removeAlias(name);
        if (!had && !saved) std::cout << "polyshell: no alias '" << name << "'\n";
        else std::cout << "polyshell: alias '" << name << "' removed\n";
        return true;
    }
    if (line.rfind("alias ", 0) != 0) return false;
    std::string rest = trimBlanks(line.substr(6));
    auto eq = rest.find('=');
    if (eq == std::string::npos || eq == 0) return false;  // let the shell show/handle other forms
    std::string name = trimBlanks(rest.substr(0, eq));
    std::string value = trimBlanks(rest.substr(eq + 1));
    if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
        value = value.substr(1, value.size() - 2);
    if (name.empty() || value.empty() || name.find_first_of(" \t") != std::string::npos) return false;
    aliases[name] = value;
    if (saveAlias(name, value)) std::cout << "polyshell: alias " << name << " = " << value << " (saved)\n";
    else std::cout << "polyshell: alias " << name << " = " << value << " (not saved: ~/.polyshellrc not writable)\n";
    return true;
}

void enableAnsiOnWindows() {
#if defined(_WIN32)
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#endif
}

// Ctrl+C does not kill PolyShell itself: it only flags the running command,
// and ShellBackend::run() then ends the backend shell with everything it started
// (the backend has its own hidden console, so it never sees the Ctrl+C).
void installSignalIgnore() {
#if defined(_WIN32)
    SetConsoleCtrlHandler(
        [](DWORD ctrlType) -> BOOL {
            if (ctrlType != CTRL_C_EVENT) return FALSE;
            // Only a real Ctrl+C keystroke counts; a signal from another process is swallowed and logged.
            bool keys = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState('C') & 0x8000);
            if (!keys) {
                char tmp[MAX_PATH];
                if (GetTempPathA(MAX_PATH, tmp)) {
                    std::ofstream log(std::string(tmp) + "polyshell-ctrlc.log", std::ios::app);
                    log << GetTickCount64() << " ignored CTRL_C_EVENT without Ctrl+C keys held\n";
                }
                return TRUE;
            }
            gInterruptRequested = true;  // ShellBackend::run() ends the running command
            return TRUE;
        }, TRUE);
#else
    struct sigaction sa {};
    sa.sa_handler = [](int) { gInterruptRequested = true; };
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;  // no SA_RESTART: a blocked read() must return
    sigaction(SIGINT, &sa, nullptr);
#endif
}

std::vector<std::string> splitWords(const std::string& line) {
    std::vector<std::string> words;
    std::istringstream iss(line);
    std::string w;
    while (iss >> w) words.push_back(w);
    return words;
}

// Like splitWords, but "double quoted" or 'single quoted' parts stay together (paths with spaces).
std::vector<std::string> splitQuoted(const std::string& line) {
    std::vector<std::string> words;
    std::string cur;
    char quote = 0;
    bool has = false;
    for (char c : line) {
        if (quote) {
            if (c == quote) quote = 0; else cur += c;
        } else if (c == '"' || c == '\'') {
            quote = c; has = true;
        } else if (std::isspace(static_cast<unsigned char>(c))) {
            if (has || !cur.empty()) words.push_back(cur);
            cur.clear(); has = false;
        } else {
            cur += c;
        }
    }
    if (has || !cur.empty()) words.push_back(cur);
    return words;
}

// True for a bare folder name that should be looked up in the index rather
// than passed straight through: no path separators, and not one of the
// forms a real shell already understands ("..", "~", "C:", "-").
bool looksLikeBareName(const std::string& target) {
    if (target.empty()) return false;
    if (target.find('/') != std::string::npos || target.find('\\') != std::string::npos) return false;
    if (target == "." || target == ".." || target == "~" || target == "-") return false;
    if (target.size() >= 2 && target[1] == ':') return false; // drive letter, e.g. "C:"
    return true;
}

// Runs a hidden command through the backend to resync PolyShell's notion of
// the current directory after a `cd`, since the backend process (not
// PolyShell itself) is the one that actually changed directory.
std::string queryCwd(ShellBackend& backend, Direction dir) {
    std::string cmd = dir == Direction::BashToPowerShell ? "(Get-Location).Path" : "pwd";
    std::string out = backend.run(cmd);
    size_t end = out.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) return "";
    return out.substr(0, end + 1);
}

// Accepts sloppy drive paths in `cd`: "c,dev", "c:dev" and "c,dev,tools" all
// mean "C:\dev" ("C:\dev\tools"). Only a single drive letter followed by ','
// or ':' and a name that isn't already a proper path is rewritten, so real
// paths ("C:\dev", "c:/dev", "c:") and bare folder names pass through.
// Windows hosts only; `posixStyle` yields "/c/dev" for a bash backend.
std::string normalizeDrivePath(const std::string& line, bool hostIsWindows, bool posixStyle) {
    if (!hostIsWindows) return line;
    std::vector<std::string> words = splitWords(line);
    if (words.size() != 2 || words[0] != "cd") return line;

    const std::string& t = words[1];
    if (t.size() < 3 || !std::isalpha(static_cast<unsigned char>(t[0])) || (t[1] != ',' && t[1] != ':')) return line;
    if (t.find_first_of("\\/\"'") != std::string::npos) return line;

    std::string rest = t.substr(2);
    for (char& c : rest) if (c == ',') c = posixStyle ? '/' : '\\';
    char drive = static_cast<char>(posixStyle ? std::tolower(static_cast<unsigned char>(t[0]))
                                              : std::toupper(static_cast<unsigned char>(t[0])));
    std::string path = posixStyle ? std::string("/") + drive + "/" + rest
                                  : std::string(1, drive) + ":\\" + rest;
    return "cd \"" + path + "\"";
}

// Space shorthand for paths, anywhere in a line: "c dev" means "C:\dev",
// "e webapps polyshell" means "E:\webapps\polyshell" (a single drive letter,
// then folder names). Real folder names may contain dashes ("my-own-vms"), so
// "c dev my own vms" works as well: a run of words is only rewritten when the
// result exists on disk, longest run first. Script names with dashes
// ("gen-image.ps1") are never touched. Windows hosts only.
std::string resolveDashPath(const std::filesystem::path& base, const std::vector<std::string>& parts, size_t from) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (size_t to = parts.size(); to > from; --to) {
        std::string name = parts[from];
        for (size_t k = from + 1; k < to; ++k) name += "-" + parts[k];
        fs::path next = base / name;
        if (!fs::exists(next, ec)) continue;
        if (to == parts.size()) return next.string();
        if (fs::is_directory(next, ec)) {
            std::string r = resolveDashPath(next, parts, to);
            if (!r.empty()) return r;
        }
    }
    return "";
}

std::string expandDashPaths(const std::string& line, bool hostIsWindows, bool posixStyle) {
    if (!hostIsWindows) return line;
    namespace fs = std::filesystem;
    std::error_code ec;
    // Split into words and the white space between them.
    std::vector<std::string> tok;
    for (size_t i = 0; i < line.size();) {
        bool sp = std::isspace(static_cast<unsigned char>(line[i])) != 0;
        size_t j = i;
        while (j < line.size() && (std::isspace(static_cast<unsigned char>(line[j])) != 0) == sp) ++j;
        tok.push_back(line.substr(i, j - i));
        i = j;
    }
    auto isSpace = [](const std::string& t) { return std::isspace(static_cast<unsigned char>(t[0])) != 0; };
    auto plainName = [](const std::string& w) {
        return w[0] != '-' && w.find_first_of("\\/:\"'|;&<>$`(){}*?,") == std::string::npos;
    };
    std::string out;
    bool changedAny = false;
    for (size_t t = 0; t < tok.size(); ++t) {
        const std::string& w = tok[t];
        if (isSpace(w) || w.size() != 1 || !std::isalpha(static_cast<unsigned char>(w[0]))) { out += w; continue; }
        char drive = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
        std::string root = std::string(1, drive) + ":\\";
        // Folder words that follow, each separated by white space.
        std::vector<std::string> words;
        std::vector<size_t> lastTok;  // token index of each collected word
        for (size_t k = t + 2; k < tok.size(); k += 2) {
            if (isSpace(tok[k]) || !plainName(tok[k])) break;
            words.push_back(tok[k]);
            lastTok.push_back(k);
        }
        std::string r;
        size_t used = 0;
        if (!words.empty() && fs::exists(root, ec)) {
            for (size_t n = words.size(); n >= 1 && r.empty(); --n) {
                std::vector<std::string> parts(words.begin(), words.begin() + n);
                r = resolveDashPath(fs::path(root), parts, 0);
                if (!r.empty()) used = n;
            }
        }
        if (r.empty()) { out += w; continue; }
        if (posixStyle) {
            for (char& c : r) if (c == '\\') c = '/';
            r = "/" + std::string(1, static_cast<char>(std::tolower(static_cast<unsigned char>(drive)))) + r.substr(2);
        }
        if (r.find(' ') != std::string::npos) r = "\"" + r + "\"";
        out += r;
        changedAny = true;
        t = lastTok[used - 1];
    }
    return changedAny ? out : line;
}

// `go ...` is a full alias of `cd ...` (names, "-", "..", paths, drive shorthand,
// --reindex, --alias ...). Real Go toolchain calls (`go build`, `go run` ...) and
// other flags (`go -h`) are left alone.
std::string goToCd(const std::string& line) {
    size_t s = line.find_first_not_of(" 	");
    if (s == std::string::npos || line.compare(s, 2, "go") != 0) return line;
    if (line.size() > s + 2 && line[s + 2] != ' ' && line[s + 2] != '	') return line;
    std::string rest = line.size() > s + 2 ? line.substr(s + 2) : "";
    size_t a = rest.find_first_not_of(" 	");
    if (a == std::string::npos) return line;  // bare `go` has its own handling
    std::vector<std::string> words = splitWords(rest);
    const std::string& first = words[0];
    static const std::unordered_set<std::string> goTools = {
        "build", "run", "test", "mod", "get", "install", "fmt", "vet", "version", "env", "help", "clean",
        "generate", "list", "tool", "work", "doc", "fix", "bug"};
    if (goTools.count(first)) return line;
    if (first[0] == '-' && first != "-" && first != "--reindex" && first != "--alias" && first != "--unalias") return line;
    return "cd " + rest.substr(a);
}

// Rewrites a bare `cd NAME` into `cd "<resolved path>"` when NAME isn't a
// real subdirectory of `currentDir`, using the whole-file-system folder index.
// One match is taken directly; several are listed and the user picks one by
// number. Returns the (possibly unmodified) line, or "" when nothing is left
// to run. `index`/`indexReady` are populated on first use (a one-time full
// scan) so startup stays fast.
std::string applySmartCd(const std::string& line, const std::string& currentDir,
                          const std::vector<std::string>& indexRoots, bool configuredRoots, DirIndex& index,
                          bool& indexReady, LineEditor& editor,
                          std::unordered_map<std::string, std::string>& cdAliases) {
    std::vector<std::string> words = splitWords(line);
    if (words.empty() || words[0] != "cd") return line;

    if (words.size() == 2 && words[1] == "--reindex") {
        std::cout << "polyshell: scanning the file system...\n";
        index = rebuildDirIndex(indexRoots);
        indexReady = true;
        std::cout << "polyshell: reindexed " << index.paths.size() << " folders\n";
        return "";
    }

    // cd --alias [NAME [TARGET]] | cd --unalias NAME: short names for folders, saved for all sessions.
    if (words.size() >= 2 && words[1] == "--alias") {
        if (words.size() == 2) {
            if (cdAliases.empty()) std::cout << "polyshell: no cd aliases yet. Try: cd --alias 1 avs*modern\n";
            std::vector<std::string> names;
            for (const auto& kv : cdAliases) names.push_back(kv.first);
            std::sort(names.begin(), names.end());
            for (const auto& n : names) std::cout << "  cd " << n << "  ->  " << cdAliases[n] << "\n";
            return "";
        }
        const std::string& an = words[2];
        if (!looksLikeBareName(an) || an.find_first_of("*?=\"") != std::string::npos || an.rfind("--", 0) == 0) {
            std::cout << "polyshell: alias name must be a plain word like 1 or work\n";
            return "";
        }
        std::string target;
        for (size_t i = 3; i < words.size(); ++i) target += (i > 3 ? " " : "") + words[i];
        if (target.empty()) target = currentDir;
        if (target.size() >= 2 && target.front() == '"' && target.back() == '"') target = target.substr(1, target.size() - 2);
        if (target.empty()) { std::cout << "polyshell: no folder to save\n"; return ""; }
        cdAliases[an] = target;
        std::cout << "polyshell: cd " << an << "  ->  " << target
                  << (saveCdAlias(an, target) ? " (saved)" : " (not saved: ~/.polyshellrc not writable)") << "\n";
        return "";
    }
    if (words.size() == 3 && words[1] == "--unalias") {
        bool had = cdAliases.erase(words[2]) > 0;
        bool saved = removeCdAlias(words[2]);
        std::cout << (had || saved ? "polyshell: cd alias '" + words[2] + "' removed" : "polyshell: no cd alias '" + words[2] + "'") << "\n";
        return "";
    }

    if (words.size() == 2) {
        auto al = cdAliases.find(words[1]);
        if (al != cdAliases.end()) {
            if (!looksLikeBareName(al->second)) return "cd \"" + al->second + "\"";
            words[1] = al->second;  // a name or a pattern like avs*modern: search it below
        }
    }

    if (words.size() != 2 || !looksLikeBareName(words[1])) return line;

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path candidate = currentDir.empty() ? fs::path(words[1]) : fs::path(currentDir) / words[1];
    if (fs::exists(candidate, ec) && fs::is_directory(candidate, ec)) return line;

    if (!indexReady) {
        index = loadDirIndex(indexRoots);
        if (index.paths.empty()) {
            std::cout << "polyshell: first use - scanning " << (configuredRoots ? "your index_root folders" : "the default work folders");
            for (const auto& r : indexRoots) std::cout << " " << r;
            std::cout << " once so any folder can be found by name (this can take a minute)...\n";
            index = rebuildDirIndex(indexRoots);
        }
        indexReady = true;
    }

    bool exact = true;
    std::vector<std::string> matches = findDirMatches(index, words[1], currentDir, exact);
    if (matches.empty()) {
        std::cout << "polyshell: no folder named '" << words[1] << "' found (new folder? run 'cd --reindex')\n";
        return "";
    }

    std::string chosen;
    if (matches.size() == 1 && exact) {
        chosen = matches[0];
    } else {
        const size_t kShown = 20;
        std::cout << (exact ? "polyshell: " + std::to_string(matches.size()) + " folders named '" + words[1] + "':\n"
                            : "polyshell: no folder named '" + words[1] + "', but " + std::to_string(matches.size()) +
                                  " folder(s) containing it:\n");
        for (size_t i = 0; i < matches.size() && i < kShown; ++i) std::cout << "  " << (i + 1) << ") " << matches[i] << "\n";
        if (matches.size() > kShown) std::cout << "  ... and " << (matches.size() - kShown) << " more (use a longer path to narrow down)\n";

        std::optional<std::string> pick = editor.readLine("number (Enter = cancel)> ");
        if (!pick) return "";
        std::string p = trimBlanks(*pick);
        if (p.empty() || p.find_first_not_of("0123456789") != std::string::npos) return "";
        size_t n = std::stoul(p);
        if (n < 1 || n > std::min(matches.size(), kShown)) return "";
        chosen = matches[n - 1];
    }

    if (!fs::is_directory(chosen, ec)) {
        std::cout << "polyshell: '" << chosen << "' no longer exists (run 'cd --reindex')\n";
        return "";
    }
    return "cd \"" + chosen + "\"";
}

// Plain-language tour: shows each step in 3 lines (what you type, what
// PolyShell turns it into, what comes out). Uses its own folder and removes it.
// Prints text character by character, like a chat reply being typed, so a
// guided tour is easy to follow. Escape sequences (colours) are written at
// once. Falls back to instant output when stdout is not a terminal or when
// POLYSHELL_NO_ANIM is set. Types out when the temporary is destroyed.
bool animationEnabled() {
    if (!envVar("POLYSHELL_NO_ANIM").empty()) return false;
    if (!envVar("POLYSHELL_ANIM").empty()) return true; // force on (for testing)
    return stdoutIsTerminal();
}

void typeOut(const std::string& text) {
    if (!animationEnabled()) {
        std::cout << text << std::flush;
        return;
    }
    int sinceSleep = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\x1b') { // copy the whole escape sequence without delay
            size_t j = i + 1;
            if (j < text.size() && text[j] == '[') {
                ++j;
                while (j < text.size() && !std::isalpha(static_cast<unsigned char>(text[j]))) ++j;
            }
            if (j >= text.size()) j = text.size() - 1;
            std::cout << text.substr(i, j - i + 1) << std::flush;
            i = j;
            continue;
        }
        std::cout << c << std::flush;
        // Windows sleeps ~15 ms at minimum, so pause only every 3rd character.
        if (c == '\n') std::this_thread::sleep_for(std::chrono::milliseconds(60));
        else if (++sinceSleep % 3 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

struct Typer {
    std::ostringstream buf;
    template <typename T> Typer& operator<<(const T& v) { buf << v; return *this; }
    ~Typer() { typeOut(buf.str()); }
};

void runDemo(ShellBackend& backend, bool hostIsWindows, bool dryRun) {
    struct Step { const char* typed; const char* why; };
    const Step steps[] = {
        {"make folder polyshell-demo", "A plain sentence. PolyShell turns it into a real command."},
        {"echo \"Hallo von PolyShell\" > polyshell-demo/hallo.txt", "A Bash command. On Windows PolyShell translates it to PowerShell."},
        {"list files in polyshell-demo", "Another sentence: show what is in the folder."},
        {"read polyshell-demo/hallo.txt", "Show the content of the file."},
        {"grep Hallo polyshell-demo/hallo.txt", "Search for a word. Bash 'grep' becomes PowerShell 'Select-String'."},
        {"wc -l polyshell-demo/hallo.txt", "Count the lines of the file."},
        {"delete polyshell-demo", "Clean up: the demo folder is removed again."},
    };
    int n = 0;
    Typer() << "\n" << gradient("=== PolyShell demo ===")
              << "\nSeven small steps. Nothing outside the folder 'polyshell-demo' is touched.\n";
    for (const auto& s : steps) {
        ++n;
        std::string line = s.typed;
        if (auto phrase = phraseToBash(line)) line = *phrase;
        std::optional<Direction> dir = planTranslation(Syntax::Bash, hostIsWindows);
        std::string translated = dir ? translateLine(line, *dir) : line;
        Typer() << "\n" << paint(Role::Accent, "Step " + std::to_string(n) + "/7") << "  " << s.why << "\n"
                  << "  you type:       " << paint(Role::Typed, s.typed) << "\n"
                  << "  PolyShell runs: " << paint(Role::Translated, translated) << "\n";
        if (dryRun) continue;
        std::string output = backend.run(translated);
        if (!output.empty()) {
            Typer() << "  " << paint(Role::Dim, "result:") << "\n" << output;
            if (output.back() != '\n') Typer() << '\n';
        }
    }
    Typer() << "\n" << paint(Role::Ok, "That's it.") << " Type 'help' to have any feature explained (or done by a wizard), 'help words' for all sentences.\n\n";
}

bool toolOnPath(const std::string& name) {
#if defined(_WIN32)
    std::string cmd = "where " + name + " >nul 2>nul";
#else
    std::string cmd = "command -v " + name + " >/dev/null 2>&1";
#endif
    return std::system(cmd.c_str()) == 0;
}

// Everyday workloads (generated from tests/workload/*-day.txt by tools/gen-workloads.ps1).
struct WorkloadDef {
    const char* name;
    const char* title;
    std::vector<const char*> steps;
};

const std::vector<WorkloadDef>& workloads() {
    static const std::vector<WorkloadDef> list = {
#include "WorkloadData.inc"
    };
    return list;
}

void printWorkloadList() {
    Typer() << "\n" << paint(Role::Accent, "Everyday workloads") << "  " << paint(Role::Dim, "(type: demo NAME)") << "\n";
    for (const auto& w : workloads()) {
        std::string name = w.name;
        name.resize(std::max<size_t>(name.size(), 11), ' ');
        Typer() << "  " << paint(Role::Typed, name) << " " << paint(Role::Dim, std::to_string(w.steps.size()) + " steps  ") << w.title << "\n";
    }
    Typer() << "  " << paint(Role::Dim, "Each one runs in its own temporary folder and cleans up afterwards.") << "\n\n";
}

// Runs one workload step by step in a throw-away folder: shows the Bash block,
// the PowerShell it became and the result. Steps whose tool is not installed
// (git, node, python...) are skipped, and the old working folder is restored.
// mode: 0 = plain run, 1 = "play" (everything typed out char by char, every phase named),
// 2 = "step" (like play, and waits for Enter before each step; 'q' stops).
void runWorkloadDemo(ShellBackend& backend, bool hostIsWindows, bool dryRun, const std::string& name, int mode,
                     const std::function<std::optional<std::string>(const std::string&)>& ask) {
    const WorkloadDef* wl = nullptr;
    for (const auto& w : workloads()) if (name == w.name) wl = &w;
    if (!wl) {
        std::cout << "polyshell: no workload '" << name << "'.\n";
        printWorkloadList();
        return;
    }
    std::optional<Direction> dir = planTranslation(Syntax::Bash, hostIsWindows);
    Direction queryDir = dir ? *dir : Direction::PowerShellToBash;

    std::filesystem::path dir0 = std::filesystem::temp_directory_path() / ("polyshell-demo-" + name);
    std::string origin;
    if (!dryRun) {
        origin = queryCwd(backend, queryDir);
        std::error_code ec;
        std::filesystem::remove_all(dir0, ec);
        std::filesystem::create_directories(dir0, ec);
        backend.run("cd \"" + dir0.string() + "\"");
    }
    std::cout << "\n" << gradient(std::string("=== PolyShell demo: ") + wl->name + " ===") << "\n" << wl->title << "\n";
    std::cout << (dryRun ? "Dry run: nothing is executed.\n" : "Runs in a temporary folder that is removed at the end.\n");

    const bool show = mode > 0;
    auto pause = [&](int ms) { if (show && animationEnabled()) std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    std::unordered_map<std::string, bool> toolFound;
    int n = 0, skipped = 0, total = static_cast<int>(wl->steps.size());
    for (const char* stepText : wl->steps) {
        ++n;
        std::string block = stepText;
        std::string line = trimBlanks(joinBashBlock(block));
        std::string tool = line.substr(0, line.find(' '));
        bool needsTool = tool == "git" || tool == "node" || tool == "npm" || tool == "python" || tool == "python3";
        bool missing = false;
        if (needsTool && !dryRun) {
            auto it = toolFound.find(tool);
            if (it == toolFound.end()) it = toolFound.emplace(tool, toolOnPath(tool)).first;
            missing = !it->second;
        }
        std::string translated = dir ? translateLine(line, *dir) : line;
        if (mode == 2) {
            std::optional<std::string> key = ask("\n[Enter = step " + std::to_string(n) + "/" + std::to_string(total) + ", q = stop] ");
            if (!key || trimBlanks(*key) == "q") break;
        }
        std::cout << "\n" << paint(Role::Accent, "Step " + std::to_string(n) + "/" + std::to_string(total)) << "\n";
        if (show) { pause(300); Typer() << "  " << paint(Role::Dim, "1. you type (Bash):") << "\n"; }
        std::istringstream rows(block);
        for (std::string row; std::getline(rows, row);) {
            if (!row.empty() && row.back() == '\r') row.pop_back();
            if (show) Typer() << "  " << paint(Role::Typed, "$ " + row) << "\n";
            else std::cout << "  " << paint(Role::Typed, "$ " + row) << "\n";
        }
        if (show) {
            pause(500);
            Typer() << "  " << paint(Role::Dim, "2. PolyShell translates it to " + std::string("PowerShell:")) << "\n";
            Typer() << "  " << paint(Role::Dim, "↳") << " " << paint(Role::Translated, translated) << "\n";
            pause(500);
        } else {
            std::cout << "  " << paint(Role::Dim, "↳") << " " << paint(Role::Translated, translated) << "\n";
        }
        if (dryRun) continue;
        if (missing) {
            ++skipped;
            std::cout << "  " << paint(Role::Dim, "skipped: '" + tool + "' is not installed") << "\n";
            continue;
        }
        if (show) Typer() << "  " << paint(Role::Dim, "3. the shell runs it:") << "\n";
        std::string output = backend.run(translated);
        output.erase(std::remove(output.begin(), output.end(), '\r'), output.end());
        if (output.empty() && show) Typer() << "  " << paint(Role::Dim, "(no output)") << "\n";
        if (!output.empty()) {
            if (output.back() != '\n') output += '\n';
            if (show) {
                std::istringstream outRows(output);
                for (std::string row; std::getline(outRows, row);) { pause(120); Typer() << row << "\n"; }
            } else {
                std::cout << output;
            }
        }
        pause(700);
    }
    if (!dryRun) {
        backend.run("cd \"" + (origin.empty() ? std::filesystem::temp_directory_path().string() : origin) + "\"");
        std::error_code ec;
        std::filesystem::remove_all(dir0, ec);
    }
    std::cout << "\n" << paint(Role::Ok, "Done.") << " " << total << " steps" << (skipped ? ", " + std::to_string(skipped) + " skipped" : std::string())
              << ". Other workloads: demo list\n\n";
}

void printIdeas() {
    const char* ideas[] = {
        "Try (type these):",
        "  ls -la                          -> Bash, runs on Windows too",
        "  Get-ChildItem                   -> PowerShell, runs on Linux/Mac too",
        "  list files   where am i         -> plain sentences (help words = all of them)",
        "  go NAME   (or cd NAME)          -> jumps to the folder by name (see index_root= / start_dir=)",
        "  cd -   /   go                   -> back to the previous folder   /   pick from recent folders",
        "",
        "Keys:",
        "  Ctrl+R       -> search the history (Ctrl+R again = older match, Enter = take it, Esc = cancel)",
        "  Ctrl+Backspace / Ctrl+Delete   -> delete word left / right      Ctrl+W/U/K -> word / to start / to end",
        "",
        "Commands:",
        "  explain CMD  -> what a command does, part by part (offline)      help NAME -> details of one command",
        "  sethome [folder|off] -> PolyShell always starts in this folder",
        "  history      -> your last commands      jobs -> background jobs (end a line with &)",
        "  demo         -> guided tour (demo list = 7 everyday workloads)",
        "  guide        -> which programming language fits your project? (no AI)",
        "  lorem N [letters] -> N filler words      pw [length] [set] -> random password (OS randomness)",
        "  compare A B  -> byte-for-byte folder compare      rmnm [folder] -> delete node_modules (asks first)",
        "  next         -> what to type next (1-9 runs it)   next goals -> ready-made jobs",
        "  hints on|off -> the one-line 'next:' tip after each command",
        "  theme        -> colours        cards on|off -> the grey 'what I ran' line",
        "  update       -> rebuild polyshell.exe from the source folder",
    };
    Typer() << "\n";
    for (const char* l : ideas) {
        std::string s = l;
        bool heading = !s.empty() && s[0] != ' ';
        size_t arrow = s.find("->");
        if (heading) {
            Typer() << paint(Role::Accent, s) << "\n";
        } else if (arrow != std::string::npos) {
            Typer() << paint(Role::Typed, s.substr(0, arrow)) << paint(Role::Dim, s.substr(arrow)) << "\n";
        } else {
            Typer() << paint(Role::Typed, s) << "\n";
        }
    }
    Typer() << "\n";
}

// `help NAME` for PolyShell's own commands. Returns false for any other name, so the line can
// still go to the backend (PowerShell's Get-Help, bash help).
bool printCommandHelp(const std::string& name) {
    struct Entry { const char* name; const char* usage; const char* text; };
    static const Entry table[] = {
        {"exec", "exec NAME [args]",
         "Runs the script NAME from your script folders, no extension needed (exec deploy = deploy.ps1).\n  Folders: one 'script_dir=C:/dev/scripts' line each in ~/.polyshellrc."},
        {"exec add", "exec add FOLDER | exec remove FOLDER | exec list",
         "Manages the script folders for 'exec NAME'. 'exec add' without a folder takes the current one.\n  Saved in ~/.polyshellrc (script_dir=)."},
        {"sethome", "sethome [folder|off]",
         "Saves a start folder in ~/.polyshellrc (start_dir=). Without a folder it takes the current one.\n  'sethome off' removes it again."},
        {"explain", "explain COMMAND",
         "Explains a command part by part, offline: the program, each flag, pipes and redirects.\n  Example: explain tar -xzf a.tgz | head"},
        {"new", "new | new window | new N", "Open independent copies of PolyShell in this folder."},
    {"cd", "cd NAME | cd - | cd --reindex | cd --alias 1 avs*modern",
         "cd NAME finds the folder by name anywhere in the folder index. 'cd -' goes back to the previous\n  folder. 'cd --reindex' scans again after you created new folders."},
        {"go", "go | go NAME",
         "'go NAME' is the same as 'cd NAME'. 'go' alone lists the folders you visited lately; pick one by number.\n  Real Go calls (go build, go run ...) are not touched."},
        {"history", "history", "Lists your last commands. '!!' runs the previous one again."},
        {"jobs", "COMMAND &   |   jobs   |   jobs stop N",
         "A line ending with & runs in the background. 'jobs' lists them, 'jobs stop N' ends one."},
        {"next", "next | next goals", "Suggests what to type next, based on this session. 1-9 runs a suggestion."},
        {"hints", "hints on|off", "Switches the one-line 'next:' tip after each command."},
        {"theme", "theme", "Changes the colours."},
        {"cards", "cards on|off", "Shows or hides the grey 'what I ran' line."},
        {"update", "update", "Rebuilds polyshell.exe from the source folder."},
        {"gui", "gui", "Opens the PolyShell window (terminals side by side + thought map) in this folder."},
        {"restart", "restart", "Closes this PolyShell and starts a fresh one in the same folder."},
        {"demo", "demo | demo list", "Guided tour; 'demo list' shows the everyday workloads."},
        {"guide", "guide", "Asks a few questions and tells which programming language fits (no AI)."},
        {"lorem", "lorem N [letters]", "Prints N filler words."},
        {"pw", "pw [length] [set]", "Random password from the operating system's randomness."},
        {"compare", "compare A B", "Compares two folders byte for byte."},
        {"rmnm", "rmnm [folder]", "Deletes node_modules folders (asks first)."},
        {"ship", "ship MESSAGE", "Runs git add . | -> git commit -m MESSAGE | -> git push, one step after the other; stops at the first error."},
        {"mkrepo", "mkrepo", "Creates a private GitHub repo named like this folder (origin set, pushed) with gh."},
    };
    for (const Entry& e : table) {
        if (name != e.name) continue;
        std::cout << "\n  " << paint(Role::Accent, e.usage) << "\n  " << e.text << "\n\n";
        return true;
    }
    return false;
}

// ---- look & feel -----------------------------------------------------------

const char* const kArrow = "\xE2\x86\xB3";   // ↳
const char* const kPrompt = "\xE2\x9D\xAF";  // ❯
const char* const kCross = "\xE2\x9C\x97";   // ✗
const char* const kCheck = "\xE2\x9C\x94";   // ✔
const char* const kSwap = "\xE2\x87\x84";    // ⇄

std::string baseName(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    size_t slash = p.find_last_of("/\\");
    std::string name = slash == std::string::npos ? p : p.substr(slash + 1);
    return name.empty() ? p : name;
}

std::string makePrompt(const std::string& currentDir) {
    if (colorLevel() == ColorLevel::Plain) return "polyshell> ";
    std::string dir = currentDir.empty() ? "polyshell" : baseName(currentDir);
    std::string branch = workdir::gitBranch(currentDir);
    return paint(Role::Accent, dir) + (branch.empty() ? "" : " " + paint(Role::Dim, "(" + branch + ")")) + " " +
           paint(Role::Typed, kPrompt) + " ";
}

// Terminal title (OSC 0). Only on a colour terminal, so piped output stays untouched.
void setWindowTitle(const std::string& text) {
    if (colorLevel() == ColorLevel::Plain) return;
    std::cout << "\x1b]0;" << workdir::titleText(text) << "\x07" << std::flush;
}

std::string clockNow() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%H:%M", &tmv);
    return buf;
}

// Live colouring of the line while typing: known command / sentence verb,
// flags, quoted strings, and operators each get their own colour.
std::string highlightLine(const std::string& buf, const std::unordered_set<std::string>& known) {
    if (colorLevel() == ColorLevel::Plain || buf.empty()) return buf;
    std::string out;
    bool firstWord = true;
    size_t i = 0;
    while (i < buf.size()) {
        char c = buf[i];
        if (c == ' ') { out += c; ++i; continue; }
        if (c == '"' || c == '\'') {
            size_t end = buf.find(c, i + 1);
            size_t stop = end == std::string::npos ? buf.size() : end + 1;
            out += paint(Role::Str, buf.substr(i, stop - i));
            i = stop;
            firstWord = false;
            continue;
        }
        size_t j = i;
        while (j < buf.size() && buf[j] != ' ' && buf[j] != '"' && buf[j] != '\'') ++j;
        std::string word = buf.substr(i, j - i);
        bool op = word == "|" || word == "&&" || word == "||" || word == ">" || word == ">>" || word == "<" || word == ";";
        if (op) {
            out += paint(Role::Accent, word);
            firstWord = true; // a command follows
        } else if (firstWord) {
            std::string lower = word;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (known.count(word)) out += paint(Role::Typed, word);
            else if (known.count(lower)) out += paint(Role::Typed, word);
            else if (phraseToBash(buf)) out += paint(Role::Phrase, word);
            else out += word;
            firstWord = false;
        } else if (word.size() > 1 && word[0] == '-') {
            out += paint(Role::Flag, word);
        } else {
            out += word;
        }
        i = j;
    }
    return out;
}

// Small braille spinner shown only when a command takes longer than ~0.4 s.
class Spinner {
public:
    // With `ta` the animation shares its line with the type-ahead input.
    explicit Spinner(TypeAhead* ta = nullptr) : ta_(ta) {
        if (colorLevel() == ColorLevel::Plain || !stdoutIsTerminal()) return;
        thread_ = std::thread([this] {
            const char* frames[] = {"\xE2\xA0\x8B", "\xE2\xA0\x99", "\xE2\xA0\xB9", "\xE2\xA0\xB8", "\xE2\xA0\xBC", "\xE2\xA0\xB4", "\xE2\xA0\xA6", "\xE2\xA0\xA7", "\xE2\xA0\x87", "\xE2\xA0\x8F"};
            for (int waited = 0; waited < 400 && !stop_; waited += 20)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            size_t f = 0;
            while (!stop_) {
                if (ta_) ta_->drawSpinner(frames[f++ % 10]);
                else std::cout << "\r" << paint(Role::Accent, frames[f++ % 10]) << paint(Role::Dim, " running...") << std::flush;
                shown_ = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
            }
        });
    }
    ~Spinner() { finish(); }
    void finish() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        if (shown_) {
            if (ta_) ta_->eraseSpinner();
            else std::cout << "\r\x1b[K" << std::flush;
        }
        shown_ = false;
    }

private:
    TypeAhead* ta_;
    std::atomic<bool> stop_{false};
    bool shown_ = false;
    std::thread thread_;
};

std::string formatElapsed(std::chrono::steady_clock::duration d) {
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
    if (ms < 1000) return std::to_string(ms) + " ms";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f s", static_cast<double>(ms) / 1000.0);
    return buf;
}

std::string finishedAt() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%H:%M:%S", &tm);
    return buf;
}

void printThemes() {
    Typer() << "Themes: ";
    for (const auto& n : themeNames()) Typer() << (n == themeName() ? paint(Role::Typed, "[" + n + "]") : n) << "  ";
    Typer() << "\nChange with: " << paint(Role::Typed, "theme night") << ", " << paint(Role::Typed, "theme paper")
            << " (for bright terminals) or " << paint(Role::Typed, "theme mono") << " (no colours).\n";
}

int runTerminalProfile(const std::string& exe) {
    std::filesystem::path script = std::filesystem::path(POLYSHELL_SOURCE_DIR) / "terminal" / "install-terminal-profile.ps1";
    if (!std::filesystem::exists(script)) {
        std::cout << "polyshell: " << script.string() << " not found\n";
        return 1;
    }
    std::string cmd = "pwsh -NoProfile -File \"" + script.string() + "\"";
    if (!exe.empty()) cmd += " -Exe \"" + exe + "\"";
#if defined(_WIN32)
    cmd = "\"" + cmd + "\"";
#endif
    return std::system(cmd.c_str());
}

// True for a programme that waits for the keyboard (REPL, editor, pager, ssh ...).
// The backend shell talks over pipes, so such a programme would hang there; it
// has to run directly in the real terminal. Scripts and one-shot arguments
// (python x.py, python -c ..., mysql -e ...) stay on the backend.
bool isInteractiveCommand(const std::string& cmdLine) {
    std::vector<std::string> w;
    {
        std::istringstream ss(cmdLine);
        std::string t;
        while (ss >> t) w.push_back(t);
    }
    if (cmdLine.find_first_of("|;&<>`$()\"'") != std::string::npos) return false; // pipelines, quoting: leave to the backend
    size_t i = 0;
    if (i < w.size() && w[i] == "sudo") {
        ++i;
        while (i < w.size() && w[i].size() > 1 && w[i][0] == '-') ++i;
    }
    if (i >= w.size()) return false;
    std::string prog = w[i];
    size_t slash = prog.find_last_of("/\\");
    if (slash != std::string::npos) prog = prog.substr(slash + 1);
    for (auto& ch : prog) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (prog.size() > 4 && prog.compare(prog.size() - 4, 4, ".exe") == 0) prog.resize(prog.size() - 4);
    std::vector<std::string> args(w.begin() + static_cast<long>(i) + 1, w.end());
    size_t positional = 0;
    for (const auto& a : args) if (a.empty() || a[0] != '-') ++positional;
    auto hasAny = [&](std::initializer_list<const char*> flags) {
        for (const auto& a : args) for (const char* f : flags) if (a == f) return true;
        return false;
    };
    auto onlyFlags = [&](std::initializer_list<const char*> ok) {
        for (const auto& a : args) {
            bool found = false;
            for (const char* f : ok) if (a == f) found = true;
            if (!found) return false;
        }
        return true;
    };

    for (const char* p : {"vim", "vi", "nvim", "nano", "emacs", "micro", "less", "more", "top", "htop", "btop", "man", "tmux", "screen", "mc", "ranger"})
        if (prog == p) return !hasAny({"--version", "-v", "-h", "--help", "-V"});
    for (const char* p : {"python", "python3", "py", "ipython", "node", "irb", "ruby", "php", "lua", "bash", "zsh", "sh", "fish", "pwsh", "powershell", "cmd"}) {
        if (prog != p) continue;
        // interactive only when nothing but harmless mode flags follow
        return args.empty() || onlyFlags({"-i", "-u", "-q", "-3", "-NoLogo", "-NoProfile", "-nologo", "-noprofile", "/k", "-l", "--login"});
    }
    for (const char* p : {"mysql", "psql", "sqlite3", "mongosh", "redis-cli"}) {
        if (prog != p) continue;
        if (hasAny({"-e", "--execute", "-c", "--command", "-f", "--file", "--version", "-V", "--help", "-h"})) return false;
        return prog == "sqlite3" ? positional <= 1 : true;
    }
    if (prog == "ssh" || prog == "telnet" || prog == "ftp" || prog == "sftp") {
        if (hasAny({"-V", "--version"})) return false;
        if (prog == "ssh") return positional <= 1; // ssh host  (a second word is a remote command)
        return true;
    }
    return false;
}

// True for commands that keep running and print as they go (dev servers, watchers).
// Their output is shown live; otherwise nothing appears until the command ends, so
// the "Local: http://localhost:3000" line of `npm run dev` would never be seen.
bool isLongRunning(const std::string& cmdLine) {
    std::vector<std::string> w = splitWords(cmdLine);
    size_t i = 0;
    while (i < w.size() && (w[i] == "sudo" || w[i] == "time" || w[i] == "npx" || w[i] == "bunx")) ++i;
    if (i >= w.size()) return false;
    std::string prog = w[i];
    for (auto& ch : prog) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (const char* e : {".exe", ".cmd"})
        if (prog.size() > 4 && prog.compare(prog.size() - 4, 4, e) == 0) prog.resize(prog.size() - 4);
    std::vector<std::string> a(w.begin() + static_cast<long>(i) + 1, w.end());
    auto has = [&](std::initializer_list<const char*> names) {
        for (const auto& x : a) for (const char* n : names) if (x == n) return true;
        return false;
    };
    if (prog == "npm" || prog == "pnpm" || prog == "yarn" || prog == "bun" || prog == "deno") {
        // `npm run dev`, `pnpm dev`, `npm start` ...
        return has({"dev", "start", "serve", "watch", "preview", "develop", "storybook"}) ||
               (!a.empty() && a[0].rfind("dev", 0) == 0) || (!a.empty() && a[0].rfind("start", 0) == 0);
    }
    if (prog == "next" || prog == "vite" || prog == "nuxt" || prog == "astro" || prog == "remix" || prog == "svelte-kit" || prog == "webpack-dev-server" || prog == "nodemon" || prog == "tsc" || prog == "ng" || prog == "expo")
        return prog == "tsc" ? has({"-w", "--watch"}) : (a.empty() || has({"dev", "start", "serve", "watch", "preview"}));
    if (prog == "flask" || prog == "uvicorn" || prog == "gunicorn" || prog == "hugo" || prog == "jekyll" || prog == "php") return has({"run", "serve", "server", "-S"}) || prog == "uvicorn" || prog == "gunicorn";
    if (prog == "python" || prog == "python3" || prog == "py") return has({"http.server", "runserver", "-m"}) && (has({"http.server", "runserver"}));
    if (prog == "docker" || prog == "docker-compose") return has({"up"}) && !has({"-d", "--detach"});
    if (prog == "dotnet") return has({"watch", "run"});
    if (prog == "cargo") return has({"watch", "run"});
    if (prog == "go") return has({"run"});
    return false;
}

// Run `cmd` attached to the real terminal in `dir`; the backend is not involved.
int runInTerminal(const std::string& cmd, const std::string& dir) {
    std::error_code ec;
    std::filesystem::path before = std::filesystem::current_path(ec);
    if (!dir.empty()) std::filesystem::current_path(dir, ec);
    std::cout.flush();
    std::string full = cmd;
#if defined(_WIN32)
    full = "\"" + cmd + "\"";
#endif
    int rc = std::system(full.c_str());
    if (!before.empty()) std::filesystem::current_path(before, ec);
    return rc;
}

} // namespace

// Path of the running executable, or empty if it can't be determined.
std::string selfExePath(const char* argv0) {
#if defined(_WIN32)
    (void)argv0;
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::string(buf, n) : std::string();
#else
    std::error_code ec;
    auto p = std::filesystem::read_symlink("/proc/self/exe", ec);  // Linux
    if (!ec) return p.string();
    auto c = std::filesystem::canonical(argv0, ec);                // macOS (run via a path)
    return ec ? std::string() : c.string();
#endif
}

// 'update --build': rebuilds from the source folder baked in at compile time and
// replaces this executable. Needs pwsh, cmake and a compiler (same as a build).
int runUpdateFromSource(const char* argv0) {
    std::filesystem::path script = std::filesystem::path(POLYSHELL_SOURCE_DIR) / "update.ps1";
    if (!std::filesystem::exists(script)) {
        std::cout << "polyshell: update.ps1 not found at " << script.string()
                  << " (source folder moved? rebuild once by hand)\n";
        return 1;
    }
    std::string self = selfExePath(argv0);
    std::string cmd = "pwsh -NoProfile -File \"" + script.string() + "\"";
    if (!self.empty()) cmd += " -Target \"" + self + "\"";
#if defined(_WIN32)
    cmd = "\"" + cmd + "\"";  // cmd.exe /c strips one outer pair of quotes
#endif
    int rc = std::system(cmd.c_str());
    if (rc != 0) std::cout << "polyshell: update failed (exit code " << rc << ")\n";
    return rc;
}

// 'update' (and 'update --build'): rebuilds from the source folder via update.ps1.
// The website download is gone (web version archived 2026-11-15).
// Returns 0 = updated, 100 = already the newest, anything else = failed.
int runUpdate(const char* argv0, bool /*fromSource*/) {
    return runUpdateFromSource(argv0);
}

// Declared first in main(), so it is destroyed last: after the backend shell
// and the line editor are cleaned up, it starts PolyShell again with the same
// arguments (used by 'update'). Windows: new process, wait, pass on its exit
// code. Linux/macOS: exec replaces this process.
struct RestartGuard {
    bool want = false;
    std::string exe;
    int argc = 0;
    char** argv = nullptr;
    std::string cwd;  // when set, the new PolyShell starts in this folder (replaces an old --cwd=)
    ~RestartGuard() {
        if (!want || exe.empty()) return;
        std::cout << std::flush;
        std::vector<std::string> store;
        store.push_back(exe);
        for (int i = 1; i < argc; ++i) {
            if (!cwd.empty() && std::string(argv[i]).rfind("--cwd=", 0) == 0) continue;
            store.push_back(argv[i]);
        }
        if (!cwd.empty()) store.push_back("--cwd=" + cwd);
#if defined(_WIN32)
        std::vector<std::string> quoted;
        for (const auto& a : store)
            quoted.push_back(a.find_first_of(" \t\"") == std::string::npos ? a : "\"" + a + "\"");
        std::vector<const char*> args;
        for (const auto& a : quoted) args.push_back(a.c_str());
        args.push_back(nullptr);
        intptr_t rc = _spawnv(_P_WAIT, exe.c_str(), args.data());
        std::exit(rc < 0 ? 1 : static_cast<int>(rc));
#else
        std::vector<char*> args;
        for (auto& a : store) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execv(exe.c_str(), args.data());
        std::cout << "polyshell: could not restart, please start it again.\n";
#endif
    }
};

// polyshell --convert <file> [--to=powershell|bash] [-o <out>]
// Translates a whole script line by line. The direction follows the extension
// (.sh -> PowerShell, .ps1 -> Bash) unless --to= says otherwise. Comments and
// empty lines stay; lines that did not change are counted so the user knows
// what to look at. Multi-line blocks (if/fi, for/done) are not joined.
int runConvert(int argc, char** argv) {
    std::string in, out;
    std::optional<Direction> dir;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--convert" && i + 1 < argc) in = argv[++i];
        else if ((a == "-o" || a == "--out") && i + 1 < argc) out = argv[++i];
        else if (a == "--to=powershell" || a == "--to=ps") dir = Direction::BashToPowerShell;
        else if (a == "--to=bash" || a == "--to=sh") dir = Direction::PowerShellToBash;
    }
    setExternalMappings(loadMappingConfig());
    setPackageTarget(detectEnvironment().osName == "macOS" ? "brew" : "apt");
    std::ifstream src(in, std::ios::binary);
    if (in.empty() || !src) {
        std::cerr << "polyshell: cannot read '" << in << "'\n";
        return 2;
    }
    auto endsWith = [&](const std::string& ext) {
        return in.size() >= ext.size() && in.compare(in.size() - ext.size(), ext.size(), ext) == 0;
    };
    if (!dir) {
        if (endsWith(".sh") || endsWith(".bash") || endsWith(".zsh")) dir = Direction::BashToPowerShell;
        else if (endsWith(".ps1")) dir = Direction::PowerShellToBash;
        else {
            std::cerr << "polyshell: unknown file type, add --to=powershell or --to=bash\n";
            return 2;
        }
    }
    const bool toPs = *dir == Direction::BashToPowerShell;
    if (out.empty()) {
        size_t dot = in.find_last_of('.');
        size_t slash = in.find_last_of("/\\");
        std::string stem = (dot == std::string::npos || (slash != std::string::npos && dot < slash)) ? in : in.substr(0, dot);
        out = stem + (toPs ? ".ps1" : ".sh");
    }
    std::ostringstream result;
    std::string line;
    int lineNo = 0, converted = 0, same = 0;
    std::vector<int> unchanged, blocks;
    while (std::getline(src, line)) {
        ++lineNo;
        if (lineNo == 1 && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trimBlanks(line);
        if (t.empty() || (t[0] == '#' && !(lineNo == 1 && t.rfind("#!", 0) == 0))) {
            result << line << "\n";
            continue;
        }
        if (lineNo == 1 && t.rfind("#!", 0) == 0) {
            result << (toPs ? "#!/usr/bin/env pwsh" : "#!/usr/bin/env bash") << "\n";
            continue;
        }
        // Block keywords and line continuations cannot be translated line by line.
        {
            static const char* kBlock[] = {"if ", "then", "fi", "else", "elif ", "for ", "while ", "until ", "do", "done", "case ", "esac", "function ", "foreach ", "switch ", "try", "catch", "finally"};
            bool block = !t.empty() && (t.back() == '\\' || t.back() == '`' || t.back() == '{' || t.front() == '}' || t.find("<<") != std::string::npos);
            for (const char* k : kBlock) {
                std::string kw = k;
                if (t == trimBlanks(kw) || (kw.back() == ' ' && t.rfind(kw, 0) == 0)) block = true;
            }
            if (block) blocks.push_back(lineNo);
        }
        std::string tr = translateLine(t, *dir);
        if (tr == t) { ++same; unchanged.push_back(lineNo); } else ++converted;
        result << line.substr(0, line.find_first_not_of(" \t")) << tr << "\n";
    }
    std::ofstream o(out, std::ios::binary);
    if (!o) {
        std::cerr << "polyshell: cannot write '" << out << "'\n";
        return 2;
    }
    o << result.str();
    std::cout << "polyshell: " << in << " -> " << out << "  (" << converted << " lines translated, " << same
              << " unchanged";
    if (!unchanged.empty()) {
        std::cout << ": line";
        for (size_t i = 0; i < unchanged.size() && i < 10; ++i) std::cout << (i ? "," : "") << " " << unchanged[i];
        if (unchanged.size() > 10) std::cout << " ...";
    }
    std::cout << ")\n";
    if (!blocks.empty()) {
        std::cout << "polyshell: warning - these lines look like part of a block (if/for/function/heredoc/continuation), please check by hand:";
        for (size_t i = 0; i < blocks.size() && i < 15; ++i) std::cout << (i ? "," : "") << " " << blocks[i];
        if (blocks.size() > 15) std::cout << " ...";
        std::cout << "\n";
    }
    return 0;
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--convert") return runConvert(argc, argv);
    RestartGuard restart;
    restart.argc = argc;
    restart.argv = argv;
    enableAnsiOnWindows();
    installSignalIgnore();
    // Test hook: a Ctrl+C can't be typed into a pipe, so fire one after N ms.
    if (const char* ms = std::getenv("POLYSHELL_TEST_CTRLC_MS")) {
        int delay = std::atoi(ms);
        std::thread([delay] {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            gInterruptRequested = true;
        }).detach();
    }
    initTheme();

    CliOptions cli = parseArgs(argc, argv);
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--update") {
            bool build = false;
            for (int j = 1; j < argc; ++j) if (std::string(argv[j]) == "--build") build = true;
            int rc = runUpdate(argv[0], build);
            return rc == 100 ? 0 : rc;
        }
    Config config = loadConfig();
    setExternalMappings(loadMappingConfig());
    // The backend talks over pipes; Python would hold its output back until it exits.
#if defined(_WIN32)
    _putenv_s("PYTHONUNBUFFERED", "1");
#else
    setenv("PYTHONUNBUFFERED", "1", 1);
#endif

    EnvironmentInfo env = detectEnvironment();
    setPackageTarget(env.osName == "macOS" ? "brew" : "apt");
    // Auto mode (the default): the dialect of every typed line is detected on
    // its own and translated only if it is foreign to this host's native
    // shell. An explicit --to= / direction= pins the old fixed behaviour.
    const bool hostIsWindows = env.osName == "Windows";
    const bool autoMode = cli.forceAuto || !(cli.directionOverride || config.direction);
    // `direction` names the backend shell and is what queryCwd() keys on; in
    // auto mode it is the host's native shell.
    Direction direction = autoMode ? env.defaultDirection
                                   : cli.directionOverride.value_or(config.direction.value_or(env.defaultDirection));
    bool verbose = cli.verbose || config.verbose;

#if defined(_WIN32)
    // Umlauts and symbols: console and PowerShell backend both speak UTF-8
    // (pwsh takes its encodings from the console code page at start-up).
    // The old code pages are put back on exit.
    static UINT oldInputCp = GetConsoleCP(), oldOutputCp = GetConsoleOutputCP();
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    std::atexit([] { SetConsoleCP(oldInputCp); SetConsoleOutputCP(oldOutputCp); });
#endif
    if (!cli.once) {
        // One line of facts (OS, package manager), one line of how-to.
        std::string facts = env.osName;
        if (!env.distroName.empty()) facts += " (" + env.distroName + ")";
        if (env.isWSL) facts += " [WSL]";
        if (!env.packageManager.empty()) facts += " \xC2\xB7 " + env.packageManager;
        std::cout << "\n  " << gradient("PolyShell") << "  "
                  << paint(Role::Dim, "Bash " + std::string(kSwap) + " PowerShell \xC2\xB7 " + facts) << "\n";
    }

    if (!cli.once) {
        std::string note = updateMessage(checkForUpdate(POLYSHELL_SOURCE_DIR, POLYSHELL_BUILD_COMMIT));
        if (!note.empty()) std::cout << note << '\n';
    }

    ShellBackend backend = direction == Direction::BashToPowerShell ? ShellBackend::forPowerShell()
                                                                     : ShellBackend::forUnixShell(env.unixShell);

    if (!cli.dryRun && !backend.start()) {
        std::cerr << "polyshell: failed to start "
                  << (direction == Direction::BashToPowerShell ? "PowerShell" : "Bash/zsh")
                  << " backend - is it installed and on PATH?\n";
        return 1;
    }

    // Also used again after a Ctrl+C, when the backend shell was started anew.
    auto initShell = [&](ShellBackend& shell) {
#if defined(_WIN32)
        // The error stream of pwsh ignores the code page unless told explicitly.
        if (direction == Direction::BashToPowerShell)
            shell.run("$e = [System.IO.StreamWriter]::new([Console]::OpenStandardError(), [System.Text.UTF8Encoding]::new($false)); $e.AutoFlush = $true; [Console]::SetError($e)");
#endif
        if (direction == Direction::PowerShellToBash) {
            std::string init = ShellBackend::unixShellInit(env.unixShell);
            if (!init.empty()) shell.run(init);
        }
    };
    auto initBackend = [&] { initShell(backend); };
    if (!cli.dryRun) initBackend();

    // Commands ending in & run in their own shell, at the same time as everything else.
    Jobs jobs(
        [&]() -> std::unique_ptr<ShellBackend> {
            return direction == Direction::BashToPowerShell
                       ? std::unique_ptr<ShellBackend>(new ShellBackend(ShellBackend::forPowerShell()))
                       : std::unique_ptr<ShellBackend>(new ShellBackend(ShellBackend::forUnixShell(env.unixShell)));
        },
        initShell);

    if (!cli.once) std::cout << "  " << (autoMode ? std::string("Type Bash or PowerShell.") : std::string("Translating ") + directionName(direction) + ".")
              << " Ctrl+D quits \xC2\xB7 " << paint(Role::Typed, "demo") << " = tour \xC2\xB7 " << paint(Role::Typed, "help") << " = explainer + wizards\n\n";
    if (cli.dryRun) std::cout << "(dry-run mode: commands are translated but not executed)\n";

    std::string historyPath = homeDirectory().empty() ? "" : homeDirectory() + "/.polyshell_history";
    // Input can be either dialect in auto mode, so complete from both tables.
    std::vector<std::string> completionWords = knownCommands(direction);
    if (autoMode) {
        std::vector<std::string> other = knownCommands(direction == Direction::BashToPowerShell
                                                           ? Direction::PowerShellToBash
                                                           : Direction::BashToPowerShell);
        completionWords.insert(completionWords.end(), other.begin(), other.end());
    }
    LineEditor editor(historyPath, completionWords);
    const std::unordered_set<std::string> knownSet(completionWords.begin(), completionWords.end());
    editor.setHighlighter([&knownSet](const std::string& b) { return highlightLine(b, knownSet); });
    editor.setPlaceholder("try: list files   |   demo   |   help");
    editor.setRightInfo([&]() {
        return std::string("bash ") + kSwap + " pwsh  " + clockNow();
    });
    bool cardsOn = envVar("POLYSHELL_CARDS") != "0";
    bool cleanOn = envVar("POLYSHELL_CLEAN") != "0";

    // `cd NAME` jump target index: lazily built on first use (see
    // applySmartCd), and kept in sync with the backend's actual working
    // directory after every cd so lookups resolve relative to where the
    // user really is.
    // Named folder branches (index_root= in ~/.polyshellrc) replace the whole-disk scan:
    // quick to build, and `go NAME` only finds folders inside them.
    std::vector<std::string> indexRoots = config.indexRoots.empty() ? defaultScanRoots() : config.indexRoots;
    DirIndex dirIndex;
    bool dirIndexReady = false;
    if (!cli.startDir.empty()) config.startDir = cli.startDir;  // from "new": same folder as the original
    if (!cli.dryRun && !config.startDir.empty()) {
        std::error_code sec;
        if (std::filesystem::is_directory(config.startDir, sec)) backend.run("cd \"" + config.startDir + "\"");
        else std::cout << "polyshell: start_dir '" << config.startDir << "' does not exist\n";
    }
    std::string currentDir = cli.dryRun ? std::string() : queryCwd(backend, direction);
    editor.setBaseDir([&currentDir]() { return currentDir; });
    editor.setScriptDirs(config.scriptDirs);

    // Commands typed while another one runs wait here and run one after the other.
    TypeAhead typeAhead;
    // "now COMMAND" typed while something runs: translate it and start it as a job right away.
    if (!cli.dryRun) {
        typeAhead.setNowHandler([&](const std::string& typed) -> std::string {
            std::string cmd = trimBlanks(typed);
            if (auto phrase = phraseToBash(cmd)) cmd = *phrase;
            cmd = arrowToPipe(cmd);
            cmd = expandDashPaths(cmd, hostIsWindows, direction == Direction::PowerShellToBash);
            std::optional<Direction> d = direction;
            if (autoMode) d = planTranslation(detectSyntax(cmd), hostIsWindows);
            std::string translated = d ? translateLine(cmd, *d) : cmd;
            if (translated.empty() || isInteractiveCommand(translated) || cmd.rfind("cd", 0) == 0)
                return "  " + paint(Role::Error, "now: this command cannot run alongside");
            int id = jobs.start(translated, currentDir, [&typeAhead](const std::string& text) { typeAhead.write(text); });
            return "  " + paint(Role::Accent, "[" + std::to_string(id) + "]") + " " +
                   paint(Role::Dim, "running now \xC2\xB7 ") + cmd;
        });
    }

    // "next": suggestions from this session's commands. `injected` holds the steps of a chosen
    // suggestion; they run through the normal loop, one per round, and stop at the first error.
    std::string hintsEnv = envVar("POLYSHELL_HINTS");
    bool hintsOn = hintsEnv == "1" || (hintsEnv != "0" && stdoutIsTerminal());
    std::vector<std::string> sessionCmds;
    std::vector<nextcmd::Suggestion> pending;  // the list a digit refers to; valid only right after it was shown
    std::deque<std::string> injected;
    auto showList = [&](const std::vector<nextcmd::Suggestion>& list, bool withWhy) {
        for (size_t i = 0; i < list.size(); ++i) {
            std::cout << "  " << paint(Role::Accent, std::to_string(i + 1)) << "  " << paint(Role::Typed, list[i].label);
            if (list[i].confirm) std::cout << paint(Role::Error, " !");
            if (withWhy) std::cout << paint(Role::Dim, "   " + list[i].why);
            std::cout << "\n";
        }
    };
    auto showHint = [&]() {
        pending.clear();
        if (!hintsOn || !injected.empty()) return;
        pending = nextcmd::suggest(sessionCmds, nextcmd::probeDir(currentDir), 3);
        if (pending.empty()) return;
        std::cout << "  " << paint(Role::Dim, "next:");
        for (size_t i = 0; i < pending.size(); ++i)
            std::cout << " " << paint(Role::Accent, std::to_string(i + 1)) << " " << paint(Role::Dim, pending[i].label) << (pending[i].confirm ? paint(Role::Error, "!") : "") << " ";
        std::cout << paint(Role::Dim, "\xC2\xB7 next = more") << "\n";
    };
    // Ask for {msg}, ask y/N for risky steps, then queue the steps.
    auto startSuggestion = [&](const nextcmd::Suggestion& s) {
        std::vector<std::string> steps = s.steps;
        for (std::string& st : steps) {
            size_t at = st.find("{msg}");
            if (at == std::string::npos) continue;
            std::optional<std::string> msg = editor.readLine(paint(Role::Dim, "  message ") + paint(Role::Accent, kPrompt) + " ");
            std::string m = msg ? trimBlanks(*msg) : "";
            if (msg) editor.forgetLast(*msg);
            m.erase(std::remove_if(m.begin(), m.end(), [](char c) { return c == '"' || c == '$' || c == '`' || c == '\\'; }), m.end());
            if (m.empty()) {
                std::cout << paint(Role::Dim, "  cancelled") << "\n";
                return;
            }
            st.replace(at, 5, "\"" + m + "\"");
        }
        if (s.confirm || steps.size() > 1) {
            for (const std::string& st : steps) std::cout << "  " << paint(Role::Dim, kArrow) << " " << paint(Role::Translated, st) << "\n";
        }
        if (s.confirm) {
            std::optional<std::string> ok = editor.readLine(paint(Role::Error, "  This changes something for good.") + " Run? [y/N] ");
            if (ok) editor.forgetLast(*ok);
            std::string a = ok ? trimBlanks(*ok) : "";
            if (a != "y" && a != "Y" && a != "yes") {
                std::cout << paint(Role::Dim, "  cancelled") << "\n";
                return;
            }
        }
        injected.assign(steps.begin(), steps.end());
    };

    bool onceGiven = false;
    auto nextInput = [&](const std::string& prompt) -> std::optional<std::string> {
        if (cli.once) {
            if (onceGiven) return std::nullopt;
            onceGiven = true;
            return cli.onceLine;
        }
        if (!injected.empty()) {
            std::string step = injected.front();
            injected.pop_front();
            std::cout << prompt << highlightLine(step, knownSet) << "\n";
            editor.remember(step);
            return step;
        }
        if (auto queued = typeAhead.pop()) {
            std::cout << prompt << highlightLine(*queued, knownSet) << "\n";
            editor.remember(*queued);
            return queued;
        }
        return editor.readCommand(prompt, typeAhead.takeBuffer());
    };

    const std::string recentFile = homeDirectory() + "/.polyshell_recent";
    std::string prevDir;  // for `cd -`; kept here because a Ctrl+C restarts the backend

    int clearAfter = config.clearAfter;
    size_t linesSinceClear = 0;

    while (true) {
        std::cout << jobs.reap();
        setWindowTitle((currentDir.empty() ? std::string("polyshell") : baseName(currentDir)) + " - PolyShell");
        std::optional<std::string> input = nextInput(makePrompt(currentDir));
        if (!input) break;

        std::string line = trimBlanks(*input);
        if (cleanOn && !line.empty()) {
            std::vector<std::string> fixes;
            std::string cleaned = cleanCommand(line, &fixes);
            if (cleaned != line) {
                std::string what;
                for (const std::string& f : fixes) what += (what.empty() ? "" : ", ") + f;
                if (!cleaned.empty() && !what.empty())
                    std::cout << "  " << paint(Role::Dim, std::string("cleaned (") + what + "): ") << paint(Role::Translated, cleaned) << "\n";
                line = cleaned;
            }
        }
        if (line.empty()) continue;
        if (clearAfter > 0 && linesSinceClear >= static_cast<size_t>(clearAfter)) {
            std::cout << "\x1b[2J\x1b[3J\x1b[H" << paint(Role::Dim, "  (cleared after " + std::to_string(linesSinceClear) + " lines)") << "\n" << makePrompt(currentDir) << line << "\n";
            linesSinceClear = 0;
        }
        if (line.rfind("autoclear", 0) == 0 && (line.size() == 9 || line[9] == ' ')) {
            std::string arg = trimBlanks(line.substr(9));
            if (arg == "off" || arg == "0") clearAfter = 0;
            else if (!arg.empty() && arg.size() < 6 && arg.find_first_not_of("0123456789") == std::string::npos) clearAfter = std::stoi(arg);
            else if (!arg.empty()) { std::cout << "  usage: autoclear <lines> | autoclear off" << "\n"; continue; }
            std::cout << paint(Role::Dim, clearAfter > 0 ? "Console clears itself after " + std::to_string(clearAfter) + " lines." : "Auto-clear is off.") << "\n";
            continue;
        }
        if (!pending.empty() && line.size() == 1 && line[0] >= '1' && line[0] <= '9' &&
            static_cast<size_t>(line[0] - '0') <= pending.size()) {
            editor.forgetLast(line);  // a digit is a pick, not a command
            nextcmd::Suggestion chosen = pending[line[0] - '1'];
            pending.clear();
            startSuggestion(chosen);
            continue;
        }
        pending.clear();
        if (line == "next" || line == "next goals" || line == "goals") {
            nextcmd::Probe probe = nextcmd::probeDir(currentDir);
            bool wantGoals = line != "next";
            pending = wantGoals ? nextcmd::goals(probe) : nextcmd::suggest(sessionCmds, probe, 5);
            if (!wantGoals && pending.empty()) {
                std::cout << paint(Role::Dim, "  Nothing to suggest yet. Run a few commands, or try: next goals") << "\n";
            } else {
                if (pending.size() > 9) pending.resize(9);
                std::cout << paint(Role::Accent, wantGoals ? "What do you want to do?" : "Next, going by what you just did:") << "\n";
                showList(pending, true);
                std::cout << paint(Role::Dim, "  Type the number to run it.") << "\n";
            }
            continue;
        }
        if (line == "hints on" || line == "hints off") {
            hintsOn = line == "hints on";
            std::cout << paint(Role::Dim, hintsOn ? "Hints are on." : "Hints are off.") << "\n";
            continue;
        }
        // new | new window | new N: independent copies of PolyShell in the same folder.
        if (line == "new" || line.rfind("new ", 0) == 0) {
            bool window = false;
            int count = 1;
            bool bad = false;
            for (const std::string& w : splitWords(line.substr(3))) {
                if (w == "window" || w == "win") window = true;
                else if (w == "tab") window = false;
                else if (w.find_first_not_of("0123456789") == std::string::npos && w.size() < 3) count = std::stoi(w);
                else bad = true;
            }
            if (bad || count < 1 || count > 20) {
                std::cout << "new | new window | new N (1-20)   opens independent PolyShells in this folder\n";
                continue;
            }
            newwin::Request req;
            req.exe = selfExePath(argv[0]);
            req.dir = currentDir.empty() ? std::filesystem::current_path().string() : currentDir;
            req.window = window;
            req.inWindowsTerminal = !envVar("WT_SESSION").empty();
            if (envVar("TERM_PROGRAM") == "vscode") {  // VS Code terminal: new tab inside VS Code
                req.inVSCode = true;
                req.inWindowsTerminal = false;
                if (envVar("TERM_PROGRAM_VERSION").find("insider") != std::string::npos) req.vscodeScheme = "vscode-insiders";
                std::string home = envVar(hostIsWindows ? "USERPROFILE" : "HOME");
                bool installed = false;
                std::error_code ec;
                for (const char* sub : {".vscode", ".vscode-insiders"})
                    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(home) / sub / "extensions", ec))
                        if (e.path().filename().string().rfind("gilbertzenner.polyshell-terminal", 0) == 0) installed = true;
                if (!installed && envVar("POLYSHELL_TEST_NEW").empty()) {
                    std::cout << "polyshell: for 'new' inside VS Code, install the helper once: pwsh <PolyShell folder>/vscode-extension/install.ps1, then reload the VS Code window\n";
                    continue;
                }
            }
            if (req.exe.empty()) { std::cout << "polyshell: cannot find my own program\n"; continue; }
            for (int i = 0; i < count; ++i) {
                if (!envVar("POLYSHELL_TEST_NEW").empty()) {
                    std::cout << "NEW: " << newwin::commandLine(newwin::buildArgv(req)) << "\n";
                    continue;
                }
                std::string err;
                if (!newwin::launch(req, err)) { std::cout << "polyshell: " << err << "\n"; break; }
                if (count > 1) std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            continue;
        }
        if (line == "exit" || line == "quit") break;
        if (line == "clean on" || line == "clean off") {
            cleanOn = line == "clean on";
            std::cout << paint(Role::Dim, cleanOn ? "Automatic cleaning is on." : "Automatic cleaning is off.") << "\n";
            continue;
        }
        // An open for/if/while/function/heredoc/quote/backslash: read more lines
        // (like bash's "> " prompt) and run the whole block as one line.
        if (direction != Direction::PowerShellToBash && (!autoMode || detectSyntax(line) != Syntax::PowerShell) &&
            bashInputIncomplete(line)) {
            std::string block = line;
            int blanks = 0;
            while (bashInputIncomplete(block) && blanks < 2) {
                std::optional<std::string> more = nextInput("> ");
                if (!more) break;
                blanks = trimBlanks(*more).empty() ? blanks + 1 : 0;
                block += "\n" + *more;
            }
            line = trimBlanks(joinBashBlock(block));
            if (line.empty()) continue;
        }
        // restart: the same PolyShell again, in the folder you are in now.
        if (line == "restart") {
            restart.exe = selfExePath(argv[0]);
            restart.cwd = currentDir.empty() ? std::filesystem::current_path().string() : currentDir;
            restart.want = !restart.exe.empty();
            if (restart.want) { std::cout << "polyshell: restarting...\n"; break; }
            std::cout << "polyshell: cannot find my own program\n";
            continue;
        }
        if (line == "gui" || line == "window") {
            namespace fs = std::filesystem;
            const std::string exeName = "polyshell-gui"
#if defined(_WIN32)
                                        ".exe"
#endif
                ;
            std::string self = selfExePath(argv[0]);
            std::vector<fs::path> cands;
            if (!self.empty()) cands.push_back(fs::path(self).parent_path() / exeName);
            for (const char* d : {"build-gui/Release", "build-gui", "build/Release", "build"})
                cands.push_back(fs::path(POLYSHELL_SOURCE_DIR) / d / exeName);
            std::string gui;
            for (const auto& c : cands) {
                std::error_code ec;
                if (fs::exists(c, ec)) { gui = c.string(); break; }
            }
            if (gui.empty()) {
                std::cout << "  polyshell-gui not found. Build it: cmake -S . -B build-gui -DPOLYSHELL_GUI=ON && cmake --build build-gui --config Release --target polyshell-gui\n";
                continue;
            }
            std::string where = currentDir.empty() ? fs::current_path().string() : currentDir;
            std::string err;
            if (newwin::launchDetached({gui, "--dir=" + where}, where, err)) std::cout << "  Window opened.\n";
            else std::cout << "  polyshell: " << err << "\n";
            continue;
        }
        if (line == "update" || line == "--update" || line == "update --build" || line == "--update --build") {
            // Taken before the update: the script may rename this running file.
            std::string selfBefore = selfExePath(argv[0]);
            int urc = runUpdate(argv[0], line.find("--build") != std::string::npos);
            if (urc == 0) {
                std::cout << "polyshell: update done, restarting...\n";
                restart.exe = selfBefore;
                restart.want = !restart.exe.empty();
                if (restart.want) break;
                std::cout << "polyshell: please start PolyShell again.\n";
            }
            continue;
        }

        if (line == "!!" || line == "sudo !!") {
            const auto& hist = editor.history();
            if (hist.empty()) {
                std::cout << "  Nothing to repeat yet.\n";
                continue;
            }
            line = (line == "sudo !!" ? "sudo " : "") + hist.back();
            std::cout << "  " << paint(Role::Dim, line) << "\n";
        }
        if (line == "history") {
            const auto& hist = editor.history();
            size_t from = hist.size() > 20 ? hist.size() - 20 : 0;
            for (size_t i = from; i < hist.size(); ++i) std::cout << "  " << paint(Role::Dim, std::to_string(i + 1)) << "  " << hist[i] << "\n";
            continue;
        }

        if (handleAliasCommand(line, config.aliases)) continue;
        line = expandAlias(line, config.aliases);

        if (line == "demo") {
            runDemo(backend, hostIsWindows, cli.dryRun);
            continue;
        }
        if (line == "demo list") {
            printWorkloadList();
            continue;
        }
        if (line.rfind("demo ", 0) == 0) {
            std::vector<std::string> dw = splitWords(trimBlanks(line.substr(5)));
            int dmode = 0;
            if (dw.size() > 1 && dw[1] == "play") dmode = 1;
            else if (dw.size() > 1 && dw[1] == "step") dmode = 2;
            if (dw.empty() || dw.size() > 2 || (dw.size() == 2 && dmode == 0)) {
                std::cout << "polyshell: usage: demo NAME [play|step]   (demo list shows the names)\n";
                continue;
            }
            runWorkloadDemo(backend, hostIsWindows, cli.dryRun, dw[0], dmode,
                            [&](const std::string& p) { return editor.readLine(p); });
            continue;
        }
        if (line == "guide") {
            langguide::runGuide([&](const std::string& p) { return editor.readLine(p); });
            continue;
        }
        if (line == "lorem" || line.rfind("lorem ", 0) == 0) {
            std::istringstream in(line.substr(5));
            int n = 0;
            std::string letters;
            if (!(in >> n) || n < 1 || n > 100000) {
                std::cout << "polyshell: usage: lorem N [letters]   (N words, 1-100000; letters = allowed first letters)\n";
                continue;
            }
            in >> letters;
            std::mt19937 rng{std::random_device{}()};
            std::cout << tools::lorem(n, letters, rng) << "\n";
            continue;
        }
        if (line == "pw" || line == "genpw" || line.rfind("pw ", 0) == 0 || line.rfind("genpw ", 0) == 0) {
            std::istringstream in(line.substr(line[0] == 'g' ? 5 : 2));
            int len = 16;
            std::string setName, tok;
            bool bad = false;
            while (in >> tok) {
                if (!tok.empty() && std::isdigit(static_cast<unsigned char>(tok[0]))) {
                    try { len = std::stoi(tok); } catch (...) { bad = true; }
                } else {
                    setName = tok;
                }
            }
            std::string chars = tools::charset(setName);
            if (bad || len < 1 || len > 1024 || chars.empty()) {
                std::cout << "polyshell: usage: pw [length] [stable|lower|mixed|numpad|digits|ascii]   (default 16, stable)\n";
                continue;
            }
            std::cout << tools::password(chars, len) << "\n";
            std::cout << paint(Role::Dim, "  " + std::to_string(static_cast<int>(tools::entropyBits(chars.size(), len))) +
                                              " bits, " + std::to_string(chars.size()) + " possible characters per position") << "\n";
            continue;
        }
        if (line == "compare" || line.rfind("compare ", 0) == 0) {
            std::vector<std::string> cw = splitQuoted(line.substr(7));
            if (cw.size() != 2) {
                std::cout << "polyshell: usage: compare FOLDER_A FOLDER_B\n";
                continue;
            }
            std::error_code ec;
            if (!std::filesystem::is_directory(std::filesystem::u8path(cw[0]), ec) ||
                !std::filesystem::is_directory(std::filesystem::u8path(cw[1]), ec)) {
                std::cout << "polyshell: compare: both arguments must be existing folders\n";
                continue;
            }
            std::cout << tools::compareReport(cw[0], cw[1], tools::compareFolders(cw[0], cw[1]));
            continue;
        }
        if (line == "rmnm" || line.rfind("rmnm ", 0) == 0) {
            std::vector<std::string> rw = splitQuoted(line.substr(4));
            if (rw.size() > 1) {
                std::cout << "polyshell: usage: rmnm [folder]   (quote paths with spaces)\n";
                continue;
            }
            std::string root = rw.empty() ? "." : rw[0];
            std::vector<std::string> found = tools::findNodeModules(root);
            if (found.empty()) {
                std::cout << "No node_modules folders directly inside the subfolders of " << root << "\n";
                continue;
            }
            for (const auto& f : found) std::cout << "  " << f << "\n";
            std::optional<std::string> ok = editor.readLine(paint(Role::Error, "  Delete these " + std::to_string(found.size()) +
                                                                                 " folders for good?") + " [y/N] ");
            if (!ok || (*ok != "y" && *ok != "Y")) { std::cout << "Cancelled, nothing deleted.\n"; continue; }
            std::vector<std::string> failed;
            size_t removed = tools::removeFolders(found, failed);
            std::cout << "Deleted " << removed << " of " << found.size() << " folders.\n";
            for (const auto& f : failed) std::cout << "  could not delete: " << f << "\n";
            continue;
        }
        // ship MESSAGE: add, commit, push as planned steps; a failing step drops the rest.
        if (line == "ship" || line.rfind("ship ", 0) == 0) {
            std::vector<std::string> sw = splitQuoted(line.substr(4));
            if (sw.empty()) {
                std::cout << "polyshell: usage: ship MESSAGE   (git add . | git commit -m MESSAGE | git push)\n";
                continue;
            }
            std::string msg;
            for (const auto& w : sw) msg += (msg.empty() ? "" : " ") + w;
            std::string quoted = "'";
            for (char c : msg) {
                if (c == '\'') quoted += hostIsWindows ? "''" : "'\\''";
                else quoted += c;
            }
            quoted += "'";
            injected.assign({"git add .", "git commit -m " + quoted, "git push"});
            continue;
        }
        // mkrepo: creates a private GitHub repo named like the current folder, sets origin and pushes.
        if (line == "mkrepo") {
            if (hostIsWindows)
                injected.assign({"$env:PATH += \";C:\\Program Files\\GitHub CLI\"",
                                 "gh repo create (Get-Item .).Name --private --source . --remote origin --push"});
            else
                injected.assign({"gh repo create \"$(basename \"$PWD\")\" --private --source . --remote origin --push"});
            continue;
        }
        // The explainer: pick a feature, get it explained with examples, or start a wizard.
        // Wizards hand back finished lines (alias ..., exec add ...) that run through this loop like typed ones.
        auto explainerAsk = [&](const std::string& p) -> std::optional<std::string> {
            std::optional<std::string> r = editor.readLine(p);
            if (r) editor.forgetLast(*r);
            return r;
        };
        const explainer::Context explainerCtx{config.scriptDirs, currentDir};
        if (line == "ideas" || line == "help") {
            if (!stdoutIsTerminal()) { printIdeas(); continue; }
            std::vector<std::string> steps = explainer::runMenu(explainerAsk, explainerCtx);
            injected.assign(steps.begin(), steps.end());
            continue;
        }
        if (line == "help all") {
            printIdeas();
            continue;
        }
        if (line == "wizard" || line.rfind("wizard ", 0) == 0) {
            std::vector<std::string> steps = explainer::runWizard(line.size() > 7 ? trimBlanks(line.substr(7)) : "", explainerAsk, explainerCtx);
            injected.assign(steps.begin(), steps.end());
            continue;
        }
        if (line == "explain" || line.rfind("explain ", 0) == 0) {
            std::string what = line.size() > 8 ? trimBlanks(line.substr(8)) : "";
            if (what.empty()) { std::cout << "Usage: explain <command>   e.g. explain tar -xzf a.tgz\n"; continue; }
            std::cout << "\n";
            if (auto phrase = phraseToBash(what)) {
                std::cout << "  " << paint(Role::Dim, "plain sentence, same as:") << " " << paint(Role::Translated, *phrase) << "\n";
                what = *phrase;
            }
            for (const auto& l : explain::explainCommand(what)) {
                std::string pad(2 + l.indent * 2, ' ');
                std::cout << pad << paint(l.indent == 0 ? Role::Typed : Role::Accent, l.token) << "  "
                          << paint(Role::Dim, l.meaning) << "\n";
            }
            std::cout << "\n";
            continue;
        }
        if (line.rfind("help ", 0) == 0 && line != "help words") {
            std::string topic = trimBlanks(line.substr(5));
            if (printCommandHelp(topic)) continue;
            if (!topic.empty() && !std::isdigit(static_cast<unsigned char>(topic[0]))) {
                if (const explainer::Topic* et = explainer::findTopic(topic)) { explainer::showTopic(*et); continue; }
            }
            // anything else (help Get-Process ...) goes to the backend as before
        }
        if (line == "help words") {
            std::cout << "Einfache Sätze, die PolyShell versteht:\n";
            for (const auto& h : phraseHelp()) std::cout << "  " << paint(Role::Typed, h) << "\n";
            continue;
        }
        if (line == "theme" || line.rfind("theme ", 0) == 0) {
            std::string name = trimBlanks(line.substr(5));
            if (name.empty()) printThemes();
            else if (setTheme(name)) std::cout << "Theme: " << paint(Role::Typed, name) << " " << paint(Role::Dim, "(saved)") << "\n";
            else printThemes();
            continue;
        }
        if (line == "sethome" || line.rfind("sethome ", 0) == 0) {
            std::string arg = normalizeConfigPath(line.size() > 8 ? line.substr(8) : "");
            if (arg == "off") {
                saveStartDir("");
                std::cout << "Home folder: " << paint(Role::Dim, "removed (PolyShell starts where it is launched)") << "\n";
                continue;
            }
            std::string target = arg.empty() ? currentDir : arg;
            std::error_code hec;
            if (target.empty() || !std::filesystem::is_directory(target, hec)) {
                std::cout << "polyshell: '" << target << "' is not a folder\n";
            } else if (saveStartDir(std::filesystem::absolute(target, hec).string())) {
                std::cout << "Home folder: " << paint(Role::Typed, std::filesystem::absolute(target, hec).string())
                          << " " << paint(Role::Dim, "(saved, PolyShell now always starts here; sethome off = undo)") << "\n";
            } else {
                std::cout << "polyshell: could not write ~/.polyshellrc\n";
            }
            continue;
        }
        // "exec add|remove|list" manages the script folders; "exec NAME" falls through to the script lookup below.
        auto execVerb = [&](const char* v) {  // whole word only: "exec remove-comments-from-file" is a script, not "exec remove"
            std::string p = std::string("exec ") + v;
            return line.rfind(p, 0) == 0 && (line.size() == p.size() || line[p.size()] == ' ');
        };
        if (line == "exec" || line == "exec list" || execVerb("add") || execVerb("remove")) {
            std::string rest = trimBlanks(line.substr(4));
            std::string verb = rest.substr(0, rest.find(' '));
            if (rest.empty() || verb == "list") {
                if (config.scriptDirs.empty()) std::cout << "No script folders yet. Add one: exec add C:/dev/scripts\n";
                for (const auto& d : config.scriptDirs) std::cout << "  " << d << "\n";
                continue;
            }
            bool isAdd = verb == "add", isRemove = verb == "remove";
            if (!isAdd && !isRemove) { std::cout << "Usage: exec add FOLDER | exec remove FOLDER | exec list\n"; continue; }
            std::string arg = normalizeConfigPath(trimBlanks(rest.substr(verb.size())));
            std::error_code sec;
            if (arg.empty() || arg == ".") arg = currentDir;
            if (isAdd) {
                if (!std::filesystem::is_directory(arg, sec)) { std::cout << "polyshell: '" << arg << "' is not a folder\n"; continue; }
                arg = std::filesystem::absolute(arg, sec).string();
                if (std::find(config.scriptDirs.begin(), config.scriptDirs.end(), arg) != config.scriptDirs.end()) {
                    std::cout << "Already a script folder: " << arg << "\n";
                } else if (saveScriptDir(arg)) {
                    config.scriptDirs.push_back(arg);
                    std::cout << "Script folder: " << paint(Role::Typed, arg) << " " << paint(Role::Dim, "(saved; now 'exec NAME' finds scripts there)") << "\n";
                } else {
                    std::cout << "polyshell: could not write ~/.polyshellrc\n";
                }
            } else {
                arg = std::filesystem::absolute(arg, sec).string();  // same spelling as when it was added
                auto it = std::find(config.scriptDirs.begin(), config.scriptDirs.end(), arg);
                if (it == config.scriptDirs.end() || !removeScriptDir(arg)) { std::cout << "Not in the list: " << arg << "\n"; continue; }
                config.scriptDirs.erase(it);
                std::cout << "Script folder removed: " << arg << "\n";
            }
            continue;
        }
        if (line == "cards on" || line == "cards off") {
            cardsOn = line == "cards on";
            std::cout << paint(Role::Dim, cardsOn ? "Translation line is on." : "Translation line is off.") << "\n";
            continue;
        }
        // The backend shell's output is piped, so its own Clear-Host has no console
        // handle ("Das Handle ist ungültig"); clear our terminal directly.
        if (line == "clear" || line == "cls" || line == "Clear-Host") {
            std::cout << "\x1b[2J\x1b[3J\x1b[H" << std::flush;
            linesSinceClear = 0;
            continue;
        }
        // C/C++ Compiler: `cc file.cpp` or `compile file.cpp -o exe`
        if (line.rfind("cc ", 0) == 0 || line.rfind("cc\t", 0) == 0 ||
            line.rfind("compile ", 0) == 0 || line.rfind("compile\t", 0) == 0) {
            std::string cmd = line.rfind("compile", 0) == 0 ? "compile" : "cc";
            std::string args = trimBlanks(line.substr(cmd.size()));
            std::vector<std::string> argList = splitQuoted(args);

            if (!argList.empty() && (argList[0] == "--setup" || argList[0] == "-S")) {
                setupCompiler();
                continue;
            }

            if (argList.empty()) {
                std::cout << "Usage: " << cmd << " <source.cpp> [-o output] [-std=c++XX] [flags]\n";
                std::cout << "       " << cmd << " --setup    (auto-install compiler)\n";
                std::cout << "Example: " << cmd << " hello.cpp\n";
                std::cout << "Example: " << cmd << " game.cpp -o game.exe -std=c++17 -O2\n";
                continue;
            }
            if (!ensureCompilerAvailable()) {
                std::cout << "\n💡 Tip: Run 'compile --setup' to auto-install a compiler\n";
                continue;
            }
            CompileOptions opts = parseCompileCommand(argList);
            int result = executeCompile(opts);
            continue;
        }
        // GNU Make: `make` or `make target`
        if (line == "make" || line.rfind("make ", 0) == 0 || line.rfind("make\t", 0) == 0) {
            std::string args = trimBlanks(line.substr(4));
            std::vector<std::string> argList = splitQuoted(args);
            runMake(argList, currentDir);
            continue;
        }
        if (line == "jobs" || line.rfind("jobs ", 0) == 0) {
            std::string arg = line.size() > 5 ? line.substr(5) : "";
            std::string word = arg.substr(0, arg.find(' '));
            int id = 0;
            try { id = std::stoi(arg.substr(arg.find(' ') == std::string::npos ? arg.size() : arg.find(' ') + 1)); } catch (...) {}
            if (arg.empty()) {
                std::cout << jobs.list();
            } else if ((word == "stop" || word == "show") && id > 0) {
                if (word == "stop") {
                    if (jobs.stop(id)) std::cout << paint(Role::Dim, "Stopping job " + std::to_string(id) + "...") << "\n";
                    else std::cout << "No job " << id << "\n";
                } else {
                    std::string out = jobs.show(id);
                    std::cout << (out.empty() ? "No job " + std::to_string(id) + "\n" : out);
                }
            } else {
                std::cout << "jobs | jobs show N | jobs stop N\n";
            }
            continue;
        }
        if (line == "unknown-log") {
            printFailureLog();
            continue;
        }
        if (line == "terminal-profile") {
            runTerminalProfile(selfExePath(argv[0]));
            continue;
        }
        // A trailing & (but not &&) runs the command alongside, in a shell of its own.
        bool background = false;
        if (line.size() > 4 && line.compare(0, 4, "now ") == 0) {  // "now CMD" = same as "CMD &"
            line.erase(0, line.find_first_not_of(' ', 4) == std::string::npos ? line.size() : line.find_first_not_of(' ', 4));
            if (line.empty()) continue;
            background = true;
        }
        if (line.size() > 1 && line.back() == '&' && line[line.size() - 2] != '&') {
            line.pop_back();
            while (!line.empty() && line.back() == ' ') line.pop_back();
            if (line.empty()) continue;
            background = true;
        }
        // "exec deploy" runs deploy.ps1 (any known extension) from the script_dir= folders.
        if (auto found = codeScriptLine(line, config.scriptDirs, currentDir, hostIsWindows)) {
            line = *found;
        } else if (line.rfind("exec ", 0) == 0) {
            std::string want = trimBlanks(line.substr(5));
            std::string wantName = want.substr(0, want.find_first_of(" \t"));
            std::cout << "polyshell: no script '" << wantName << "' in your script folders or in " << currentDir << " (see: exec list)\n";
            // Hint: the script may sit in a subfolder of the current folder (e.g. WebApps\whatsit\rebuild-all.ps1).
            std::vector<std::string> hits;
            std::error_code hec;
            if (!currentDir.empty() && !wantName.empty() && wantName.find_first_of("/\\") == std::string::npos) {
                for (const auto& sub : std::filesystem::directory_iterator(currentDir, hec)) {
                    std::error_code sec;
                    if (!sub.is_directory(sec)) continue;
                    for (const char* ext : {".ps1", ".sh", ".py", ".js", ".alb", ".bat", ".cmd"}) {
                        std::string cand = wantName.find('.') == std::string::npos ? wantName + ext : wantName;
                        if (std::filesystem::is_regular_file(sub.path() / cand, sec)) { hits.push_back(sub.path().filename().string() + "/" + cand); break; }
                    }
                }
            }
            if (!hits.empty()) {
                std::cout << "  found in a subfolder - cd there, or run it with its path:\n";
                for (const auto& h : hits) std::cout << "    exec " << h << "\n";
            }
            continue;
        }
        bool fromPhrase = false;
        if (auto phrase = phraseToBash(line)) {
            line = *phrase;
            fromPhrase = true;
        }

        {  // cd / go ignore case ("CD src", "Go src"); the folder name keeps its case
            size_t w = line.find_first_of(" \t");
            std::string head = line.substr(0, w);
            for (char& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (head == "cd" || head == "go") line = head + (w == std::string::npos ? "" : line.substr(w));
        }

        line = goToCd(line);
        if (line == "cd -") {
            if (prevDir.empty()) { std::cout << "polyshell: no previous folder yet\n"; continue; }
            line = "cd \"" + prevDir + "\"";
        }
        if (line == "go") {  // alone: pick from the recently visited folders
            std::vector<std::string> recent;
            for (const auto& d : workdir::loadRecent(recentFile))
                if (d != currentDir) recent.push_back(d);
            if (recent.empty()) { std::cout << "polyshell: no recent folders yet (they are remembered when you cd)\n"; continue; }
            for (size_t i = 0; i < recent.size(); ++i) std::cout << "  " << (i + 1) << ") " << recent[i] << "\n";
            std::optional<std::string> pick = editor.readLine("number (Enter = cancel)> ");
            if (!pick) continue;
            std::string p = trimBlanks(*pick);
            if (p.empty() || p.size() > 3 || p.find_first_not_of("0123456789") != std::string::npos) continue;
            size_t n = std::stoul(p);
            if (n < 1 || n > recent.size()) continue;
            line = "cd \"" + recent[n - 1] + "\"";
        }
        line = arrowToPipe(line);
        line = expandDashPaths(line, hostIsWindows, direction == Direction::PowerShellToBash);
        bool isCd = !line.empty() && line.rfind("cd", 0) == 0 && (line.size() == 2 || line[2] == ' ');
        bool isMcd = line.rfind("mcd ", 0) == 0;  // mkdir + cd: refresh the tracked folder afterwards
        if (isCd) line = normalizeDrivePath(line, hostIsWindows, direction == Direction::PowerShellToBash);
        if (isCd && !cli.dryRun) {
            line = applySmartCd(line, currentDir, indexRoots, !config.indexRoots.empty(), dirIndex, dirIndexReady, editor, config.cdAliases);
            if (line.empty()) continue; // handled in-place (--reindex, or no match found)
        }

        // lineDir == nullopt means "already native, pass through unchanged".
        Syntax detected = Syntax::Neutral;
        std::optional<Direction> lineDir = direction;
        if (autoMode) {
            detected = detectSyntax(line);
            lineDir = planTranslation(detected, hostIsWindows);
        }
        if (fromPhrase) lineDir = planTranslation(Syntax::Bash, hostIsWindows);
        // A plain call of a script file picks its interpreter by extension.
        std::optional<ScriptCall> script = fromPhrase ? std::nullopt : scriptCall(line, currentDir, hostIsWindows);
        if (script && script->missing) {
            std::cout << "polyshell: '" << script->interpreter << "' is needed for this file but not found on PATH\n";
            continue;
        }
        if (script) lineDir = std::nullopt;
        std::string translated = script ? script->command : lineDir ? translateLine(line, *lineDir) : line;
        if (translated.empty()) continue;
        // Scripts inside a longer line (cd x && deploy.ps1, build.ps1 | tee log) also need no "./".
        bool scriptInLine = false;
        if (!script && !fromPhrase) {
            if (auto inner = scriptCallsIn(translated, currentDir, hostIsWindows)) {
                if (inner->missing) {
                    std::cout << "polyshell: '" << inner->interpreter << "' is needed for this file but not found on PATH\n";
                    continue;
                }
                translated = inner->command;
                scriptInLine = true;
            }
        }

        bool changed = translated != line || fromPhrase;
        if (verbose || cli.dryRun || (cardsOn && changed)) {
            std::cout << "  " << paint(Role::Dim, kArrow) << " ";
            if (fromPhrase) {
                std::cout << paint(Role::Phrase, "sentence") << " ";
            } else if (script || scriptInLine) {
                std::cout << paint(Role::Phrase, "script") << " ";
            } else if (autoMode && detected != Syntax::Neutral) {
                Role r = detected == Syntax::Bash ? Role::Bash : detected == Syntax::PowerShell ? Role::Pwsh : Role::Dim;
                std::cout << paint(r, std::string(syntaxName(detected)) + (lineDir ? "" : ", native")) << " ";
            }
            std::cout << paint(Role::Translated, translated) << "\n";
        }
        sessionCmds.push_back(line);
        if (sessionCmds.size() > 200) sessionCmds.erase(sessionCmds.begin(), sessionCmds.begin() + 100);
        if (cli.dryRun) {
            showHint();
            continue;
        }

        if (background) {
            if (isCd || isInteractiveCommand(translated)) {
                std::cout << "polyshell: this command cannot run in the background\n";
                continue;
            }
            int id = jobs.start(translated, currentDir);
            std::cout << "  " << paint(Role::Accent, "[" + std::to_string(id) + "]") << " "
                      << paint(Role::Dim, "running in the background \xC2\xB7 jobs = list, jobs stop " + std::to_string(id) + " = end it") << "\n";
            continue;
        }

        if (isInteractiveCommand(translated)) {
            runInTerminal(translated, currentDir);
            std::cout << "\n";
            continue;
        }

        setWindowTitle(line);
        auto started = std::chrono::steady_clock::now();
        std::string output;
        bool streamed = false;
        typeAhead.start();
        {
            Spinner spinner(&typeAhead);
            // A script's (or dev server's) output is shown while it runs. For other commands the first
            // chunk is held back; only when more output follows after 400 ms does it go live. Short
            // commands (and ones that fail in one burst) keep the friendly error display.
            bool live = script || scriptInLine || isLongRunning(line);
            std::string held;
            output = backend.run(translated, [&](const std::string& chunk) {
                std::string c = chunk;
                c.erase(std::remove(c.begin(), c.end(), '\r'), c.end());
                if (!live) {
                    bool late = std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(400);
                    if (!late || held.empty()) { held += c; return; }
                    live = true;
                    c = held + c;
                    held.clear();
                }
                spinner.finish();
                typeAhead.write(c);
                streamed = true;
            });
        }
        typeAhead.stop();
        if (backend.interrupted()) {
            // Ctrl+C: the backend shell and the script are gone. Start it again in the old folder.
            if (!output.empty() && output.back() != '\n') std::cout << '\n';
            std::cout << "  " << paint(Role::Error, "^C") << " " << paint(Role::Dim, "interrupted") << "\n";
            injected.clear();
            if (size_t dropped = typeAhead.clear())
                std::cout << "  " << paint(Role::Dim, std::to_string(dropped) + " queued command" + (dropped == 1 ? "" : "s") + " dropped") << "\n";
            if (!backend.restart()) {
                std::cerr << "polyshell: could not restart the backend shell\n";
                break;
            }
            initBackend();
            if (!currentDir.empty()) backend.run("cd \"" + currentDir + "\"");
            continue;
        }
        auto elapsed = std::chrono::steady_clock::now() - started;
        int exitCode = backend.lastExitCode();
        output.erase(std::remove(output.begin(), output.end(), '\r'), output.end()); // CRLF -> LF (console adds its own)

        if (lineDir && *lineDir == Direction::BashToPowerShell && translated != line) {
            for (const auto& f : droppedFlags(line)) appendLog(line, translated, "flag ignored: " + f);
        }
        if (lineDir && translated != line) {  // local file only, nothing is sent
            std::string raw = stripAnsi(output);
            size_t s = raw.find_first_not_of("\r\n ");
            if (s != std::string::npos) logFailure(line, translated, raw.substr(s, raw.find_first_of("\r\n", s) - s));
        }
        // A script's output is always shown as it is; the friendly error summary would hide it.
        const bool isScriptRun = script || scriptInLine;
        std::optional<std::string> friendly = (streamed || isScriptRun) ? std::nullopt : friendlyError(output, completionWords);
        if (streamed) {
            if (!output.empty() && output.back() != '\n') std::cout << '\n';
        } else if (friendly) {
            std::cout << *friendly;
            std::string raw = stripAnsi(output);
            size_t s = raw.find_first_not_of("\r\n ");
            size_t e = s == std::string::npos ? s : raw.find_first_of("\r\n", s);
            std::string firstError = s == std::string::npos ? "" : raw.substr(s, e == std::string::npos ? std::string::npos : e - s);
            if (s != std::string::npos) std::cout << "  " << paint(Role::Dim, firstError) << "\n";
        } else {
            std::cout << output;
            if (!output.empty() && output.back() != '\n') std::cout << '\n';
        }
        bool failed = friendly || exitCode != 0;
        // Scripts always get a status line (also when plain or piped, also on success); other commands only in colour.
        if (isScriptRun || colorLevel() != ColorLevel::Plain)
            std::cout << "  " << (failed ? paint(Role::Error, kCross) + " " : isScriptRun ? paint(Role::Ok, kCheck) + " " : std::string())
                      << (!friendly && (exitCode != 0 || isScriptRun) ? paint(Role::Dim, "exit " + std::to_string(exitCode) + " \xC2\xB7 ") : std::string())
                      << paint(Role::Dim, formatElapsed(elapsed) + " \xC2\xB7 " + finishedAt()) << "\n";

        if (isCd || isMcd) {
            std::string before = currentDir;
            currentDir = queryCwd(backend, direction);
            if (!before.empty() && before != currentDir) prevDir = before;
            if (!currentDir.empty()) workdir::pushRecent(recentFile, currentDir);
        }
        if (config.notifyAfter > 0 && colorLevel() != ColorLevel::Plain &&
            elapsed >= std::chrono::seconds(config.notifyAfter))
            std::cout << '\a' << std::flush;

        if (failed &&!injected.empty()) {
            std::cout << "  " << paint(Role::Dim, std::to_string(injected.size()) + " planned step" + (injected.size() == 1 ? "" : "s") + " dropped after the error") << "\n";
            injected.clear();
        }
        linesSinceClear += static_cast<size_t>(std::count(output.begin(), output.end(), '\n')) + 2;
        if (!failed) showHint();
    }

    if (cli.once && !cli.onceCwdFile.empty()) {
        std::ofstream cwdFile(cli.onceCwdFile, std::ios::binary | std::ios::trunc);
        cwdFile << currentDir;
    }
    return 0;
}
