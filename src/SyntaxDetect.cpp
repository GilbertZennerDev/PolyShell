#include "SyntaxDetect.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

struct Score {
    int bash = 0;
    int ps = 0;
};

// Command names that exist only in Bash/Unix land. Anything that is also an
// alias or an .exe on a stock Windows box (ls, cat, echo, cd, pwd, cp, mv, rm,
// sort, curl, whoami, tar, ...) is deliberately NOT here: those stay Neutral.
const std::unordered_set<std::string>& bashOnlyCommands() {
    static const std::unordered_set<std::string> set = {
        "sudo", "export", "unset", "source", "grep", "egrep", "fgrep", "sed", "awk", "chmod", "chown",
        "chgrp", "ln", "touch", "head", "tail", "wc", "cut", "tr", "xargs", "which", "whereis", "apt",
        "apt-get", "dpkg", "yum", "dnf", "pacman", "brew", "uname", "df", "du", "free", "dirname",
        "basename", "gzip", "nohup", "printenv", "seq", "id", "locate", "nl"};
    return set;
}

// Short aliases that only PowerShell has (the Verb-Noun long names are caught
// by the cmdlet pattern instead).
const std::unordered_set<std::string>& powerShellOnlyCommands() {
    static const std::unordered_set<std::string> set = {"gci", "sls", "iex", "iwr", "irm", "gps",
                                                        "gcm", "spps", "sal", "ipmo"};
    return set;
}

// Splits a line into the first word of each pipeline stage / chained
// command. Quote-aware; good enough for evidence gathering, not a parser.
std::vector<std::string> commandWords(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    bool atCommand = true;
    char quote = '\0';

    auto flush = [&]() {
        if (!word.empty() && atCommand) {
            out.push_back(word);
            atCommand = false;
        }
        word.clear();
    };

    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quote) {
            if (c == quote) quote = '\0';
            word += c;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            word += c;
            continue;
        }
        if (c == '|' || c == ';' || c == '&' || c == '(' || c == '{') {
            flush();
            atCommand = true;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            flush();
            continue;
        }
        word += c;
    }
    flush();
    return out;
}

bool looksLikeCmdlet(const std::string& w) {
    static const std::regex re(R"(^[A-Z][a-z]+-[A-Z][A-Za-z0-9]+$)");
    return std::regex_search(w, re);
}

bool looksLikeAssignment(const std::string& w) {
    static const std::regex re(R"(^[A-Za-z_][A-Za-z0-9_]*=)");
    return std::regex_search(w, re);
}

bool has(const std::string& line, const std::regex& re) { return std::regex_search(line, re); }

} // namespace

Syntax detectSyntax(const std::string& line) {
    Score s;

    // ---- command position evidence -------------------------------------
    bool hasFind = false; // find ... -not -path x: -not/-and/-or are find primaries, not PowerShell operators
    for (const std::string& w : commandWords(line)) {
        if (w == "find") hasFind = true;
        if (looksLikeCmdlet(w)) s.ps += 2;
        else if (powerShellOnlyCommands().count(w)) s.ps += 2;
        else if (bashOnlyCommands().count(w)) s.bash += 2;
        else if (looksLikeAssignment(w)) s.bash += 2; // FOO=bar cmd  (invalid in PowerShell)
    }

    // ---- PowerShell markers --------------------------------------------
    static const std::regex psEnv(R"(\$env:[A-Za-z_])", std::regex::icase);
    static const std::regex psAutoVars(R"(\$(_|PSItem|true|false|null|PSVersionTable|PSScriptRoot|LASTEXITCODE)\b)",
                                       std::regex::icase);
    static const std::regex psArrayHash(R"(@\(|@\{)");
    static const std::regex psTypeCast(R"(\[(int|long|string|bool|datetime|array|regex|math|char|double|decimal|void|pscustomobject|System\.[A-Za-z.]+|IO\.[A-Za-z.]+)\])",
                                       std::regex::icase);
    static const std::regex psStatic(R"(\]::)");
    static const std::regex psAlwaysOps(R"((^|\s)-(like|notlike|match|notmatch|contains|notcontains|and|or|not|xor|isnot|replace)(\s|$))",
                                        std::regex::icase);
    static const std::regex psCmpOps(R"((^|\s)-(eq|ne|gt|lt|ge|le|ceq|cne)(\s|$))", std::regex::icase);
    static const std::regex psShortPipe(R"(\|\s*[%?]\s)");
    static const std::regex psContinuation(R"(`\s*$)");
    static const std::regex psParam(R"((^|\s)-[A-Z][a-z]+[A-Za-z]*(\s|:|$))");
    static const std::regex bashTestBracket(R"(\[\[|(^|\s)\[\s)");

    bool bashTest = has(line, bashTestBracket);

    if (has(line, psEnv)) s.ps += 2;
    if (has(line, psAutoVars)) s.ps += 2;
    if (has(line, psArrayHash)) s.ps += 2;
    if (has(line, psTypeCast)) s.ps += 2;
    if (has(line, psStatic)) s.ps += 2;
    if (!hasFind && has(line, psAlwaysOps)) s.ps += 2;
    if (!bashTest && has(line, psCmpOps)) s.ps += 2; // [ $a -eq 1 ] is Bash's test, not PowerShell's -eq
    if (has(line, psShortPipe)) s.ps += 2;
    // A trailing backtick is PowerShell's line continuation only when it is
    // unpaired; `date` (a Bash substitution) ends in a backtick too.
    size_t backticks = static_cast<size_t>(std::count(line.begin(), line.end(), '`'));
    bool psContinues = backticks % 2 == 1 && has(line, psContinuation);
    if (psContinues) s.ps += 2;
    if (has(line, psParam)) s.ps += 1; // -Recurse, -Force ... (weak: native tools may use them)

    // ---- Bash markers --------------------------------------------------
    static const std::regex bashDoubleBracket(R"(\[\[)");
    static const std::regex bashFileTest(R"(\[\s+!?\s*-[a-zA-Z]\s)");
    static const std::regex bashArith(R"(\$\(\()");
    static const std::regex bashBacktickSubst(R"(`[^`]+`)");
    static const std::regex bashDevNull(R"(/dev/(null|zero|tty|stderr|stdout))");
    static const std::regex bashKeywords(R"((;|^|\s)(then|done|fi|esac|elif)(\s*;|\s|$))");
    static const std::regex bashPositional(R"(\$([1-9@#*]|\{[1-9@#*]))");
    static const std::regex bashHeredoc(R"(<<-?\s*['"]?[A-Za-z_]+|<<<)");
    static const std::regex bashPipeAll(R"(\|&|&>)");
    static const std::regex bashBundledFlag(R"((^|\s)-[a-z]{2,4}(\s|$))");
    static const std::regex bashLongFlag(R"((^|\s)--[a-z][a-z0-9-]+)");
    static const std::regex bashUpperVar(R"(\$\{?[A-Z_][A-Z0-9_]*\}?)");
    static const std::regex neutralVars(R"(\$\{?(HOME|PWD|PID|PROFILE|HOST|ARGS|ERROR|MATCHES|INPUT|EVENT|PSHOME|SHELL)\b)",
                                        std::regex::icase);
    static const std::regex psOpWords(R"(^-(eq|ne|gt|lt|ge|le|like|match|and|or|not|in|is|as|f)$)");

    if (has(line, bashDoubleBracket)) s.bash += 2;
    if (bashTest && has(line, psCmpOps)) s.bash += 2;  // [ $a -eq 1 ]
    if (has(line, bashFileTest)) s.bash += 2;          // [ -f file ]
    if (has(line, bashArith)) s.bash += 2;
    if (backticks >= 2 && has(line, bashBacktickSubst)) s.bash += 2;
    if (has(line, bashDevNull)) s.bash += 2;
    if (has(line, bashKeywords)) s.bash += 2;
    if (has(line, bashPositional)) s.bash += 2;
    if (has(line, bashHeredoc)) s.bash += 2;
    if (has(line, bashPipeAll)) s.bash += 2;

    // Weak markers: bundled short flags (-la, -rf), GNU long flags (--color),
    // and bare UPPER_CASE variables ($PATH). Skipped when the same line already
    // reads as a PowerShell comparison so `-eq`, `-and`... aren't miscounted.
    if (has(line, bashBundledFlag)) {
        // Count only flags that are not PowerShell operators (-eq, -and, ...).
        bool realFlag = false;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] != '-' || (i > 0 && !std::isspace(static_cast<unsigned char>(line[i - 1])))) continue;
            size_t j = i + 1;
            while (j < line.size() && std::islower(static_cast<unsigned char>(line[j]))) ++j;
            bool wordEnds = j == line.size() || std::isspace(static_cast<unsigned char>(line[j]));
            size_t len = j - i - 1;
            if (wordEnds && len >= 2 && len <= 4 && !std::regex_match(line.substr(i, j - i), psOpWords)) realFlag = true;
        }
        if (realFlag) s.bash += 1;
    }
    if (has(line, bashLongFlag)) s.bash += 1;
    if (has(line, bashUpperVar) && !has(line, neutralVars) && !has(line, psEnv)) s.bash += 1;

    if (s.ps > s.bash) return Syntax::PowerShell;
    if (s.bash > s.ps) return Syntax::Bash;
    return Syntax::Neutral;
}

std::optional<Direction> planTranslation(Syntax detected, bool hostIsWindows) {
    if (hostIsWindows) {
        if (detected == Syntax::PowerShell) return std::nullopt; // already native
        return Direction::BashToPowerShell;
    }
    if (detected == Syntax::PowerShell) return Direction::PowerShellToBash;
    return std::nullopt; // Bash and Neutral already run natively
}
