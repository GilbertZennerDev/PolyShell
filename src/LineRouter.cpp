#include "LineRouter.h"

#include <cctype>
#include <sstream>
#include <unordered_set>

#include "Util.h"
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

}  // namespace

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
