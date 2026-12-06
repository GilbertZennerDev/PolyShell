#include "CommandClean.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <unordered_map>

namespace {

struct Fixes {
    std::vector<std::string>* out;
    void add(const char* name) {
        if (!out) return;
        if (std::find(out->begin(), out->end(), name) == out->end()) out->push_back(name);
    }
};

bool replaceAll(std::string& s, const std::string& from, const std::string& to) {
    bool any = false;
    for (size_t pos = s.find(from); pos != std::string::npos; pos = s.find(from, pos + to.size())) {
        s.replace(pos, from.size(), to);
        any = true;
    }
    return any;
}

std::string trimBoth(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool isLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

// 1-5: characters that look right but break a command.
void cleanCharacters(std::string& s, Fixes& fx) {
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) { s.erase(0, 3); fx.add("BOM"); }
    // zero-width space/joiner/non-joiner, word joiner, soft hyphen
    bool zw = false;
    for (const char* z : {"\xE2\x80\x8B", "\xE2\x80\x8C", "\xE2\x80\x8D", "\xE2\x81\xA0", "\xC2\xAD", "\xEF\xBB\xBF"}) zw |= replaceAll(s, z, "");
    if (zw) fx.add("invisible characters");
    // no-break space, thin/narrow/ideographic spaces
    bool sp = false;
    for (const char* n : {"\xC2\xA0", "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82", "\xE2\x80\x83", "\xE2\x80\x89", "\xE2\x80\xAF", "\xE3\x80\x80"}) sp |= replaceAll(s, n, " ");
    if (sp) fx.add("odd spaces");
    if (s.find('\t') != std::string::npos) { std::replace(s.begin(), s.end(), '\t', ' '); fx.add("tabs"); }
    // smart quotes from Word, chat apps and web pages
    bool dq = false, sq = false;
    for (const char* q : {"\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\x9E", "\xC2\xAB", "\xC2\xBB"}) dq |= replaceAll(s, q, "\"");
    for (const char* q : {"\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\x9A"}) sq |= replaceAll(s, q, "'");
    if (dq) fx.add("smart double quotes");
    if (sq) fx.add("smart single quotes");
    // hyphen variants anywhere -> "-"; en/em dash and minus sign at the start of a word -> flag dashes
    if (replaceAll(s, "\xE2\x80\x90", "-") | replaceAll(s, "\xE2\x80\x91", "-")) fx.add("dashes");
    struct { const char* dash; const char* flag; } dashes[] = {{"\xE2\x80\x94", "--"}, {"\xE2\x80\x93", "-"}, {"\xE2\x88\x92", "-"}};
    bool dashChanged = false;
    for (const auto& d : dashes) {
        std::string len = d.dash;
        for (size_t pos = s.find(len); pos != std::string::npos; pos = s.find(len, pos + 1)) {
            bool wordStart = pos == 0 || s[pos - 1] == ' ';
            size_t next = pos + len.size();
            if (wordStart && next < s.size() && (isLetter(s[next]) || s[next] == '-')) {
                s.replace(pos, len.size(), d.flag);
                dashChanged = true;
            }
        }
    }
    if (dashChanged) fx.add("dashes");
}

// 6-8: wrappers copied together with the command.
void stripWrappers(std::string& s, Fixes& fx) {
    static const std::regex fence("^```[A-Za-z0-9]*\\s*$");
    if (std::regex_match(s, fence)) { s.clear(); fx.add("code fence"); return; }
    if (s.size() >= 2 && s.front() == '`' && s.back() == '`' && s.find('`', 1) == s.size() - 1) {
        s = trimBoth(s.substr(1, s.size() - 2));
        fx.add("backticks");
    }
    static const std::regex psPrompt("^(PS )?[A-Za-z]:\\\\[^>]*>\\s+");
    static const std::regex unixPrompt("^[A-Za-z0-9_.-]+@[A-Za-z0-9_.-]+[: ][^$#%>]*[$#%]\\s+");
    std::smatch m;
    if (std::regex_search(s, m, psPrompt) || std::regex_search(s, m, unixPrompt)) {
        s = s.substr(m.length());
        fx.add("copied prompt");
    } else if (s.size() > 2 && (s[0] == '$' || s[0] == '%') && s[1] == ' ' && s[2] != ' ') {
        s = trimBoth(s.substr(2));
        fx.add("copied prompt");
    }
}

const std::unordered_map<std::string, std::string>& commandTypos() {
    static const std::unordered_map<std::string, std::string> t = {
        {"gti", "git"}, {"gitt", "git"}, {"igt", "git"}, {"cta", "cat"}, {"claer", "clear"}, {"clera", "clear"},
        {"clar", "clear"}, {"pdw", "pwd"}, {"lss", "ls"}, {"lls", "ls"}, {"mkidr", "mkdir"}, {"mkdri", "mkdir"},
        {"mdkir", "mkdir"}, {"toch", "touch"}, {"touhc", "touch"}, {"tuoch", "touch"}, {"grpe", "grep"},
        {"gerp", "grep"}, {"suod", "sudo"}, {"sduo", "sudo"}, {"sudp", "sudo"}, {"ecoh", "echo"}, {"eho", "echo"},
        {"eixt", "exit"}, {"exti", "exit"}, {"pyhton", "python"}, {"pytohn", "python"}, {"pythno", "python"},
        {"nmp", "npm"}, {"dokcer", "docker"}, {"docekr", "docker"}, {"chmdo", "chmod"}, {"rmdri", "rmdir"},
    };
    return t;
}

const std::unordered_map<std::string, std::string>& gitTypos() {
    static const std::unordered_map<std::string, std::string> t = {
        {"comit", "commit"}, {"comitt", "commit"}, {"commt", "commit"}, {"cmmit", "commit"}, {"stauts", "status"},
        {"staus", "status"}, {"satus", "status"}, {"statsu", "status"}, {"psuh", "push"}, {"pus", "push"},
        {"pul", "pull"}, {"puul", "pull"}, {"chekout", "checkout"}, {"checkotu", "checkout"}, {"checout", "checkout"},
        {"chekcout", "checkout"}, {"brnach", "branch"}, {"brach", "branch"}, {"branhc", "branch"}, {"ad", "add"},
        {"lgo", "log"}, {"dif", "diff"}, {"fecth", "fetch"}, {"merg", "merge"}, {"cloen", "clone"}, {"inti", "init"},
    };
    return t;
}

const std::unordered_map<std::string, std::string>& npmTypos() {
    static const std::unordered_map<std::string, std::string> t = {
        {"instal", "install"}, {"isntall", "install"}, {"intall", "install"}, {"insatll", "install"}, {"stat", "start"},
    };
    return t;
}

// Commands that a flag is often glued to: "ls-la", "rm-rf". Not git: "git-lfs" is a real program.
const std::set<std::string>& glueCommands() {
    static const std::set<std::string> c = {"cd", "ls", "cat", "rm", "mkdir", "rmdir", "cp", "mv", "grep", "touch", "chmod", "tail", "head"};
    return c;
}

const std::set<std::string>& knownCommands() {
    static const std::set<std::string> c = {"ls", "cd", "cat", "rm", "mkdir", "rmdir", "cp", "mv", "grep", "touch", "chmod", "tail",
                                            "head", "git", "echo", "pwd", "clear", "find", "kill", "ps", "sudo", "npm", "docker",
                                            "python", "exit", "which", "man", "curl", "ssh", "dir", "cls", "tree"};
    return c;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool allUpper(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isupper(c) != 0; });
}

std::string nextWord(const std::string& s, size_t& pos) {
    while (pos < s.size() && s[pos] == ' ') ++pos;
    size_t start = pos;
    while (pos < s.size() && s[pos] != ' ') ++pos;
    return s.substr(start, pos - start);
}

// 9-18: one simple command (no pipes/&&/;), e.g. "git comit -m x".
std::string cleanSegment(const std::string& seg, Fixes& fx) {
    size_t lead = seg.find_first_not_of(' ');
    if (lead == std::string::npos) return seg;
    size_t pos = lead;
    std::string word = nextWord(seg, pos);
    std::string rest = seg.substr(pos);

    // cd.. / cd/ / cd~ / ls-la / rm-rf: a space is missing after the command
    if (word.size() > 2 && word.rfind("cd", 0) == 0 && (word == "cd.." || word == "cd/" || word == "cd~")) {
        rest = " " + word.substr(2) + rest;
        word = "cd";
        fx.add("missing space");
    } else {
        for (const std::string& cmd : glueCommands()) {
            if (word.size() > cmd.size() + 1 && word.size() <= cmd.size() + 7 && word.rfind(cmd, 0) == 0 && word[cmd.size()] == '-' &&
                std::all_of(word.begin() + cmd.size() + 1, word.end(), [](unsigned char c) { return std::isalnum(c) != 0; })) {
                rest = " " + word.substr(cmd.size()) + rest;
                word = cmd;
                fx.add("missing space");
                break;
            }
        }
    }

    // LS -LA is not a thing: an ALL-CAPS known command (CAPS LOCK) becomes lowercase
    if (allUpper(word) && knownCommands().count(lower(word))) {
        word = lower(word);
        fx.add("caps lock");
    }

    // typo in the command name
    auto typo = commandTypos().find(word);
    if (typo != commandTypos().end()) {
        word = typo->second;
        fx.add("command typo");
    }

    // "git git status", "sudo sudo x": repeated first word
    for (;;) {
        size_t p = 0;
        std::string again = nextWord(rest, p);
        if (!again.empty() && again == word && (word == "git" || word == "sudo" || word == "cd" || word == "ls")) {
            rest = rest.substr(p);
            fx.add("repeated word");
        } else {
            break;
        }
    }

    // subcommand typos of git / npm, and "git add."
    if (word == "git" || word == "npm") {
        size_t p = 0;
        std::string sub = nextWord(rest, p);
        const auto& table = word == "git" ? gitTypos() : npmTypos();
        std::string tail = rest.substr(p);
        if (word == "git" && sub == "add.") {
            rest = " add ." + tail;
            fx.add("missing space");
        } else if (auto it = table.find(sub); it != table.end()) {
            rest = " " + it->second + tail;
            fx.add(word == "git" ? "git typo" : "npm typo");
        }
    }
    return seg.substr(0, lead) + word + rest;
}

// Splits at | || && & ; outside quotes, cleans each command, joins again. Also folds repeated spaces.
std::string cleanSegments(const std::string& line, Fixes& fx) {
    std::string out, seg;
    char quote = 0;
    bool foldedSpaces = false;
    auto flush = [&]() { out += cleanSegment(seg, fx); seg.clear(); };
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quote) {
            if (c == '\\' && quote == '"' && i + 1 < line.size()) { seg += c; seg += line[++i]; continue; }
            if (c == quote) quote = 0;
            seg += c;
            continue;
        }
        if (c == '\\' && i + 1 < line.size()) { seg += c; seg += line[++i]; continue; }
        if (c == '"' || c == '\'') { quote = c; seg += c; continue; }
        if (c == ' ' && !seg.empty() && seg.back() == ' ') { foldedSpaces = true; continue; }
        if (c == '|' || c == '&' || c == ';') {
            flush();
            out += c;
            continue;
        }
        seg += c;
    }
    flush();
    if (foldedSpaces) fx.add("extra spaces");
    return out;
}

} // namespace

std::string cleanCommand(const std::string& line, std::vector<std::string>* fixes) {
    Fixes fx{fixes};
    std::string s = line;
    cleanCharacters(s, fx);
    s = trimBoth(s); // outer whitespace is trimmed silently, not worth a note
    stripWrappers(s, fx);
    if (s.empty()) return s;
    return trimBoth(cleanSegments(s, fx));
}
