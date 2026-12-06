#include "Translator.h"

#include "CommandMap.h"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace {

enum class TokenType { Word, Pipe, And, Or, Semi, RedirOut, RedirAppend, RedirIn, Background };

struct Token {
    TokenType type;
    std::string text;  // only meaningful for Word
    size_t start = 0;  // byte offset of the token's first character in the source line
    size_t end = 0;    // byte offset one past the token's last consumed character
};

// Splits a raw command line into words and operator tokens, honoring single
// and double quotes (quote characters are stripped from the resulting word).
// $(...) command substitutions and `...` backtick substitutions are glued
// into the current word as opaque text (spaces/pipes/etc. inside them do not
// split or act as operators), so they survive to be recursively translated
// later by expandCommandSubstitution. The same tokenizer serves both Bash
// and PowerShell input: both use '|', '&&'/'||'/';', and '>'/'>>'/'<' the
// same way, and both accept single/double quoted words and $(...), so no
// direction parameter is needed here.
std::vector<Token> tokenize(const std::string& line) {
    std::vector<Token> tokens;
    std::string word;
    bool inWord = false;
    char quote = '\0';
    size_t wordStart = 0;

    bool wordQuoted = false;  // the current word contained a quote ("then" in quotes stays a word)

    auto flushWord = [&](size_t endPos) {
        if (inWord) {
            // A bare "then" after a command means "&&" (cat a then cat b). Lines with
            // if/elif keep bash's own "then".
            if (word == "then" && !wordQuoted && !tokens.empty() && tokens.back().type == TokenType::Word) {
                bool inIf = false;
                for (const Token& t : tokens)
                    if (t.type == TokenType::Word && (t.text == "if" || t.text == "elif")) inIf = true;
                if (!inIf) {
                    tokens.push_back({TokenType::And, "&&", wordStart, endPos});
                    word.clear();
                    inWord = false;
                    wordQuoted = false;
                    return;
                }
            }
            wordQuoted = false;
            tokens.push_back({TokenType::Word, word, wordStart, endPos});
            word.clear();
            inWord = false;
        }
    };

    // Emits one output-redirect token whose '>' is at gtPos. Handles ">>" and
    // the fd-duplication tail "&N" (as in "2>&1"). Returns the index of the
    // last character consumed.
    auto emitRedirect = [&](const std::string& prefix, size_t start, size_t gtPos) {
        size_t end = gtPos + 1;
        std::string op = prefix + ">";
        TokenType type = TokenType::RedirOut;
        if (end < line.size() && line[end] == '>') {
            op += ">";
            type = TokenType::RedirAppend;
            ++end;
        }
        if (end + 1 < line.size() && line[end] == '&' &&
            std::isdigit(static_cast<unsigned char>(line[end + 1]))) {
            op += std::string("&") + line[end + 1];
            end += 2;
        }
        tokens.push_back({type, op, start, end});
        return end - 1;
    };

    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];

        if (quote != '\0') {
            if (c == quote) {
                quote = '\0';
            } else {
                // '$' inside single quotes is literal; \x03 keeps the variable expander away from it.
                word += (quote == '\'' && c == '$') ? '\x03' : c;
                inWord = true;
            }
            continue;
        }

        if (!inWord) wordStart = i;

        // \; \& \| \( \) \< \> outside quotes are plain characters (find -exec ... \;).
        if (c == '\\' && i + 1 < line.size() && std::string(";&|()<>").find(line[i + 1]) != std::string::npos) {
            word += line[++i];
            inWord = true;
            continue;
        }

        if (c == '\'' || c == '"') {
            quote = c;
            inWord = true;
            wordQuoted = true;
            continue;
        }

        // $(...) command substitution: glue verbatim (balanced parens) so
        // internal spaces/pipes/quotes don't get split by this tokenizer.
        // <(...) process substitution is glued the same way.
        if ((c == '$' || c == '<') && i + 1 < line.size() && line[i + 1] == '(') {
            inWord = true;
            word += c;
            word += "(";
            size_t depth = 1;
            size_t j = i + 2;
            char innerQuote = '\0';
            for (; j < line.size() && depth > 0; ++j) {
                char cj = line[j];
                if (innerQuote != '\0') {
                    word += cj;
                    if (cj == innerQuote) innerQuote = '\0';
                    continue;
                }
                if (cj == '\'' || cj == '"') { innerQuote = cj; word += cj; continue; }
                if (cj == '(') ++depth;
                if (cj == ')') --depth;
                word += cj;
            }
            i = j - 1;
            continue;
        }

        // `...` backtick command substitution: glue verbatim to matching backtick.
        if (c == '`') {
            inWord = true;
            word += '`';
            size_t j = i + 1;
            for (; j < line.size() && line[j] != '`'; ++j) word += line[j];
            if (j < line.size()) { word += '`'; ++j; }
            i = j - 1;
            continue;
        }

        if (std::isspace(static_cast<unsigned char>(c))) {
            flushWord(i);
            continue;
        }

        if (c == '|') {
            flushWord(i);
            if (i + 1 < line.size() && line[i + 1] == '|') {
                tokens.push_back({TokenType::Or, "||", i, i + 2});
                ++i;
            } else {
                tokens.push_back({TokenType::Pipe, "|", i, i + 1});
            }
            continue;
        }

        if (c == '&' && i + 1 < line.size() && line[i + 1] == '>') {
            flushWord(i);
            i = emitRedirect("&", i, i + 1);
            continue;
        }

        if (c == '&') {
            flushWord(i);
            if (i + 1 < line.size() && line[i + 1] == '&') {
                tokens.push_back({TokenType::And, "&&", i, i + 2});
                ++i;
            } else {
                // A lone '&' backgrounds the preceding command (bash job control).
                tokens.push_back({TokenType::Background, "&", i, i + 1});
            }
            continue;
        }

        if (c == ';') {
            flushWord(i);
            tokens.push_back({TokenType::Semi, ";", i, i + 1});
            continue;
        }

        if (c == '>') {
            // "2>", "1>", "*>" glue a stream number onto the operator.
            std::string prefix;
            size_t start = i;
            if (inWord && wordStart + word.size() == i && (word == "1" || word == "2" || word == "*")) {
                prefix = word;
                start = wordStart;
                word.clear();
                inWord = false;
            } else {
                flushWord(i);
            }
            i = emitRedirect(prefix, start, i);
            continue;
        }

        if (c == '<') {
            flushWord(i);
            tokens.push_back({TokenType::RedirIn, "<", i, i + 1});
            continue;
        }

        word += c;
        inWord = true;
    }
    flushWord(line.size());

    return tokens;
}

// Bash glob (as used in ${v%pat}) -> .NET regex source.
std::string globToRegex(const std::string& g, bool lazy) {
    std::string out;
    for (char c : g) {
        if (c == '*') out += lazy ? ".*?" : ".*";
        else if (c == '?') out += '.';
        else if (std::string(".+()[]{}^$|\\").find(c) != std::string::npos) { out += '\\'; out += c; }
        else if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}

std::string psSingle(const std::string& s) {
    std::string out = "'";
    for (char c : s) { if (c == '\'') out += '\''; out += c; }
    return out + "'";
}

// Bash parameter expansion beyond plain ${VAR}: ${v:-d} ${v%pat} ${v%%pat} ${v#pat} ${v##pat}
// ${v/a/b} ${v//a/b} -> a PowerShell sub-expression. Empty result = not understood.
std::string paramExpansion(const std::string& name, const std::string& op) {
    const std::string v = "$env:" + name;
    auto starts = [&](const char* p) { return op.rfind(p, 0) == 0; };
    if (starts(":-") || (starts("-") && !starts("--"))) {
        std::string d = op.substr(op[0] == ':' ? 2 : 1);
        std::string quoted = d.find('$') != std::string::npos ? "\"" + d + "\"" : psSingle(d);
        return "$(if (" + v + ") { " + v + " } else { " + quoted + " })";
    }
    if (starts("%%")) return "$(" + v + " -replace '^(.*?)" + globToRegex(op.substr(2), false) + "$','$1')";
    if (starts("%")) return "$(" + v + " -replace '^(.*)" + globToRegex(op.substr(1), false) + "$','$1')";
    if (starts("##")) return "$(" + v + " -replace '^" + globToRegex(op.substr(2), false) + "(.*)$','$1')";
    if (starts("#")) return "$(" + v + " -replace '^" + globToRegex(op.substr(1), true) + "(.*)$','$1')";
    if (starts("/")) {
        bool all = starts("//");
        std::string rest = op.substr(all ? 2 : 1);
        size_t sl = rest.find('/');
        std::string from = rest.substr(0, sl);
        std::string to = sl == std::string::npos ? "" : rest.substr(sl + 1);
        if (all) return "$(" + v + ".Replace(" + psSingle(from) + ", " + psSingle(to) + "))";
        return "$(([regex]" + psSingle("(?s)" + globToRegex(from, true)) + ").Replace(" + v + ", " + psSingle(to) + ", 1))";
    }
    return "";
}

// Bash -> PowerShell: replaces $VAR / ${VAR} references with $env:VAR.
std::string expandBashEnvVars(const std::string& word) {
    std::string result;
    result.reserve(word.size());
    size_t wrapEnd = 0;  // end of a leading parameter expansion (needs wrapping if text follows)
    for (size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '\x03') { result += '$'; continue; }
        // Positional parameters ($1.."$9", $@/$*, $#) -- meaningful inside a
        // translated function body, where PowerShell's $args array is the
        // equivalent of bash's argument list.
        // Wrapped in $(...) rather than emitted bare: inside a PowerShell
        // double-quoted string, "$args[0]" is NOT evaluated as an index
        // expression -- $args interpolates as the whole array first and
        // "[0]" is left as literal trailing text. $(...) forces real
        // evaluation regardless of surrounding quotes.
        if (word[i] == '$' && i + 1 < word.size() && std::isdigit(static_cast<unsigned char>(word[i + 1])) && word[i + 1] != '0') {
            int n = word[i + 1] - '0';
            result += "$($args[" + std::to_string(n - 1) + "])";
            ++i;
            continue;
        }
        if (word[i] == '$' && i + 1 < word.size() && (word[i + 1] == '@' || word[i + 1] == '*')) {
            result += "$($args -join ' ')";
            ++i;
            continue;
        }
        if (word[i] == '$' && i + 1 < word.size() && word[i + 1] == '#') {
            result += "$($args.Count)";
            ++i;
            continue;
        }
        if (word[i] == '$' && i + 1 < word.size() &&
            (std::isalpha(static_cast<unsigned char>(word[i + 1])) || word[i + 1] == '{')) {
            size_t start = i + 1;
            bool braced = word[start] == '{';
            if (braced) ++start;
            size_t j = start;
            while (j < word.size() &&
                   (std::isalnum(static_cast<unsigned char>(word[j])) || word[j] == '_')) {
                ++j;
            }
            std::string name = word.substr(start, j - start);
            if (braced) {
                size_t close = word.find('}', start);
                std::string expr;
                if (name.empty() && start < word.size() && word[start] == '#' && close != std::string::npos) {
                    std::string n2 = word.substr(start + 1, close - start - 1);  // ${#v} = length
                    if (!n2.empty() && n2.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos)
                        expr = "$($env:" + n2 + ".Length)";
                } else if (!name.empty() && j < word.size() && word[j] != '}' && close != std::string::npos) {
                    expr = paramExpansion(name, word.substr(j, close - j));
                }
                if (!expr.empty()) {
                    bool atStart = result.empty();
                    result += expr;
                    if (atStart && wrapEnd == 0) wrapEnd = result.size();
                    i = close;
                    continue;
                }
            }
            if (!name.empty()) {
                result += "$env:" + name;
                i = braced && j < word.size() && word[j] == '}' ? j : j - 1;
                continue;
            }
        }
        result += word[i];
    }
    // "$(...).ext" would read as a member access, so such a word becomes one string expression.
    if (wrapEnd > 0 && result.size() > wrapEnd) result = "$(\"" + result + "\")";
    return result;
}

// PowerShell -> Bash: replaces $env:VAR references with $VAR.
std::string expandPowerShellEnvVars(const std::string& word) {
    static const std::string prefix = "$env:";
    std::string result;
    result.reserve(word.size());
    for (size_t i = 0; i < word.size();) {
        if (word[i] == '\x03') { result += '$'; ++i; continue; }
        if (word.compare(i, prefix.size(), prefix) == 0) {
            size_t j = i + prefix.size();
            size_t start = j;
            while (j < word.size() &&
                   (std::isalnum(static_cast<unsigned char>(word[j])) || word[j] == '_')) {
                ++j;
            }
            std::string name = word.substr(start, j - start);
            if (!name.empty()) {
                result += "$" + name;
                i = j;
                continue;
            }
        }
        result += word[i];
        ++i;
    }
    return result;
}

std::string expandEnvVars(const std::string& word, Direction dir) {
    return dir == Direction::BashToPowerShell ? expandBashEnvVars(word) : expandPowerShellEnvVars(word);
}

// Translates a bash arithmetic expression's body (the part inside
// `$((...))`, already stripped of the doubled parens) by turning every bare
// or $-prefixed identifier into an [int]-cast $env: reference, and leaving
// numbers/operators/parens untouched -- bash arithmetic accepts both `x`
// and `$x` for a variable, and the [int] cast is needed because
// PowerShell's `+` concatenates strings rather than adding when either
// operand is a string, which $env: values always are.
std::string translateArithmetic(const std::string& expr) {
    std::string result;
    size_t i = 0;
    while (i < expr.size()) {
        if (expr[i] == '$' && i + 1 < expr.size() &&
            (std::isalpha(static_cast<unsigned char>(expr[i + 1])) || expr[i + 1] == '_')) {
            ++i; // consume '$'; the identifier branch below picks up from here
        }
        if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
            size_t start = i;
            while (i < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[i])) || expr[i] == '_')) ++i;
            result += "[int]$env:" + expr.substr(start, i - start);
            continue;
        }
        result += expr[i];
        ++i;
    }
    return result;
}

// Finds $(...) (both directions) and `...` (Bash only) command substitutions
// embedded in a word, recursively translates their inner command text, and
// replaces each occurrence with a NUL-range placeholder holding the index of
// its translated "$(...)" replacement in `pieces`. Placeholders are restored
// by restorePlaceholders() *after* expandEnvVars runs, so a translated
// inner command's own $env:VAR text can't be re-mangled by the outer $VAR
// scan (expandBashEnvVars would otherwise treat "$env" as a bash variable
// named "env" and corrupt it into "$env:env").
std::string expandCommandSubstitution(const std::string& word, Direction dir, std::vector<std::string>& pieces) {
    std::string result;
    result.reserve(word.size());
    size_t i = 0;
    while (i < word.size()) {
        bool isProcSubst = word[i] == '<' && i + 1 < word.size() && word[i + 1] == '(' && dir == Direction::BashToPowerShell;
        bool isDollarParen = isProcSubst || (word[i] == '$' && i + 1 < word.size() && word[i + 1] == '(');
        bool isBacktick = word[i] == '`' && dir == Direction::BashToPowerShell;
        if (!isDollarParen && !isBacktick) {
            result += word[i];
            ++i;
            continue;
        }

        std::string inner;
        size_t j;
        if (isDollarParen) {
            size_t depth = 1;
            char innerQuote = '\0';
            j = i + 2;
            for (; j < word.size() && depth > 0; ++j) {
                char c = word[j];
                if (innerQuote != '\0') {
                    inner += c;
                    if (c == innerQuote) innerQuote = '\0';
                    continue;
                }
                if (c == '\'' || c == '"') { innerQuote = c; inner += c; continue; }
                if (c == '(') { ++depth; inner += c; continue; }
                if (c == ')') { --depth; if (depth == 0) break; inner += c; continue; }
                inner += c;
            }
            i = (j < word.size()) ? j + 1 : j;
        } else {
            j = i + 1;
            for (; j < word.size() && word[j] != '`'; ++j) inner += word[j];
            i = (j < word.size()) ? j + 1 : j;
        }

        // $((...)) arithmetic expansion: the extracted inner text is itself
        // wrapped in one more fully-matching pair of parens, e.g. inner is
        // "(x+1)" for "$((x+1))" (the outer "$(" ")" delimiters are already
        // stripped by the extraction above).
        bool isArith = false;
        if (isDollarParen && inner.size() >= 2 && inner.front() == '(' && inner.back() == ')') {
            int d = 0;
            isArith = true;
            for (size_t k = 0; k < inner.size(); ++k) {
                if (inner[k] == '(') ++d;
                else if (inner[k] == ')') { --d; if (d == 0 && k != inner.size() - 1) { isArith = false; break; } }
            }
        }

        // <(cmd): run cmd into a temp file and hand its path to the outer command.
        std::string replacement = isProcSubst
            ? "$($__t = New-TemporaryFile; " + translateLine(inner, dir) + " | Set-Content $__t; $__t.FullName)"
            : isArith
            ? "$(" + translateArithmetic(inner.substr(1, inner.size() - 2)) + ")"
            : "$(" + translateLine(inner, dir) + ")";
        pieces.push_back(replacement);
        result += '\x01';
        result += std::to_string(pieces.size() - 1);
        result += '\x02';
    }
    return result;
}

std::string restorePlaceholders(const std::string& word, const std::vector<std::string>& pieces) {
    std::string result;
    result.reserve(word.size());
    for (size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '\x01') {
            size_t j = i + 1;
            std::string idxStr;
            while (j < word.size() && word[j] != '\x02') { idxStr += word[j]; ++j; }
            size_t idx = static_cast<size_t>(std::atoi(idxStr.c_str()));
            if (idx < pieces.size()) result += pieces[idx];
            i = j;
        } else {
            result += word[i];
        }
    }
    return result;
}

// Wraps a value in double quotes for PowerShell, doubling any embedded
// quote characters (PowerShell's escape convention inside "..."). Mirrors
// CommandMap.cpp's psQuote, which isn't exposed via CommandMap.h.
std::string psQuoteLocal(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size() + 2);
    escaped += '"';
    for (char c : value) {
        if (c == '"') escaped += '"';
        escaped += c;
    }
    escaped += '"';
    return escaped;
}

// One pipeline stage: a simple command plus any trailing redirect.
struct Stage {
    std::vector<std::string> words;
    std::string redirectOp;   // "" or "<" (stdin from file)
    std::string redirectTarget;
    std::vector<std::pair<std::string, std::string>> outRedirects;  // (op, target): >, >>, 2>, &>, 2>&1 ...
};

// Renders one output redirect for the target shell. /dev/null and $null are
// swapped, and bash's "&>" becomes PowerShell's "*>" (and back, portably).
std::string renderRedirect(const std::string& op, const std::string& target, Direction dir) {
    bool dup = op.size() >= 2 && op[op.size() - 2] == '&' && std::isdigit(static_cast<unsigned char>(op.back()));  // 2>&1, >&2
    if (dir == Direction::BashToPowerShell) {
        std::string o = op;
        if (o.size() > 1 && o[0] == '&' && o[1] == '>') o[0] = '*';
        if (dup) return o;  // same meaning in PowerShell
        if (target == "/dev/null") return o + " $null";
        // A target with a variable or a space needs quotes: `> "$n.txt"` must not become `> $env:n.txt`.
        bool quoted = !target.empty() && (target[0] == '"' || target[0] == '\'');
        if (!quoted && target.find_first_of("$ ") != std::string::npos) return o + " \"" + target + "\"";
        return o + " " + target;
    }
    if (dup) return op[0] == '*' ? "2" + op.substr(1) : op;
    std::string t = (target == "$null") ? "/dev/null" : target;
    if (op[0] == '*') return std::string(op == "*>>" ? ">>" : ">") + " " + t + " 2>&1";
    return op + " " + t;
}

// Recognizes PowerShell's `$env:NAME = value` assignment shape and turns it
// into Bash's `export NAME=value`. This has no "command name" to look up in
// CommandMap, so it's handled here before falling through to the general
// per-command translation. Note: by the time a stage reaches here, word
// expansion has already turned "$env:NAME" into "$NAME" (see
// expandPowerShellEnvVars), so the three-word shape to match is
// "$NAME", "=", value.
std::string tryTranslateEnvAssignment(const Stage& stage) {
    if (stage.words.size() < 3) return "";
    const std::string& lhs = stage.words[0];
    if (lhs.size() < 2 || lhs[0] != '$') return "";
    if (stage.words[1] != "=") return "";

    std::string name = lhs.substr(1);
    std::ostringstream oss;
    oss << "export " << name << "=" << stage.words[2];
    for (size_t i = 3; i < stage.words.size(); ++i) oss << ' ' << stage.words[i];
    return oss.str();
}

// Recognizes Bash's bare `NAME=value` assignment shape (no `export`, no
// spaces around '=' -- that's what makes it an assignment word rather than
// a command name) and turns it into PowerShell's `$env:NAME = "value"`.
// This is extremely common combined with command substitution, e.g.
// `X=$(cmd)`, so it has to run before the general per-command lookup, which
// would otherwise treat "X=$(cmd)" as an unrecognized command name.
std::string tryTranslateBashAssignment(const Stage& stage) {
    if (stage.words.empty()) return "";
    const std::string& first = stage.words[0];
    size_t eq = first.find('=');
    if (eq == std::string::npos || eq == 0) return "";
    if (!std::isalpha(static_cast<unsigned char>(first[0])) && first[0] != '_') return "";
    for (size_t i = 1; i < eq; ++i) {
        char c = first[i];
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return "";
    }
    std::string name = first.substr(0, eq);
    std::string value = first.substr(eq + 1);
    std::ostringstream oss;
    oss << "$env:" << name << " = " << psQuoteLocal(value);
    for (size_t i = 1; i < stage.words.size(); ++i) oss << ' ' << psQuoteLocal(stage.words[i]);
    return oss.str();
}

std::string translateStage(const Stage& stage, Direction dir) {
    if (stage.words.empty()) return "";

    std::string translated;
    if (dir == Direction::PowerShellToBash) {
        translated = tryTranslateEnvAssignment(stage);
    } else {
        translated = tryTranslateBashAssignment(stage);
    }
    if (translated.empty()) {
        std::string name = stage.words[0];
        std::vector<std::string> args(stage.words.begin() + 1, stage.words.end());
        translated = translateSimpleCommand(name, args, dir);
        // A bare `test`/`[ ]` is a command whose success decides `&&` / `||`.
        // The boolean alone would only print True/False, so turn it into a
        // command that fails when the test is false (if/while conditions go
        // through translateCondition and keep the plain boolean).
        if (dir == Direction::BashToPowerShell && (name == "test" || name == "[") && !translated.empty() &&
            translated[0] == '(') {
            translated = "Get-Item -LiteralPath (" + translated + " ? \".\" : \"::none\") -ErrorAction SilentlyContinue | Out-Null";
        }
    }

    if (!stage.redirectOp.empty()) {
        if (stage.redirectOp == "<") {
            // Approximate stdin redirection from a file by piping its
            // content into the command; neither shell's native operator
            // maps to the other's cleanly enough to keep using "<" as-is.
            std::string catCmd = dir == Direction::BashToPowerShell
                                      ? "Get-Content " + stage.redirectTarget
                                      : "cat " + stage.redirectTarget;
            translated = catCmd + " | " + translated;
        }
    }
    for (const auto& r : stage.outRedirects) translated += " " + renderRedirect(r.first, r.second, dir);
    return translated;
}

// A chain segment is one or more pipeline stages joined by '|'.
std::string translateSegment(const std::vector<Token>& tokens, Direction dir) {
    std::vector<Stage> stages;
    Stage current;

    size_t i = 0;
    while (i < tokens.size()) {
        const Token& t = tokens[i];
        if (t.type == TokenType::Word) {
            std::vector<std::string> subs;
            std::string withPlaceholders = expandCommandSubstitution(t.text, dir, subs);
            std::string expanded = expandEnvVars(withPlaceholders, dir);
            current.words.push_back(subs.empty() ? expanded : restorePlaceholders(expanded, subs));
            ++i;
        } else if (t.type == TokenType::Pipe) {
            stages.push_back(current);
            current = Stage{};
            ++i;
        } else if (t.type == TokenType::RedirOut || t.type == TokenType::RedirAppend ||
                   t.type == TokenType::RedirIn) {
            bool isDup = t.text.size() >= 2 && t.text[t.text.size() - 2] == '&' && std::isdigit(static_cast<unsigned char>(t.text.back()));
            bool hasTarget = !isDup && i + 1 < tokens.size() && tokens[i + 1].type == TokenType::Word;
            std::string target = hasTarget ? expandEnvVars(tokens[i + 1].text, dir) : "";
            if (t.type == TokenType::RedirIn) {
                current.redirectOp = t.text;
                current.redirectTarget = target;
            } else {
                current.outRedirects.emplace_back(t.text, target);
            }
            i += hasTarget ? 2 : 1;
        } else {
            ++i; // shouldn't happen within a segment
        }
    }
    stages.push_back(current);

    std::ostringstream oss;
    for (size_t s = 0; s < stages.size(); ++s) {
        if (s > 0) oss << " | ";
        oss << translateStage(stages[s], dir);
    }
    return oss.str();
}

// ---------------------------------------------------------------------------
// Single-line control flow: for/while/until/if, function defs, subshells.
// The REPL reads one line at a time, so only the single-line compound forms
// (statements separated by ';' rather than newlines) are supported, e.g.
// `for f in *.txt; do echo $f; done`, not a multi-line script pasted in.
// ---------------------------------------------------------------------------

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

// Slices the original line text spanned by tokens [from, to), trimmed.
std::string sliceTokens(const std::string& line, const std::vector<Token>& tokens, size_t from, size_t to) {
    if (from >= tokens.size() || to > tokens.size() || from >= to) return "";
    size_t startPos = tokens[from].start;
    size_t endPos = (to < tokens.size()) ? tokens[to].start : line.size();
    if (endPos < startPos) return "";
    return trim(line.substr(startPos, endPos - startPos));
}

// Scans tokens from `from` for a Word token whose text is one of `targets`,
// immediately preceded by a Semi token, at nesting depth 0 -- nested
// for/while/until/if...done/fi compounds increment/decrement depth so an
// inner "done"/"fi" isn't mistaken for the enclosing construct's. Returns
// the index of that Semi token (npos if not found).
size_t findKeywordAfterSemi(const std::vector<Token>& tokens, size_t from, const std::vector<std::string>& targets) {
    int depth = 0;
    for (size_t i = from; i < tokens.size(); ++i) {
        if (tokens[i].type != TokenType::Word) continue;
        const std::string& w = tokens[i].text;
        bool precededBySemi = i > 0 && tokens[i - 1].type == TokenType::Semi;
        if (depth == 0 && precededBySemi) {
            for (const auto& t : targets) {
                if (w == t) return i - 1;
            }
        }
        if (w == "for" || w == "while" || w == "until" || w == "if") ++depth;
        else if ((w == "done" || w == "fi") && depth > 0) --depth;
    }
    return std::string::npos;
}

bool containsGlobChar(const std::string& s) {
    return s.find_first_of("*?[") != std::string::npos;
}

bool parseBraceRange(const std::string& s, long& lo, long& hi) {
    if (s.size() < 5 || s.front() != '{' || s.back() != '}') return false;
    auto dotdot = s.find("..");
    if (dotdot == std::string::npos) return false;
    std::string loStr = s.substr(1, dotdot - 1);
    std::string hiStr = s.substr(dotdot + 2, s.size() - 1 - (dotdot + 2));
    if (loStr.empty() || hiStr.empty()) return false;
    char* end1 = nullptr; char* end2 = nullptr;
    lo = std::strtol(loStr.c_str(), &end1, 10);
    hi = std::strtol(hiStr.c_str(), &end2, 10);
    return *end1 == '\0' && *end2 == '\0';
}

// Tokenizes `text` into words and fully expands each (command substitution
// + env vars), the same processing a word gets inside a normal pipeline
// stage. Used for `for x in <this>` lists.
std::vector<std::string> translateWordList(const std::string& text, Direction dir) {
    std::vector<std::string> out;
    for (const auto& t : tokenize(text)) {
        if (t.type != TokenType::Word) continue;
        std::vector<std::string> subs;
        std::string withPlaceholders = expandCommandSubstitution(t.text, dir, subs);
        std::string expanded = expandEnvVars(withPlaceholders, dir);
        out.push_back(subs.empty() ? expanded : restorePlaceholders(expanded, subs));
    }
    return out;
}

// Translates a `for x in LIST` list into a PowerShell iterable expression:
// a numeric range for `{lo..hi}`, a wildcard file listing for a single glob
// word, or an array literal otherwise.
std::string translateForList(const std::string& listText, Direction dir) {
    auto items = translateWordList(listText, dir);
    if (items.size() == 1) {
        long lo, hi;
        if (parseBraceRange(items[0], lo, hi)) return "(" + std::to_string(lo) + ".." + std::to_string(hi) + ")";
        if (containsGlobChar(items[0])) return "(Get-ChildItem " + psQuoteLocal(items[0]) + " | ForEach-Object { $_.FullName.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/' })";
    }
    std::ostringstream oss;
    oss << "@(";
    for (size_t i = 0; i < items.size(); ++i) { if (i) oss << ','; oss << psQuoteLocal(items[i]); }
    oss << ')';
    return oss.str();
}

// Translates a while/until/if condition. Recognizes `[ ... ]`/`test ...`
// (reusing CommandMap's tr_test via translateSimpleCommand) and the literal
// `true`/`false`. Anything else falls back to running the translated
// command and treating its output as the condition -- an approximation,
// since PowerShell has no direct exit-code-as-boolean equivalent here.
std::string translateCondition(const std::string& text, Direction dir) {
    std::string t = trim(text);
    auto tokens = tokenize(t);
    if (!tokens.empty() && tokens[0].type == TokenType::Word && (tokens[0].text == "[" || tokens[0].text == "test")) {
        std::vector<std::string> args;
        for (size_t i = 1; i < tokens.size(); ++i) if (tokens[i].type == TokenType::Word) args.push_back(expandEnvVars(tokens[i].text, dir));
        return translateSimpleCommand(tokens[0].text, args, dir);
    }
    if (t == "true") return "$true";
    if (t == "false") return "$false";
    return "(" + translateLine(t, dir) + ")";
}

// Parses an if/elif chain starting at tokens[ifIdx] (text "if" or "elif").
// Sets `endIdx` to the index of the "fi" token that closes it (nested elif
// chains resolve to the same outermost "fi"). Returns "" on malformed input.
std::string parseIfChain(const std::string& line, const std::vector<Token>& tokens, size_t ifIdx, Direction dir, size_t& endIdx) {
    size_t condStart = ifIdx + 1;
    size_t thenSemi = findKeywordAfterSemi(tokens, condStart, {"then"});
    if (thenSemi == std::string::npos) { endIdx = tokens.size(); return ""; }
    std::string condExpr = translateCondition(sliceTokens(line, tokens, condStart, thenSemi), dir);

    size_t bodyStart = thenSemi + 2; // skip the Semi and the "then" word
    size_t branchSemi = findKeywordAfterSemi(tokens, bodyStart, {"else", "elif", "fi"});
    if (branchSemi == std::string::npos) { endIdx = tokens.size(); return ""; }
    std::string thenBody = translateLine(sliceTokens(line, tokens, bodyStart, branchSemi), dir);

    size_t kwIdx = branchSemi + 1;
    const std::string& kw = tokens[kwIdx].text;
    std::ostringstream oss;
    oss << "if (" << condExpr << ") { " << thenBody << " }";
    if (kw == "fi") {
        endIdx = kwIdx;
    } else if (kw == "else") {
        size_t fiSemi = findKeywordAfterSemi(tokens, kwIdx + 1, {"fi"});
        if (fiSemi == std::string::npos) { endIdx = tokens.size(); return ""; }
        oss << " else { " << translateLine(sliceTokens(line, tokens, kwIdx + 1, fiSemi), dir) << " }";
        endIdx = fiSemi + 1;
    } else { // elif
        size_t nestedEnd;
        std::string nested = parseIfChain(line, tokens, kwIdx, dir, nestedEnd);
        if (nested.empty()) { endIdx = tokens.size(); return ""; }
        oss << " else { " << nested << " }";
        endIdx = nestedEnd;
    }
    return oss.str();
}

// Translates whatever (if anything) follows a compound construct's closing
// keyword token at `closeIdx`, reproducing the chaining operator that led
// into it (';', '&&', '||') so `for ...; done; echo next` keeps working.
std::string translateRemainder(const std::string& line, const std::vector<Token>& tokens, size_t closeIdx, Direction dir) {
    if (closeIdx + 1 >= tokens.size()) return "";
    size_t remStart = closeIdx + 1;
    std::string op = ";";
    if (tokens[remStart].type == TokenType::Semi) { op = ";"; ++remStart; }
    else if (tokens[remStart].type == TokenType::And) { op = "&&"; ++remStart; }
    else if (tokens[remStart].type == TokenType::Or) { op = "||"; ++remStart; }
    if (remStart >= tokens.size()) return "";
    std::string remainderText = line.substr(tokens[remStart].start);
    return " " + op + " " + translateLine(remainderText, dir);
}

std::string tryTranslateCompound(const std::string& line, Direction dir) {
    if (dir != Direction::BashToPowerShell) return "";
    auto tokens = tokenize(line);
    if (tokens.empty() || tokens[0].type != TokenType::Word) return "";
    const std::string& kw = tokens[0].text;

    if (kw == "for") {
        if (tokens.size() < 3 || tokens[1].type != TokenType::Word || tokens[2].type != TokenType::Word || tokens[2].text != "in")
            return "";
        const std::string& var = tokens[1].text;
        size_t doSemi = findKeywordAfterSemi(tokens, 3, {"do"});
        if (doSemi == std::string::npos) return "";
        std::string listExpr = translateForList(sliceTokens(line, tokens, 3, doSemi), dir);
        size_t bodyStart = doSemi + 2;
        size_t doneSemi = findKeywordAfterSemi(tokens, bodyStart, {"done"});
        if (doneSemi == std::string::npos) return "";
        std::string body = translateLine(sliceTokens(line, tokens, bodyStart, doneSemi), dir);
        // The body's "$var" references were already expanded to "$env:var"
        // (every bash variable maps to an env var in this translator), so
        // the loop must drive a temp PowerShell variable and copy it into
        // $env:var each iteration rather than binding "$var" itself.
        return "foreach ($__" + var + " in " + listExpr + ") { $env:" + var + " = $__" + var + "; " + body + " }" +
               translateRemainder(line, tokens, doneSemi + 1, dir);
    }

    if (kw == "while" || kw == "until") {
        size_t doSemi = findKeywordAfterSemi(tokens, 1, {"do"});
        if (doSemi == std::string::npos) return "";
        std::string cond = translateCondition(sliceTokens(line, tokens, 1, doSemi), dir);
        if (kw == "until") cond = "-not (" + cond + ")";
        size_t bodyStart = doSemi + 2;
        size_t doneSemi = findKeywordAfterSemi(tokens, bodyStart, {"done"});
        if (doneSemi == std::string::npos) return "";
        std::string body = translateLine(sliceTokens(line, tokens, bodyStart, doneSemi), dir);
        return "while (" + cond + ") { " + body + " }" + translateRemainder(line, tokens, doneSemi + 1, dir);
    }

    if (kw == "if") {
        size_t endIdx;
        std::string translated = parseIfChain(line, tokens, 0, dir, endIdx);
        if (translated.empty()) return "";
        return translated + translateRemainder(line, tokens, endIdx, dir);
    }

    return "";
}

// `... | while read VAR; do BODY; done` -- the pipe feeds ForEach-Object, VAR is
// set from $_ on every pass. `compound` starts at the word `while`.
std::string tryTranslateReadLoop(const std::string& compound, Direction dir) {
    if (dir != Direction::BashToPowerShell) return "";
    auto tokens = tokenize(compound);
    if (tokens.size() < 4 || tokens[1].type != TokenType::Word || tokens[1].text != "read") return "";
    std::string var;
    size_t k = 2;
    for (; k < tokens.size() && tokens[k].type == TokenType::Word; ++k) {
        if (tokens[k].text[0] == '-') continue;
        var = tokens[k].text;
        ++k;
        break;
    }
    if (var.empty()) var = "REPLY";
    size_t doSemi = findKeywordAfterSemi(tokens, 1, {"do"});
    if (doSemi == std::string::npos) return "";
    size_t doneSemi = findKeywordAfterSemi(tokens, doSemi + 2, {"done"});
    if (doneSemi == std::string::npos) return "";
    std::string body = translateLine(sliceTokens(compound, tokens, doSemi + 2, doneSemi), dir);
    return "ForEach-Object { $env:" + var + " = \"$_\"; " + body + " }" + translateRemainder(compound, tokens, doneSemi + 1, dir);
}

// Index of the `}` that closes the `{` at `open` (quotes skipped), or npos.
size_t findClosingBrace(const std::string& s, size_t open) {
    int depth = 0;
    char quote = 0;
    for (size_t i = open; i < s.size(); ++i) {
        char c = s[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '{') ++depth;
        else if (c == '}' && --depth == 0) return i;
    }
    return std::string::npos;
}

// `NAME() { body }` or `function NAME { body }` -- must be the whole line
// (no trailing chained commands after the closing brace).
std::string tryTranslateFunctionDef(const std::string& line, Direction dir) {
    if (dir != Direction::BashToPowerShell) return "";
    std::string s = trim(line);
    if (s.empty() || s.back() != '}') return "";

    std::string name;
    size_t bodyOpen = std::string::npos;

    size_t paren = s.find("()");
    if (paren != std::string::npos && paren > 0) {
        std::string before = s.substr(0, paren);
        bool valid = std::isalpha(static_cast<unsigned char>(before[0])) || before[0] == '_';
        for (char c : before) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) valid = false;
        if (valid) {
            size_t rest = paren + 2;
            while (rest < s.size() && std::isspace(static_cast<unsigned char>(s[rest]))) ++rest;
            if (rest < s.size() && s[rest] == '{') { name = before; bodyOpen = rest; }
        }
    }
    if (bodyOpen == std::string::npos && s.rfind("function ", 0) == 0) {
        size_t p = 9;
        while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
        size_t nameStart = p;
        while (p < s.size() && (std::isalnum(static_cast<unsigned char>(s[p])) || s[p] == '_')) ++p;
        if (p > nameStart) {
            name = s.substr(nameStart, p - nameStart);
            while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
            if (p + 1 < s.size() && s[p] == '(' && s[p + 1] == ')') p += 2;
            while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
            if (p < s.size() && s[p] == '{') bodyOpen = p; else name.clear();
        }
    }
    if (bodyOpen == std::string::npos || name.empty()) return "";

    std::string body = s.substr(bodyOpen + 1, s.size() - bodyOpen - 2);
    return "function " + name + " { " + translateLine(body, dir) + " }";
}

// A whole line wrapped in `( ... )` -- bash subshell grouping.
std::string tryTranslateSubshell(const std::string& line, Direction dir) {
    if (dir != Direction::BashToPowerShell) return "";
    std::string s = trim(line);
    if (s.size() < 2 || s.front() != '(' || s.back() != ')') return "";
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') { --depth; if (depth == 0 && i != s.size() - 1) return ""; }
    }
    if (depth != 0) return "";
    return "& { " + translateLine(s.substr(1, s.size() - 2), dir) + " }";
}

} // namespace

// PolyShell's friendlier pipe: a lone " -> ", " => " or " to " outside quotes means "|".
std::string arrowToPipe(const std::string& s) {
    if (s.find("->") == std::string::npos && s.find("=>") == std::string::npos && s.find("to") == std::string::npos) return s;
    auto sp = [&](size_t i) { return i < s.size() && std::isspace(static_cast<unsigned char>(s[i])); };
    std::string out;
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (quote) { if (c == quote) quote = 0; out += c; continue; }
        if (c == '"' || c == '\'') { quote = c; out += c; continue; }
        if (i > 0 && sp(i - 1)) {
            size_t len = 0;
            if ((c == '-' || c == '=') && i + 1 < s.size() && s[i + 1] == '>') len = 2;
            else if (c == 't' && i + 1 < s.size() && s[i + 1] == 'o') len = 2;
            if (len && sp(i + len)) {
                // "to" only counts as a pipe when a command follows (not at the end of the line)
                bool isTo = (c == 't');
                size_t j = i + len;
                while (sp(j)) ++j;
                if (!isTo || j < s.size()) {
                    out += '|';
                    i += len - 1;
                    continue;
                }
            }
        }
        out += c;
    }
    return out;
}


// Bash's `$_` (and `!$`) = last argument of the previous command in the chain,
// so `touch bla; code $_` needs no second "bla". PowerShell's `$_` means
// something else, which is why it is resolved here at translation time.
std::string substituteLastArg(const std::string& word, const std::string& last) {
    if (word == "!$") return last;
    std::string out;
    for (size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '$' && i + 1 < word.size() && word[i + 1] == '_' &&
            (i + 2 >= word.size() || !(std::isalnum(static_cast<unsigned char>(word[i + 2])) || word[i + 2] == '_'))) {
            out += last;
            ++i;
        } else if (word.compare(i, 4, "${_}") == 0) {
            out += last;
            i += 3;
        } else {
            out += word[i];
        }
    }
    return out;
}

std::string translateLine(const std::string& rawLine, Direction dir) {
    const std::string line = arrowToPipe(rawLine);
    if (dir == Direction::BashToPowerShell) {
        // Function defs and subshell groupings are only recognized as the
        // entire line.
        std::string whole = tryTranslateFunctionDef(line, dir);
        if (whole.empty()) whole = tryTranslateSubshell(line, dir);
        if (!whole.empty()) return whole;

        // `f() { ...; }; f arg` -- a function definition followed by more commands.
        {
            size_t brace = line.find('{');
            size_t paren = line.find("()");
            bool defHead = brace != std::string::npos && (line.rfind("function ", 0) == 0 || (paren != std::string::npos && paren < brace));
            if (defHead) {
                size_t close = findClosingBrace(line, brace);
                if (close != std::string::npos && close + 1 < line.size()) {
                    std::string def = tryTranslateFunctionDef(trim(line.substr(0, close + 1)), dir);
                    std::string rest = trim(line.substr(close + 1));
                    while (!rest.empty() && (rest[0] == ';' || rest[0] == ' ')) rest.erase(0, 1);
                    if (!def.empty()) return rest.empty() ? def : def + " ; " + translateLine(rest, dir);
                }
            }
        }

        // for/while/until/if can appear anywhere a new top-level statement
        // starts, e.g. `x=0; while ...; done`, not just at the very start of
        // the line -- scan for the first such position.
        auto scanTokens = tokenize(line);
        for (size_t i = 0; i < scanTokens.size(); ++i) {
            if (scanTokens[i].type != TokenType::Word) continue;
            const std::string& w = scanTokens[i].text;
            if (w != "for" && w != "while" && w != "until" && w != "if") continue;
            if (w == "while" && i > 0 && scanTokens[i - 1].type == TokenType::Pipe) {
                std::string loop = tryTranslateReadLoop(line.substr(scanTokens[i].start), dir);
                if (loop.empty()) break;
                return translateLine(line.substr(0, scanTokens[i - 1].start), dir) + " | " + loop;
            }
            bool atStart = (i == 0);
            bool afterTopOp = i > 0 && (scanTokens[i - 1].type == TokenType::Semi ||
                                         scanTokens[i - 1].type == TokenType::And ||
                                         scanTokens[i - 1].type == TokenType::Or);
            if (!atStart && !afterTopOp) continue;

            std::string compoundPart = line.substr(scanTokens[i].start);
            std::string compoundTranslated = tryTranslateCompound(compoundPart, dir);
            if (compoundTranslated.empty()) break; // malformed; fall through to normal handling

            if (atStart) return compoundTranslated;
            std::string opText = scanTokens[i - 1].text;
            std::string prefixTranslated = translateLine(line.substr(0, scanTokens[i - 1].start), dir);
            return prefixTranslated + " " + opText + " " + compoundTranslated;
        }
    }
    std::vector<Token> tokens = tokenize(line);
    if (tokens.empty()) return "";

    // Split the token stream into segments at top-level ';', '&&', '||',
    // remembering which operator preceded each segment so it can be
    // reproduced verbatim (both Bash and modern PowerShell support the same
    // chaining operators).
    std::ostringstream result;
    std::vector<Token> segment;
    std::string pendingOp;
    std::string lastArg;

    auto flushSegment = [&](bool background) {
        if (segment.empty()) return;
        if (!pendingOp.empty()) result << ' ' << pendingOp << ' ';
        if (dir == Direction::BashToPowerShell) {
            for (auto& t : segment) {
                if (t.type != TokenType::Word || lastArg.empty()) continue;
                if (line.substr(t.start, t.end - t.start).find('\'') != std::string::npos) continue;
                t.text = substituteLastArg(t.text, lastArg);
            }
            bool afterRedirect = false;
            for (const auto& t : segment) {
                if (t.type == TokenType::Word) {
                    if (!afterRedirect) lastArg = t.text;
                    afterRedirect = false;
                } else {
                    afterRedirect = t.type == TokenType::RedirOut || t.type == TokenType::RedirAppend || t.type == TokenType::RedirIn;
                }
            }
        }
        std::string translated = translateSegment(segment, dir);
        if (background) translated = "Start-Job -ScriptBlock { " + translated + " } | Out-Null";
        result << translated;
        segment.clear();
    };

    for (const auto& t : tokens) {
        if (t.type == TokenType::Semi || t.type == TokenType::And || t.type == TokenType::Or) {
            flushSegment(false);
            pendingOp = t.type == TokenType::Semi ? ";" : t.text;
        } else if (t.type == TokenType::Background) {
            // '&' backgrounds the segment just closed; what follows (if
            // anything) continues immediately, same as bash.
            flushSegment(true);
            pendingOp = ";";
        } else {
            segment.push_back(t);
        }
    }
    flushSegment(false);

    return result.str();
}

// ---------------------------------------------------------------------------
// Multi-line bash input

namespace {

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : text) {
        if (c == '\n') { lines.push_back(cur); cur.clear(); }
        else if (c != '\r') cur += c;
    }
    lines.push_back(cur);
    return lines;
}

struct HeredocMark {
    size_t start = std::string::npos, end = 0;  // span of the `<<'EOT'` marker in the line
    std::string delim;
    bool quoted = false, dash = false;
};

// First `<<WORD` / `<<-WORD` / `<<'WORD'` outside quotes (here-strings `<<<` excluded).
bool findHeredoc(const std::string& line, HeredocMark& m) {
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])))) return false;
        if (c != '<' || i + 1 >= line.size() || line[i + 1] != '<') continue;
        if (i + 2 < line.size() && line[i + 2] == '<') { i += 2; continue; }
        size_t p = i + 2;
        m.dash = p < line.size() && line[p] == '-';
        if (m.dash) ++p;
        while (p < line.size() && line[p] == ' ') ++p;
        m.quoted = p < line.size() && (line[p] == '\'' || line[p] == '"');
        char q = m.quoted ? line[p++] : 0;
        size_t b = p;
        while (p < line.size() && (std::isalnum(static_cast<unsigned char>(line[p])) || line[p] == '_')) ++p;
        if (p == b) continue;
        m.delim = line.substr(b, p - b);
        if (q && p < line.size() && line[p] == q) ++p;
        m.start = i;
        m.end = p;
        return true;
    }
    return false;
}

std::string stripLeadingTabs(const std::string& s) {
    size_t n = s.find_first_not_of('\t');
    return n == std::string::npos ? "" : s.substr(n);
}

bool isHeredocEnd(const std::string& line, const HeredocMark& m) {
    return (m.dash ? stripLeadingTabs(line) : line) == m.delim;
}

}  // namespace

bool bashInputIncomplete(const std::string& text) {
    std::vector<std::string> lines = splitLines(text);
    int depth = 0;  // if/for/while/until/case/{ ... fi/done/esac/}
    int parens = 0;
    char quote = 0;
    for (size_t li = 0; li < lines.size(); ++li) {
        const std::string& line = lines[li];
        HeredocMark hd;
        if (!quote && findHeredoc(line, hd)) {
            size_t k = li + 1;
            while (k < lines.size() && !isHeredocEnd(lines[k], hd)) ++k;
            if (k >= lines.size()) return true;
            li = k;  // the body is data, skip it
            continue;
        }
        bool cmdStart = !quote;
        std::string word;
        auto endWord = [&] {
            if (word.empty()) return;
            if (cmdStart) {
                if (word == "if" || word == "for" || word == "while" || word == "until" || word == "case" || word == "{") ++depth;
                else if ((word == "fi" || word == "done" || word == "esac" || word == "}") && depth > 0) --depth;
            }
            // After these words a new command starts again.
            cmdStart = word == "then" || word == "do" || word == "else" || word == "elif" || word == "{" || word == "!" ||
                       word == "if" || word == "while" || word == "until";
            word.clear();
        };
        for (size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            if (quote) {
                if (c == '\\' && quote == '"' && i + 1 < line.size()) { ++i; continue; }
                if (c == quote) quote = 0;
                continue;
            }
            if (c == '\\' && i + 1 < line.size()) { word += 'x'; ++i; continue; }
            if (c == '"' || c == '\'') { quote = c; word += 'x'; continue; }
            if (c == '#' && word.empty()) break;
            if (c == ' ' || c == '\t') { endWord(); continue; }
            if (c == ';' || c == '|' || c == '&') { endWord(); cmdStart = true; continue; }
            if (c == '(') {
                endWord();
                if (i + 1 < line.size() && line[i + 1] == ')') { ++i; cmdStart = true; continue; }  // f()
                ++parens;
                cmdStart = true;
                continue;
            }
            if (c == ')') { endWord(); if (parens > 0) --parens; continue; }
            word += c;
        }
        endWord();
    }
    if (quote || depth > 0 || parens > 0) return true;
    // A trailing backslash or a dangling && || | wants the next line too.
    std::string last;
    for (size_t i = lines.size(); i-- > 0;) {
        size_t e = lines[i].find_last_not_of(" \t");
        if (e != std::string::npos) { last = lines[i].substr(0, e + 1); break; }
    }
    if (last.empty()) return false;
    auto endsWith = [&](const std::string& s) { return last.size() >= s.size() && last.compare(last.size() - s.size(), s.size(), s) == 0; };
    return last.back() == '\\' || last.back() == '|' || endsWith("&&");
}

std::string joinBashBlock(const std::string& text) {
    std::vector<std::string> lines = splitLines(text);
    std::string out;
    auto append = [&](const std::string& piece) {
        if (out.empty()) { out = piece; return; }
        if (out.back() == '\\') { out.pop_back(); out += " " + piece; return; }
        static const char* kOpen[] = {"then", "do", "else", "{", "&&", "||", "|", ";", "("};
        bool open = false;
        for (const char* o : kOpen) {
            std::string w = o;
            if (out.size() >= w.size() && out.compare(out.size() - w.size(), w.size(), w) == 0 &&
                (out.size() == w.size() || w.size() == 1 || out[out.size() - w.size() - 1] == ' '))
                open = true;
        }
        out += (open ? " " : "; ") + piece;
    };
    for (size_t li = 0; li < lines.size(); ++li) {
        std::string t = trim(lines[li]);
        if (t.empty() || t[0] == '#') continue;
        HeredocMark hd;
        if (!findHeredoc(t, hd)) { append(t); continue; }
        // Heredoc -> printf '%s\n' 'line' ..., which the translator already knows.
        std::vector<std::string> body;
        size_t k = li + 1;
        for (; k < lines.size() && !isHeredocEnd(lines[k], hd); ++k) body.push_back(hd.dash ? stripLeadingTabs(lines[k]) : lines[k]);
        li = k;
        std::string args;
        for (const auto& l : body) {
            std::string q;
            if (hd.quoted && l.find('\'') == std::string::npos) {
                q = "'" + l + "'";
            } else {
                q = "\"";
                for (char c : l) {
                    if (c == '"' || c == '`' || (hd.quoted && (c == '$' || c == '\\'))) q += '\\';
                    q += c;
                }
                q += "\"";
            }
            args += " " + q;
        }
        std::string cmd = trim(t.substr(0, hd.start) + " " + t.substr(hd.end));
        std::string print = body.empty() ? "printf ''" : "printf '%s\\n'" + args;
        std::string piece;
        if (cmd == "cat") piece = print;
        else if (cmd.rfind("cat >", 0) == 0) piece = print + " " + trim(cmd.substr(3));
        else piece = print + " | " + cmd;
        append(piece);
    }
    return out;
}
