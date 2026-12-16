#include "Phrases.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include "Util.h"
using util::toLower;

namespace {

struct Template {
    const char* pattern;     // words; {name} = one argument (a quoted string counts as one)
    const char* bash;        // result; {name} is replaced by the (quoted) argument
    const char* dirArg;      // placeholder that selects bashIfDir when it is a folder, or ""
    const char* bashIfDir;   // alternative result when dirArg is an existing folder
    const char* help;        // example sentence shown by 'help words'
};

const std::vector<Template>& templates() {
    static const std::vector<Template> list = {
        {"read {f}", "cat {f}", "", "", "read notes.txt"},
        {"show {f}", "cat {f}", "", "", "show notes.txt"},
        {"lies {f}", "cat {f}", "", "", "lies notes.txt"},
        {"zeige {f}", "cat {f}", "", "", "zeige notes.txt"},
        {"list files", "ls", "", "", "list files"},
        {"list files in {d}", "ls {d}", "", "", "list files in src"},
        {"zeige dateien", "ls", "", "", "zeige dateien"},
        {"zeige dateien in {d}", "ls {d}", "", "", "zeige dateien in src"},
        {"copy {a} to {b}", "cp {a} {b}", "a", "cp -r {a} {b}", "copy a.txt to b.txt"},
        {"kopiere {a} nach {b}", "cp {a} {b}", "a", "cp -r {a} {b}", "kopiere a.txt nach b.txt"},
        {"move {a} to {b}", "mv {a} {b}", "", "", "move a.txt to docs"},
        {"verschiebe {a} nach {b}", "mv {a} {b}", "", "", "verschiebe a.txt nach docs"},
        {"rename {a} to {b}", "mv {a} {b}", "", "", "rename a.txt to b.txt"},
        {"benenne {a} um in {b}", "mv {a} {b}", "", "", "benenne a.txt um in b.txt"},
        {"delete {x}", "rm {x}", "x", "rm -r {x}", "delete old.log"},
        {"loesche {x}", "rm {x}", "x", "rm -r {x}", "loesche old.log"},
        {"lösche {x}", "rm {x}", "x", "rm -r {x}", "lösche old.log"},
        {"make folder {d}", "mkdir -p {d}", "", "", "make folder build"},
        {"create folder {d}", "mkdir -p {d}", "", "", "create folder build"},
        {"erstelle ordner {d}", "mkdir -p {d}", "", "", "erstelle ordner build"},
        {"make file {f}", "touch {f}", "", "", "make file todo.txt"},
        {"create file {f}", "touch {f}", "", "", "create file todo.txt"},
        {"erstelle datei {f}", "touch {f}", "", "", "erstelle datei todo.txt"},
        {"find {t} in {f}", "grep {t} {f}", "f", "grep -r {t} {f}", "find error in app.log"},
        {"suche {t} in {f}", "grep {t} {f}", "f", "grep -r {t} {f}", "suche error in app.log"},
        {"count lines in {f}", "wc -l {f}", "", "", "count lines in notes.txt"},
        {"zaehle zeilen in {f}", "wc -l {f}", "", "", "zaehle zeilen in notes.txt"},
        {"zähle zeilen in {f}", "wc -l {f}", "", "", "zähle zeilen in notes.txt"},
        {"where am i", "pwd", "", "", "where am i"},
        {"wo bin ich", "pwd", "", "", "wo bin ich"},
        {"go to {d}", "cd {d}", "", "", "go to src"},
        {"gehe nach {d}", "cd {d}", "", "", "gehe nach src"},
        {"say {t}", "echo {t}", "", "", "say hello"},
        {"sage {t}", "echo {t}", "", "", "sage hallo"},
        // albus style: the same words as in the albus language (no brackets)
        {"write {t} to console", "echo {t}", "", "", "write hello to console"},
        {"save {t} to {f}", "echo {t} > {f}", "", "", "save hello to a.txt"},
        {"load {f}", "cat {f}", "", "", "load notes.txt"},
        {"change_dir {d}", "cd {d}", "", "", "change_dir src"},
        {"current_dir", "pwd", "", "", "current_dir"},
        {"append {t} to {f}", "echo {t} >> {f}", "", "", "append hi to a.txt"},
        {"search files named {p}", "find . -name {p}", "", "", "search files named \"*.log\""},
        {"show first {n} lines of {f}", "head -n {n} {f}", "", "", "show first 5 lines of a.txt"},
        {"show last {n} lines of {f}", "tail -n {n} {f}", "", "", "show last 5 lines of a.txt"},
        {"sort {f}", "sort {f}", "", "", "sort names.txt"},
        {"make {f} runnable", "chmod +x {f}", "", "", "make deploy.sh runnable"},
        {"clear screen", "clear", "", "", "clear screen"},
        {"file_exists {f}", "test -e {f} && echo yes || echo no", "", "", "file_exists a.txt"},
    };
    return list;
}

// Splits on spaces; "..." and '...' keep spaces and lose their quotes.
// Returns false on an unterminated quote.
bool splitWords(const std::string& line, std::vector<std::string>& out) {
    std::string cur;
    bool inWord = false;
    char quote = '\0';
    for (char c : line) {
        if (quote) {
            if (c == quote) quote = '\0';
            else cur += c;
        } else if (c == '"' || c == '\'') {
            quote = c;
            inWord = true;
        } else if (c == ' ' || c == '\t') {
            if (inWord) { out.push_back(cur); cur.clear(); inWord = false; }
        } else {
            cur += c;
            inWord = true;
        }
    }
    if (quote) return false;
    if (inWord) out.push_back(cur);
    return true;
}

std::string quoteForBash(const std::string& v) {
    bool plain = !v.empty() && v[0] != '-';
    for (char c : v)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string("_./:@=+,%~-").find(c) != std::string::npos))
            plain = false;
    if (plain) return v;
    std::string out = "'";
    for (char c : v) out += (c == '\'') ? std::string("'\''") : std::string(1, c);
    return out + "'";
}

std::vector<std::string> patternWords(const char* pattern) {
    std::vector<std::string> w;
    std::string cur;
    for (const char* p = pattern; *p; ++p) {
        if (*p == ' ') { if (!cur.empty()) { w.push_back(cur); cur.clear(); } }
        else cur += *p;
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}

std::string fill(const std::string& tmpl, const std::map<std::string, std::string>& args) {
    std::string out;
    for (size_t i = 0; i < tmpl.size(); ++i) {
        if (tmpl[i] == '{') {
            size_t end = tmpl.find('}', i);
            out += quoteForBash(args.at(tmpl.substr(i + 1, end - i - 1)));
            i = end;
        } else {
            out += tmpl[i];
        }
    }
    return out;
}

// "read x": bash has a builtin 'read VAR', so only treat it as a phrase when
// the argument is clearly a file (exists, or has an extension or a slash).
bool looksLikeFile(const std::string& v) {
    std::error_code ec;
    if (std::filesystem::exists(v, ec)) return true;
    return v.find('.') != std::string::npos || v.find('/') != std::string::npos || v.find('\\') !=std::string::npos;
}

} // namespace

std::optional<std::string> phraseToBash(const std::string& line) {
    std::vector<std::string> words;
    if (!splitWords(line, words) || words.empty()) return std::nullopt;

    for (const auto& t : templates()) {
        std::vector<std::string> pat = patternWords(t.pattern);
        if (pat.size() != words.size()) continue;

        std::map<std::string, std::string> args;
        bool ok = true;
        for (size_t i = 0; i < pat.size() && ok; ++i) {
            if (pat[i].front() == '{') args[pat[i].substr(1, pat[i].size() - 2)] = words[i];
            else ok = toLower(words[i]) == pat[i];
        }
        if (!ok) continue;

        std::string first = pat[0];
        if ((first == "read" || first == "lies") && !looksLikeFile(args.begin()->second)) continue;

        const char* chosen = t.bash;
        if (*t.dirArg) {
            std::error_code ec;
            if (std::filesystem::is_directory(args.at(t.dirArg), ec)) chosen = t.bashIfDir;
        }
        return fill(chosen, args);
    }
    return std::nullopt;
}

std::vector<std::string> phraseHelp() {
    std::vector<std::string> out;
    for (const auto& t : templates()) out.push_back(t.help);
    return out;
}
