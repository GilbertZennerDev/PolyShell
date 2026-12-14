#include "LineRouter.h"

#include <cctype>
#include <filesystem>
#include <sstream>
#include <unordered_set>

#include "Util.h"
#include "Config.h"
#include "Phrases.h"
#include "Translator.h"
#include "CommandClean.h"
#include "SyntaxDetect.h"

namespace {

// `go x` means `cd x`, but real Go toolchain calls stay untouched.
std::string goToCd(const std::string& line) {
    std::istringstream ss(line);
    std::string head, first;
    ss >> head >> first;
    if (head != "go" || first.empty() || first[0] == '-') return line;
    static const std::unordered_set<std::string> goTools = {
        "build", "run", "test", "mod", "get", "install", "fmt", "vet", "version", "env", "help", "clean",
        "generate", "list", "tool", "work", "doc", "fix", "bug"};
    if (goTools.count(first)) return line;
    return "cd" + line.substr(line.find("go") + 2);
}

std::string firstWord(const std::string& line) {
    size_t w = line.find_first_of(" 	");
    return line.substr(0, w);
}

// A plain folder word (not a path, not "..", not a flag): `cd src`, `cd avs*modern`.
bool isBareName(const std::string& a) {
    return !a.empty() && a != "-" && a[0] != '-' && a[0] != '~' && a[0] != '.' && a[0] != '"' && a[0] != '\'' &&
           a.find_first_of("/\\:$") == std::string::npos;
}

}  // namespace

bool isOwnCommand(const std::string& line) {
    static const std::unordered_set<std::string> alwaysOwn = {
        "next", "goals", "new", "gui", "window", "update", "--update", "history", "demo", "guide", "lorem", "pw", "genpw",
        "compare", "rmnm", "ship", "mkrepo", "ideas", "help", "wizard", "explain", "theme", "sethome", "exec", "make",
        "jobs", "unknown-log", "terminal-profile", "autoclear", "alias", "unalias"};
    const std::string head = firstWord(line);
    const std::string rest = util::trim(line.substr(head.size()));
    if (alwaysOwn.count(head)) return true;
    if (head == "hints" || head == "cards" || head == "clean") return rest == "on" || rest == "off";
    if (head == "go") return rest.empty();  // alone: pick from the recent folders
    if (head == "cd") {
        if (rest.empty() || rest.find(' ') != std::string::npos) return rest.rfind("--alias", 0) == 0 || rest.rfind("--unalias", 0) == 0;
        return rest[0] == '-' ? rest != "-" : isBareName(rest);
    }
    return false;
}

Routed routeLine(const std::string& raw, bool hostIsWindows) {
    Routed r;
    std::string line = util::trim(raw);
    if (line.empty()) return r;

    std::vector<std::string> fixes;
    std::string cleaned = cleanCommand(line, &fixes);
    if (cleaned != line && !cleaned.empty() && !fixes.empty()) {
        std::string what;
        for (const auto& f : fixes) what += (what.empty() ? "" : ", ") + f;
        r.notes.push_back("cleaned (" + what + "): " + cleaned);
        line = cleaned;
    }
    if (line.empty()) return r;
    if (line == "clear" || line == "cls") {
        r.action = Routed::Action::Clear;
        return r;
    }

    {
        Config cfg = loadConfig();
        std::string first = firstWord(line);
        auto al = cfg.aliases.find(first);
        if (al != cfg.aliases.end() && line != "alias" && first != "unalias") {
            std::error_code ec;
            if (first == line && std::filesystem::is_directory(al->second, ec)) line = "cd \"" + al->second + "\"";
            else line = al->second + line.substr(first.size());
            r.notes.push_back("alias: " + line);
        }
    }
    {
        size_t w0 = line.find_first_of(" 	");
        std::string h0 = line.substr(0, w0);
        for (char& c : h0) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (h0 == "cd" || h0 == "go") line = h0 + (w0 == std::string::npos ? "" : line.substr(w0));
    }
    line = goToCd(line);
    if (line == "exit" || line == "quit" || line == "restart") {
        r.notes.push_back(line == "restart" ? "restart is for the console; close the window to start over."
                                            : "Close the window to quit (Ctrl+Q or the X).");
        return r;
    }
    if (line == "Clear-Host") {
        r.action = Routed::Action::Clear;
        return r;
    }
    if (isOwnCommand(line)) {
        r.action = Routed::Action::Own;
        r.command = line;
        return r;
    }

    bool fromPhrase = false;
    if (auto phrase = phraseToBash(line)) {
        line = *phrase;
        fromPhrase = true;
    }
    size_t w = line.find_first_of(" \t");
    std::string head = line.substr(0, w);
    for (char& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (head == "cd" || head == "go") line = head + (w == std::string::npos ? "" : line.substr(w));
    line = goToCd(line);
    line = arrowToPipe(line);

    Syntax detected = fromPhrase ? Syntax::Bash : detectSyntax(line);
    auto dir = planTranslation(detected, hostIsWindows);
    std::string translated = dir ? translateLine(line, *dir) : line;
    if (translated.empty()) return r;
    if (translated != line) r.notes.push_back("\xE2\x86\xB3 " + translated);  // "↳ "
    r.action = Routed::Action::Run;
    r.command = translated;
    return r;
}
