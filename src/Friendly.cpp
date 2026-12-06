#include "Friendly.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "Theme.h"

namespace {

std::string lowerCase(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains(const std::string& hay, const char* needle) { return hay.find(needle) != std::string::npos; }

// The offending name: pwsh starts its message with "name: ..." / "name : ...";
// otherwise the first quoted piece ("..." '...' or German „...“).
std::string firstQuoted(const std::string& s, bool headFirst = true) {
    size_t colon = headFirst ? s.find(':') : std::string::npos;
    if (colon != std::string::npos) {
        std::string head = s.substr(0, colon);
        while (!head.empty() && head.back() == ' ') head.pop_back();
        size_t start = head.find_first_not_of("\r\n ");
        if (start != std::string::npos) head = head.substr(start);
        if (!head.empty() && head.find(' ') == std::string::npos) return head;
    }
    for (const char* open : {"\xE2\x80\x9E", "\xE2\x80\x98", "\xE2\x80\x9C"}) {
        size_t o = s.find(open);
        if (o == std::string::npos) continue;
        o += 3;
        size_t c = s.find_first_of("\xE2", o);
        if (c != std::string::npos) return s.substr(o, c - o);
    }
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"' || s[i] == '\'') {
            size_t end = s.find(s[i], i + 1);
            if (end != std::string::npos) return s.substr(i + 1, end - i - 1);
        }
    }
    return "";
}

size_t editDistance(const std::string& a, const std::string& b) {
    // Optimal string alignment: a swapped pair of letters ("grpe") counts as 1.
    std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1));
    for (size_t i = 0; i <= a.size(); ++i) d[i][0] = i;
    for (size_t j = 0; j <= b.size(); ++j) d[0][j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t sub = d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, sub});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    }
    return d[a.size()][b.size()];
}

// A shell's own error starts the output: "name: message", "name : message" or
// the bare English wording. Output that merely contains such text (an echo, a
// file's contents further down) is not an error of ours.
bool looksLikeShellError(const std::string& line) {
    if (line.rfind("The term", 0) == 0 || line.rfind("Cannot find path", 0) == 0) return true;
    size_t colon = line.find(':');
    if (colon == std::string::npos) return false;
    std::string head = line.substr(0, colon);
    while (!head.empty() && head.back() == ' ') head.pop_back();
    return !head.empty() && head.find(' ') == std::string::npos;
}

std::string hintLine(const std::string& text) { return "  " + paint(Role::Dim, text) + "\n"; }

} // namespace

std::string stripAnsi(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b') {
            ++i;
            if (i < s.size() && s[i] == '[') {
                ++i;
                while (i < s.size() && !std::isalpha(static_cast<unsigned char>(s[i]))) ++i;
            }
            continue;
        }
        out += s[i];
    }
    return out;
}

std::vector<std::string> closestCommands(const std::string& name, const std::vector<std::string>& known) {
    std::string n = lowerCase(name);
    if (n.size() < 2) return {};
    size_t limit = n.size() <= 3 ? 1 : 2;
    std::vector<std::pair<size_t, std::string>> found;
    for (const auto& k : known) {
        size_t d = editDistance(n, lowerCase(k));
        if (d > 0 && d <= limit) found.emplace_back(d, k);
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    std::vector<std::string> out;
    for (const auto& f : found) {
        if (out.size() == 3) break;
        out.push_back(f.second);
    }
    return out;
}

std::optional<std::string> friendlyError(const std::string& output, const std::vector<std::string>& knownCommands) {
    std::string text = stripAnsi(output);
    if (std::count(text.begin(), text.end(), '\n') > 6) return std::nullopt; // real output, not a short error

    size_t firstStart = text.find_first_not_of("\r\n ");
    if (firstStart == std::string::npos) return std::nullopt;
    size_t firstEnd = text.find_first_of("\r\n", firstStart);
    std::string first = text.substr(firstStart, firstEnd == std::string::npos ? std::string::npos : firstEnd - firstStart);
    if (!looksLikeShellError(first)) return std::nullopt;

    std::string name;
    bool unknownCommand = false, missingPath = false;

    if (contains(first, "wird nicht als Name eines Cmdlets") || contains(first, "is not recognized as a name of a cmdlet") ||
        contains(first, "is not recognized as the name of a cmdlet")) {
        unknownCommand = true;
        name = firstQuoted(text);
    } else if (contains(first, ": command not found")) {
        unknownCommand = true;
        size_t pos = text.find(": command not found");
        if (pos != std::string::npos) {
            size_t start = text.rfind(' ', pos);
            size_t colon = text.rfind(':', pos - 1);
            size_t from = std::max(start == std::string::npos ? 0 : start + 1, colon == std::string::npos ? 0 : colon + 2);
            name = text.substr(from, pos - from);
        }
    } else if (contains(first, "wurde nicht gefunden, da er nicht vorhanden ist") || contains(first, "Cannot find path") ||
               contains(first, ": No such file or directory")) {
        missingPath = true;
        name = firstQuoted(first, false);
        if (name.empty()) {
            size_t pos = text.find(": No such file or directory");
            if (pos != std::string::npos) {
                size_t from = text.rfind(' ', pos);
                name = text.substr(from == std::string::npos ? 0 : from + 1, pos - (from == std::string::npos ? 0 : from + 1));
            }
        }
    } else {
        return std::nullopt;
    }

    std::string msg;
    if (unknownCommand) {
        msg += paint(Role::Error, "\xE2\x9C\x97 I don't know the command") + (name.empty() ? "" : " " + bold(name)) + "\n";
        auto close = closestCommands(name, knownCommands);
        if (!close.empty()) {
            std::string list;
            for (size_t i = 0; i < close.size(); ++i) list += (i ? ", " : "") + close[i];
            msg += "  Did you mean: " + paint(Role::Typed, list) + "?\n";
        }
        msg += hintLine("Type 'help' to have features explained, or 'help words' for plain sentences.");
    } else {
        msg += paint(Role::Error, "\xE2\x9C\x97 Not found:") + (name.empty() ? "" : " " + bold(name)) + "\n";
        msg += hintLine("Type 'list files' to see what is in this folder.");
    }
    return msg;
}
