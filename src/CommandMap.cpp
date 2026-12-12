#include "CommandMap.h"
#include "NativeCommands.h"
#include "Awk.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <unordered_map>
#include "Util.h"
using util::toLower;

namespace {

// ---------------------------------------------------------------------------
// Shared quoting helpers
// ---------------------------------------------------------------------------

// Wraps a value in double quotes for PowerShell so it is always treated as a
// string literal, unless it's already a PowerShell variable/expression
// reference (starts with '$'), which must stay unquoted to be evaluated.
std::string psQuote(const std::string& value) {
    if (!value.empty() && value[0] == '$') return value;

    std::string escaped;
    escaped.reserve(value.size() + 2);
    escaped += '"';
    for (char c : value) {
        if (c == '"') escaped += '"'; // PowerShell doubles embedded quotes
        escaped += c;
    }
    escaped += '"';
    return escaped;
}

// Wraps a value in single quotes for Bash unless it's a variable reference
// ($VAR), which must stay unquoted (or double-quoted) to expand.
std::string shQuote(const std::string& value) {
    if (!value.empty() && value[0] == '$') return value;
    if (value.find_first_of(" \t'\"|&;()<>$") == std::string::npos) return value;

    std::string escaped = "'";
    for (char c : value) {
        if (c == '\'') escaped += "'\\''"; // close, escaped quote, reopen
        else escaped += c;
    }
    escaped += '\'';
    return escaped;
}

std::string joinQuotedPS(const std::vector<std::string>& args, size_t start = 0) {
    std::ostringstream oss;
    for (size_t i = start; i < args.size(); ++i) {
        if (i > start) oss << ' ';
        oss << psQuote(args[i]);
    }
    return oss.str();
}

// Joins multiple paths as a single PowerShell array literal (comma-separated),
// since cmdlets like Remove-Item/Get-Content bind their Path parameter
// positionally as one array argument, not as separate positional arguments.
std::string joinQuotedPSArray(const std::vector<std::string>& args) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) oss << ',';
        oss << psQuote(args[i]);
    }
    return oss.str();
}

std::string joinQuotedSh(const std::vector<std::string>& args, size_t start = 0) {
    std::ostringstream oss;
    for (size_t i = start; i < args.size(); ++i) {
        if (i > start) oss << ' ';
        oss << shQuote(args[i]);
    }
    return oss.str();
}

// Splits args into flags (starting with '-') and positional operands.
struct ParsedArgs {
    std::vector<std::string> flags;
    std::vector<std::string> operands;
};

ParsedArgs splitFlags(const std::vector<std::string>& args) {
    ParsedArgs result;
    for (const auto& a : args) {
        if (a.size() > 1 && a[0] == '-' && a != "-") {
            result.flags.push_back(a);
        } else {
            result.operands.push_back(a);
        }
    }
    return result;
}

bool hasFlag(const ParsedArgs& pa, const std::string& shortName, const std::string& longName = "") {
    for (const auto& f : pa.flags) {
        if (f == shortName || (!longName.empty() && f == longName)) return true;
        if (!shortName.empty() && shortName.size() == 2 && f.size() > 1 && f[0] == '-' && f[1] != '-') {
            if (f.find(shortName[1]) != std::string::npos) return true;
        }
    }
    return false;
}

// Case-insensitive check for a PowerShell-style named flag such as "-Recurse".
bool hasPSFlag(const std::vector<std::string>& args, const std::string& name) {
    std::string lname = toLower(name);
    for (const auto& a : args) {
        if (toLower(a) == lname) return true;
    }
    return false;
}

// Value following a PowerShell-style named parameter such as "-Filter *.txt".
std::string psParamValue(const std::vector<std::string>& args, const std::string& name) {
    std::string lname = toLower(name);
    for (size_t i = 0; i < args.size(); ++i) {
        if (toLower(args[i]) == lname && i + 1 < args.size()) return args[i + 1];
    }
    return "";
}

using Translator = std::function<std::string(const std::vector<std::string>&)>;

// ===========================================================================
// Bash -> PowerShell
// ===========================================================================

std::string tr_ls(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool all = hasFlag(pa, "-a", "--all");
    bool longFmt = hasFlag(pa, "-l");
    bool recurse = hasFlag(pa, "-R", "--recursive");

    std::ostringstream oss;
    oss << "Get-ChildItem";
    if (all) oss << " -Force";
    if (recurse) oss << " -Recurse";
    for (const auto& op : pa.operands) oss << ' ' << psQuote(op);
    // -t newest first, -S biggest first, -r turns the order around.
    bool byTime = hasFlag(pa, "-t"), bySize = hasFlag(pa, "-S"), rev = hasFlag(pa, "-r", "--reverse");
    if (byTime || bySize) {
        oss << " | Sort-Object " << (bySize ? "Length" : "LastWriteTime");
        if (!rev) oss << " -Descending";
    }
    if (longFmt) oss << " | Format-Table -AutoSize";
    // Plain ls prints names, not the Mode/LastWriteTime table -- that also
    // keeps `ls | grep x` / `ls | while read f` working on plain strings.
    else if (!byTime && !bySize) oss << " -Name";
    return oss.str();
}

std::string tr_cat(const std::vector<std::string>& args) {
    return "Get-Content " + joinQuotedPSArray(args);
}

std::string tr_rm(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
    bool force = hasFlag(pa, "-f") || hasFlag(pa, "--force");
    std::ostringstream oss;
    oss << "Remove-Item";
    if (recurse) oss << " -Recurse";
    if (force) oss << " -Force";
    if (!pa.operands.empty()) oss << ' ' << joinQuotedPSArray(pa.operands);
    return oss.str();
}

std::string tr_cp(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
    std::ostringstream oss;
    oss << "Copy-Item";
    if (recurse) oss << " -Recurse";
    if (pa.operands.size() > 2) {
        std::vector<std::string> sources(pa.operands.begin(), pa.operands.end() - 1);
        oss << " -Path " << joinQuotedPSArray(sources) << " -Destination " << psQuote(pa.operands.back());
    } else {
        for (const auto& op : pa.operands) oss << ' ' << psQuote(op);
    }
    return oss.str();
}

std::string tr_mv(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.size() > 2) {
        std::vector<std::string> sources(pa.operands.begin(), pa.operands.end() - 1);
        return "Move-Item -Path " + joinQuotedPSArray(sources) + " -Destination " + psQuote(pa.operands.back());
    }
    return "Move-Item " + joinQuotedPS(args);
}

std::string tr_mkdir(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::ostringstream oss;
    oss << "New-Item -ItemType Directory -Force";
    if (!pa.operands.empty()) oss << " -Path " << joinQuotedPSArray(pa.operands);
    oss << " | Out-Null";  // mkdir is silent, New-Item prints a listing
    return oss.str();
}

// mcd DIR: mkdir -p DIR, then cd into it.
std::string tr_mcd(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Write-Error 'usage: mcd DIR'";
    const std::string& dir = pa.operands.back();
    return tr_mkdir({dir}) + "; Set-Location " + joinQuotedPS({dir});
}

// add_to_file "text" FILE: echo "text" >> FILE (Add-Content appends a line, keeps the encoding).
std::string tr_add_to_file(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.size() < 2) return "Write-Error 'usage: add_to_file \"text\" FILE'";
    return "Add-Content -Path " + psQuote(pa.operands.back()) + " -Value " + psQuote(pa.operands[0]);
}

std::string tr_rmdir(const std::vector<std::string>& args) {
    // Only empty folders: Remove-Item without -Recurse asks before deleting a
    // folder that still has content, like bash's rmdir refuses to.
    return "Remove-Item " + joinQuotedPSArray(args);
}

std::string tr_touch(const std::vector<std::string>& args) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) oss << "; ";
        oss << "if (Test-Path " << psQuote(args[i]) << ") { (Get-Item "
            << psQuote(args[i]) << ").LastWriteTime = Get-Date } else { New-Item -ItemType File "
            << psQuote(args[i]) << " | Out-Null }";
    }
    return oss.str();
}

std::string tr_grep(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool ignoreCase = hasFlag(pa, "-i", "--ignore-case");
    bool invert = hasFlag(pa, "-v", "--invert-match");

    if (pa.operands.empty()) return "Select-String" + std::string(ignoreCase ? " -CaseSensitive:$false" : "");

    std::string pattern = pa.operands[0];
    bool fixedStr = hasFlag(pa, "-F", "--fixed-strings");
    bool onlyMatch = hasFlag(pa, "-o", "--only-matching");
    bool listFiles = hasFlag(pa, "-l", "--files-with-matches");
    if (hasFlag(pa, "-w", "--word-regexp") && !fixedStr) pattern = "\\b" + pattern + "\\b";
    std::ostringstream oss;
    oss << "Select-String -Pattern " << psQuote(pattern);
    if (fixedStr) oss << " -SimpleMatch";
    if (invert) oss << " -NotMatch";
    if (!ignoreCase) oss << " -CaseSensitive";
    bool recursive = hasFlag(pa, "-r", "--recursive") || hasFlag(pa, "-R", "--dereference-recursive");
    bool lineNum = hasFlag(pa, "-n", "--line-number");
    std::vector<std::string> files(pa.operands.begin() + 1, pa.operands.end());
    bool anyGlob = false;
    for (const auto& f : files) if (f.find_first_of("*?") != std::string::npos) anyGlob = true;
    bool showName = recursive || files.size() > 1 || anyGlob;
    // grep prints paths as typed (src/a.js), Select-String prints full ones.
    const std::string rel = "$_.Path.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/'";
    if (recursive) {
        std::string src = "Get-ChildItem -Recurse -File -Path ";
        if (files.empty()) src += "'.'"; else src += joinQuotedPSArray(files);
        oss.str(""); oss << src << " | Select-String -Pattern " << psQuote(pattern);
        if (fixedStr) oss << " -SimpleMatch";
        if (invert) oss << " -NotMatch";
        if (!ignoreCase) oss << " -CaseSensitive";
    } else if (!files.empty()) {
        oss << " -Path " << joinQuotedPSArray(files);
    }
    if (hasFlag(pa, "-c", "--count")) {
        oss << " | Measure-Object | Select-Object -ExpandProperty Count";
    } else if (onlyMatch) {
        oss << " | ForEach-Object { $_.Matches.Value }";
    } else if (listFiles) {
        oss << " | ForEach-Object { " << rel << " } | Select-Object -Unique";
    } else if (!files.empty() || recursive) {
        // Name / line-number prefixes exactly like grep: file:line:text
        std::string text = "";
        if (showName) text += "$(" + rel + "):";
        if (lineNum) text += "$($_.LineNumber):";
        text += "$($_.Line)";
        if (!showName && !lineNum) oss << " | ForEach-Object { $_.Line }";
        else oss << " | ForEach-Object { \"" << text << "\" }";
    } else if (lineNum) {
        oss << " | ForEach-Object { \"$($_.LineNumber):$($_.Line)\" }";
    }
    return oss.str();
}

// A -split pattern for a literal delimiter (regex characters escaped).
std::string splitDelim(const std::string& d) {
    std::string out;
    for (char c : d) {
        if (std::string(".|*+?()[]{}^$\\").find(c) != std::string::npos) out += '\\';
        out += c;
    }
    return psQuote(out);
}

std::string tr_find(const std::vector<std::string>& args) {
    std::string path = ".";
    std::string type;
    int maxDepth = 0;  // 0 = unlimited
    bool depthZero = false;  // -maxdepth 0: only the start path itself
    std::vector<std::pair<bool, std::string>> regexTests;  // (ignore case, pattern) for -regex / -iregex
    bool negate = false, orNames = false, doDelete = false;
    std::vector<std::string> names;       // -name patterns (several joined with -o)
    std::vector<std::string> conditions;
    std::vector<std::pair<bool, std::string>> pathTests;  // (negated, wildcard) for -path
    std::vector<std::string> exec;  // -exec CMD ARGS {} \; (the \; arrives as ";")
    for (size_t i = 0; i < args.size(); ++i) {
        bool hasNext = i + 1 < args.size();
        if ((args[i] == "-exec" || args[i] == "-execdir") && hasNext) {
            for (++i; i < args.size() && args[i] != ";" && args[i] != "+"; ++i) exec.push_back(args[i]);
        } else if (args[i] == "-not" || args[i] == "!") {
            negate = true;
            continue;
        } else if (args[i] == "-o" || args[i] == "-or") {
            orNames = true;
        } else if (args[i] == "(" || args[i] == ")") {
            // grouping: only the -name ... -o -name ... form is understood
        } else if (args[i] == "-delete") {
            doDelete = true;
        } else if ((args[i] == "-name" || args[i] == "-iname") && hasNext) {
            if (negate) conditions.push_back("$_.Name -notlike " + psQuote(args[++i]));
            else names.push_back(args[++i]);
        } else if ((args[i] == "-path" || args[i] == "-ipath") && hasNext) {
            pathTests.push_back({negate, args[++i]});
        } else if (args[i] == "-type" && hasNext) {
            type = args[++i];
        } else if (args[i] == "-maxdepth" && hasNext) {
            maxDepth = std::atoi(args[++i].c_str());
            depthZero = maxDepth == 0;
        } else if (args[i] == "-empty") {
            conditions.push_back("$(if ($_.PSIsContainer) { -not (Get-ChildItem -LiteralPath $_.FullName -Force | Select-Object -First 1) } else { $_.Length -eq 0 })");
        } else if (args[i] == "-newer" && hasNext) {
            conditions.push_back("$_.LastWriteTime -gt (Get-Item -LiteralPath " + psQuote(args[++i]) + ").LastWriteTime");
        } else if ((args[i] == "-regex" || args[i] == "-iregex") && hasNext) {
            // the whole path as find prints it must match (find's regex is anchored)
            regexTests.push_back({args[i] == "-iregex", args[++i]});
        } else if ((args[i] == "-mindepth" || args[i] == "-user" || args[i] == "-group" || args[i] == "-perm" ||
                    args[i] == "-links" || args[i] == "-atime" || args[i] == "-amin" || args[i] == "-ctime" ||
                    args[i] == "-cmin" || args[i] == "-inum" || args[i] == "-uid" || args[i] == "-gid") && hasNext) {
            ++i;  // no counterpart, the value must not be taken as a path
        } else if ((args[i] == "-mtime" || args[i] == "-mmin") && hasNext) {
            // +N older than N, -N newer than N, N exactly N (days or minutes)
            std::string spec = args[++i];
            char sign = (!spec.empty() && (spec[0] == '+' || spec[0] == '-')) ? spec[0] : ' ';
            int n = std::abs(std::atoi(spec.c_str()));
            std::string unit = args[i - 1] == "-mmin" ? "AddMinutes" : "AddDays";
            std::string limit = "(Get-Date)." + unit + "(-" + std::to_string(n) + ")";
            if (sign == '+') conditions.push_back("$_.LastWriteTime -lt " + limit);
            else if (sign == '-') conditions.push_back("$_.LastWriteTime -gt " + limit);
            else conditions.push_back("$_.LastWriteTime -ge (Get-Date)." + unit + "(-" + std::to_string(n + 1) +
                                      ") -and $_.LastWriteTime -lt " + limit);
        } else if (args[i] == "-size" && hasNext) {
            // +N bigger, -N smaller, N exactly; suffix c bytes, k KB, M MB, G GB (default 512-byte blocks)
            std::string spec = args[++i];
            char sign = (!spec.empty() && (spec[0] == '+' || spec[0] == '-')) ? spec[0] : ' ';
            std::string digits = spec.substr(sign == ' ' ? 0 : 1);
            char unit = digits.empty() ? 'b' : digits.back();
            std::string num = std::isdigit(static_cast<unsigned char>(unit)) ? digits : digits.substr(0, digits.size() - 1);
            if (std::isdigit(static_cast<unsigned char>(unit))) unit = 'b';
            std::string size = unit == 'c' ? num : unit == 'k' ? num + "KB" : unit == 'M' ? num + "MB"
                             : unit == 'G' ? num + "GB" : std::to_string(std::atoll(num.c_str()) * 512);
            conditions.push_back(std::string("$_.Length ") + (sign == '+' ? "-gt " : sign == '-' ? "-lt " : "-eq ") + size);
            if (type.empty()) type = "f";
        } else if (!args[i].empty() && args[i][0] != '-') {
            path = args[i];
        }
        negate = false;
    }
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    // The path as find prints it: the start path plus the part below it, with forward slashes.
    // A wildcard start (find rebui*) is expanded like the shell would: several roots, printed relative to the folder.
    const bool glob = path.find_first_of("*?[") != std::string::npos;
    const std::string rel = glob ? std::string("($_.FullName.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/')")
                                 : "(" + psQuote(path) + " + ($_.FullName.Substring((Convert-Path " + psQuote(path) +
                                   ").Length) -replace '\\\\','/'))";
    // A wildcard that matches nothing is silent in PowerShell (and the current folder would be listed), so throw ourselves.
    const std::string resolved = glob ? "$(if ($__m = @(Resolve-Path -Path " + psQuote(path) + " -ErrorAction SilentlyContinue)) { $__m.ProviderPath } else { throw \"Cannot find path '\" + " +
                                        psQuote(path) + " + \"' because it does not exist.\" })"
                                      : "(Convert-Path -LiteralPath " + psQuote(path) + " -ErrorAction Stop)";
    for (const auto& pt : pathTests) conditions.push_back(rel + (pt.first ? " -notlike " : " -like ") + psQuote(pt.second));
    for (const auto& rt : regexTests)
        conditions.push_back(rel + (rt.first ? " -match " : " -cmatch ") + psQuote("^(?:" + rt.second + ")$"));
    std::string filter = "*";
    if (names.size() == 1 && !orNames) filter = names[0];
    else if (!names.empty()) {
        std::string c = "(";
        for (size_t i = 0; i < names.size(); ++i) c += (i ? " -or " : "") + std::string("$_.Name -like ") + psQuote(names[i]);
        conditions.push_back(c + ")");
    }
    std::ostringstream oss;
    // Convert-Path stops with "Cannot find path" for a missing start folder (Get-ChildItem -Recurse stays silent).
    if (depthZero) {
        // -maxdepth 0: only the start path itself; Get-Item has no -Filter/-File, so those become tests.
        oss << "Get-Item -Force -LiteralPath " << resolved;
        if (filter != "*") conditions.push_back("$_.Name -like " + psQuote(filter));
        if (type == "f") conditions.push_back("-not $_.PSIsContainer");
        if (type == "d") conditions.push_back("$_.PSIsContainer");
    } else {
        oss << "Get-ChildItem -Path " << resolved;
        if (maxDepth != 1) oss << " -Recurse";
        if (maxDepth > 1) oss << " -Depth " << (maxDepth - 1);
        oss << " -Force -Filter " << psQuote(filter);
        if (type == "f") oss << " -File";
        if (type == "d") oss << " -Directory";
    }
    if (!conditions.empty()) {
        oss << " | Where-Object { ";
        for (size_t i = 0; i < conditions.size(); ++i) oss << (i ? " -and " : "") << conditions[i];
        oss << " }";
    }
    if (!exec.empty()) {
        // {} becomes the file's path as find prints it.
        std::vector<std::string> rest;
        for (size_t i = 1; i < exec.size(); ++i) {
            std::string a = exec[i];
            for (size_t p; (p = a.find("{}")) != std::string::npos;) a.replace(p, 2, "PSHOLDER__");
            rest.push_back(a);
        }
        std::string body = translateSimpleCommand(exec[0], rest, Direction::BashToPowerShell);
        for (const char* q : {"\"PSHOLDER__\"", "'PSHOLDER__'", "PSHOLDER__"})
            for (size_t p; (p = body.find(q)) != std::string::npos;) body.replace(p, std::string(q).size(), "$__f");
        oss << " | ForEach-Object { $__f = " << rel << "; " << body << " }";
    } else if (doDelete) {
        oss << " | Remove-Item -Recurse -Force";
    } else {
        oss << " | ForEach-Object { " << rel << " }";
    }
    return oss.str();
}

std::string tr_ps(const std::vector<std::string>&) { return "Get-Process"; }

std::string tr_kill(const std::vector<std::string>& args) {
    std::ostringstream oss;
    oss << "Stop-Process";
    for (const auto& a : args) {
        if (a.rfind("-9", 0) == 0 || a == "-KILL" || a == "-SIGKILL") {
            oss << " -Force";
        } else if (a[0] != '-') {
            oss << " -Id " << psQuote(a);
        }
    }
    return oss.str();
}

std::string tr_pwd(const std::vector<std::string>&) { return "Get-Location"; }

// true / false only matter for their success flag ($?), which && and || read.
std::string tr_true(const std::vector<std::string>&) { return "& { }"; }
std::string tr_false(const std::vector<std::string>&) { return "Write-Error 'false' -ErrorAction SilentlyContinue"; }

std::string tr_echo(const std::vector<std::string>& args) {
    // Bash's echo joins all its args with single spaces into one line of
    // output. Passing them to Write-Output as separate arguments instead
    // (the old behavior) emits each as its own pipeline object, so multi-arg
    // echo printed on multiple lines instead of one -- joining into a single
    // quoted string first (still evaluated: $(...) / $env:VAR work fine
    // inside a PowerShell double-quoted string) reproduces bash's behavior.
    bool noNewline = !args.empty() && args[0] == "-n";
    size_t start = noNewline ? 1 : 0;
    std::ostringstream joined;
    for (size_t i = start; i < args.size(); ++i) {
        if (i > start) joined << ' ';
        joined << args[i];
    }
    if (noNewline) return "Write-Host -NoNewline " + psQuote(joined.str());
    return "Write-Output " + psQuote(joined.str());
}

std::string tr_head(const std::vector<std::string>& args) {
    int n = 10;
    std::vector<std::string> operands;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-n" && i + 1 < args.size()) { n = std::atoi(args[i + 1].c_str()); ++i; }
        else if (args[i].rfind("-", 0) == 0 && args[i].size() > 1 && isdigit(args[i][1]))
            n = std::atoi(args[i].c_str() + 1);
        else if (args[i].rfind("-", 0) != 0 || args[i] == "-")
            operands.push_back(args[i]);
    }
    std::ostringstream oss;
    if (operands.empty()) {
        oss << "Select-Object -First " << n;
    } else {
        oss << "Get-Content";
        for (const auto& op : operands) oss << ' ' << psQuote(op);
        oss << " -TotalCount " << n;
    }
    return oss.str();
}

std::string tr_tail(const std::vector<std::string>& args) {
    int n = 10;
    bool follow = false, fromLine = false;  // -n +N = everything from line N on
    std::vector<std::string> operands;
    auto count = [&](const std::string& v) {
        fromLine = !v.empty() && v[0] == '+';
        n = std::atoi(v.c_str() + (fromLine ? 1 : 0));
    };
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-n" && i + 1 < args.size()) { count(args[i + 1]); ++i; }
        else if (args[i].rfind("-n", 0) == 0 && args[i].size() > 2) count(args[i].substr(2));
        else if (args[i] == "-f" || args[i] == "--follow") follow = true;
        else if (args[i].rfind("-", 0) == 0 && args[i].size() > 1 && isdigit(args[i][1]))
            n = std::atoi(args[i].c_str() + 1);
        else if (args[i].rfind("-", 0) != 0 || args[i] == "-")
            operands.push_back(args[i]);
    }
    std::ostringstream oss;
    if (fromLine) {
        if (!operands.empty()) oss << "Get-Content " << joinQuotedPSArray(operands) << " | ";
        oss << "Select-Object -Skip " << (n > 0 ? n - 1 : 0);
    } else if (operands.empty()) {
        oss << "Select-Object -Last " << n;
    } else {
        oss << "Get-Content";
        for (const auto& op : operands) oss << ' ' << psQuote(op);
        oss << " -Tail " << n;
        if (follow) oss << " -Wait";
    }
    return oss.str();
}

std::string tr_wc(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool lines = hasFlag(pa, "-l", "--lines");
    bool words = hasFlag(pa, "-w", "--words");
    bool chars = hasFlag(pa, "-c", "--bytes") || hasFlag(pa, "-m", "--chars");
    std::ostringstream oss;
    if (!pa.operands.empty()) {
        oss << "Get-Content";
        for (const auto& op : pa.operands) oss << ' ' << psQuote(op);
        oss << " | ";
    }
    // Real wc prints a plain number (or "lines words chars" with no flags),
    // not a Measure-Object dump -- the raw object is useless both for direct
    // display and when captured via $(...) command substitution.
    // With exactly one file, wc also prints the file name after the numbers.
    if (pa.operands.size() > 1) {
        // Several files / globs: one line per file plus "total", padded the
        // way GNU wc does (width = digits of the total byte size).
        std::string sel;
        if (lines || words || chars) sel = std::string(lines ? "$v[0]," : "") + (words ? "$v[1]," : "") + (chars ? "$v[2]," : "");
        else sel = "$v[0],$v[1],$v[2],";
        sel.pop_back();
        std::string rel = "$i.FullName.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/'";
        std::ostringstream m;
        m << "& { $f = @(Get-ChildItem -File -Path " << joinQuotedPSArray(pa.operands) << "); "
          << "$w = ([string]($f | Measure-Object Length -Sum).Sum).Length; $t = @(0,0,0); "
          << "foreach ($i in $f) { $s = [string](Get-Content -LiteralPath $i.FullName -Raw); "
          << "$v = @(@(Get-Content -LiteralPath $i.FullName).Count, [regex]::Matches($s, '\\S+').Count, $i.Length); "
          << "for ($k = 0; $k -lt 3; $k++) { $t[$k] += $v[$k] }; "
          << "((" << sel << ") | ForEach-Object { \"$_\".PadLeft($w) }) -join ' ' | ForEach-Object { \"$_ $(" << rel << ")\" } }; "
          << "$v = $t; ((" << sel << ") | ForEach-Object { \"$_\".PadLeft($w) }) -join ' ' | ForEach-Object { \"$_ total\" } }";
        return m.str();
    }
    if (pa.operands.size() == 1 && hasFlag(pa, "-c", "--bytes") && !lines && !words) {
        // -c counts bytes, so ask the file system instead of counting decoded characters.
        return "\"{0} {1}\" -f (Get-Item " + psQuote(pa.operands[0]) + ").Length, " + psQuote(pa.operands[0]);
    }
    if (pa.operands.size() == 1) {
        std::string what = lines ? "-Line" : words ? "-Word" : chars ? "-Character" : "-Line -Word -Character";
        std::string props = lines ? "$_.Lines" : words ? "$_.Words" : chars ? "$_.Characters" : "$_.Lines, $_.Words, $_.Characters";
        std::string fmt = lines || words || chars ? "{0} {1}" : "{0} {1} {2} {3}";
        std::ostringstream one;
        one << "Get-Content " << psQuote(pa.operands[0]) << " | Measure-Object " << what << " | ForEach-Object { \"" << fmt
            << "\" -f " << props << ", " << psQuote(pa.operands[0]) << " }";
        return one.str();
    }
    if (lines) { oss << "Measure-Object -Line | Select-Object -ExpandProperty Lines"; return oss.str(); }
    if (words) { oss << "Measure-Object -Word | Select-Object -ExpandProperty Words"; return oss.str(); }
    if (chars) { oss << "Measure-Object -Character | Select-Object -ExpandProperty Characters"; return oss.str(); }
    oss << "Measure-Object -Line -Word -Character | ForEach-Object { \"{0} {1} {2}\" -f $_.Lines, $_.Words, $_.Characters }";
    return oss.str();
}

std::string tr_clear(const std::vector<std::string>&) { return "Clear-Host"; }

std::string tr_which(const std::vector<std::string>& args) {
    return "Get-Command " + joinQuotedPS(args) + " | Select-Object -ExpandProperty Source";
}

std::string tr_export(const std::vector<std::string>& args) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        auto eq = args[i].find('=');
        if (eq == std::string::npos) continue;
        std::string key = args[i].substr(0, eq);
        std::string val = args[i].substr(eq + 1);
        std::string escapedVal;
        for (char c : val) {
            if (c == '"') escapedVal += '"';
            escapedVal += c;
        }
        if (i > 0) oss << "; ";
        oss << "$env:" << key << " = \"" << escapedVal << "\"";
    }
    return oss.str();
}

std::string tr_env(const std::vector<std::string>&) { return "Get-ChildItem Env:"; }

std::string tr_unset(const std::vector<std::string>& args) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) oss << "; ";
        oss << "Remove-Item Env:" << args[i] << " -ErrorAction SilentlyContinue";
    }
    return oss.str();
}

std::string tr_source(const std::vector<std::string>& args) {
    if (args.empty()) return "";
    return ". " + psQuote(args[0]);
}

std::string tr_du(const std::vector<std::string>& args) {
    std::vector<std::string> rest;
    for (size_t i = 0; i < args.size(); ++i) {
        if ((args[i] == "-d" || args[i] == "--max-depth") && i + 1 < args.size()) ++i;
        else rest.push_back(args[i]);
    }
    auto pa = splitFlags(rest);
    std::string path = pa.operands.empty() ? "." : pa.operands.back();
    if (hasFlag(pa, "-h", "--human-readable"))  // one number in MB instead of a raw byte sum
        return "\"{0:N1} MB\" -f ((Get-ChildItem " + psQuote(path) +
               " -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1MB)";
    return "Get-ChildItem " + psQuote(path) + " -Recurse | Measure-Object -Property Length -Sum";
}

std::string tr_df(const std::vector<std::string>&) { return "Get-PSDrive -PSProvider FileSystem"; }
std::string tr_whoami(const std::vector<std::string>&) { return "whoami"; }
std::string tr_hostname(const std::vector<std::string>&) { return "$env:COMPUTERNAME"; }
std::string tr_date(const std::vector<std::string>&) { return "Get-Date"; }
std::string tr_sleep(const std::vector<std::string>& args) { return "Start-Sleep -Seconds " + joinQuotedPS(args); }
std::string tr_clear_alias(const std::vector<std::string>&) { return "Clear-Host"; }
std::string tr_chmod(const std::vector<std::string>&) { return "# chmod has no direct Windows equivalent; skipped"; }
std::string tr_history(const std::vector<std::string>&) { return "Get-History"; }

std::string tr_alias(const std::vector<std::string>& args) {
    if (args.empty()) return "Get-Alias";
    std::ostringstream oss;
    for (const auto& a : args) {
        auto eq = a.find('=');
        if (eq != std::string::npos) {
            oss << "Set-Alias " << psQuote(a.substr(0, eq)) << ' ' << psQuote(a.substr(eq + 1));
        }
    }
    return oss.str();
}

std::string tr_cd(const std::vector<std::string>& args) {
    if (args.empty()) return "Set-Location $HOME";
    return "Set-Location " + joinQuotedPS(args);
}

// Best-effort: recognizes bundled short flags with or without a leading '-'
// (both "tar -xzf a.tgz" and the traditional "tar xzf a.tgz" are common).
// gzip/bzip2 compression (-z/-j/-J) has no Compress-Archive equivalent (zip
// only), so that flag is accepted but silently dropped rather than causing
// a translation failure.
std::string tr_tar(const std::vector<std::string>& args) {
    bool extract = false, create = false;
    std::string archive;
    std::vector<std::string> files;
    for (size_t i = 0; i < args.size(); ++i) {
        std::string flags = !args[i].empty() && args[i][0] == '-' ? args[i].substr(1) : args[i];
        bool isFlagBundle = !flags.empty() && flags.find_first_not_of("xctvzjJf") == std::string::npos;
        if (isFlagBundle) {
            for (char c : flags) {
                if (c == 'x') extract = true;
                else if (c == 'c') create = true;
                else if (c == 'f' && i + 1 < args.size()) archive = args[++i];
            }
        } else {
            files.push_back(args[i]);
        }
    }
    std::string ext = archive.size() >= 4 ? archive.substr(archive.size() - 4) : "";
    for (auto& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    // Only a .zip maps onto the zip cmdlets; everything else goes to tar.exe,
    // which ships with Windows 10+ (handles -czf, -xzf, -tzf, -C ...).
    if (ext == ".zip" && files.size() >= 1 && files[0] != "-C") {
        if (extract) return "Expand-Archive -Path " + psQuote(archive) + " -DestinationPath .";
        if (create) {
            std::ostringstream filesList;
            for (size_t i = 0; i < files.size(); ++i) {
                if (i > 0) filesList << ',';
                filesList << psQuote(files[i]);
            }
            return "Compress-Archive -Path " + filesList.str() + " -DestinationPath " + psQuote(archive);
        }
    }
    return "tar.exe " + joinQuotedPS(args);
}

std::string tr_curl(const std::vector<std::string>& args) {
    std::string url, outFile;
    for (size_t i = 0; i < args.size(); ++i) {
        if ((args[i] == "-o" || args[i] == "--output") && i + 1 < args.size()) outFile = args[++i];
        else if (!args[i].empty() && args[i][0] != '-') url = args[i];
    }
    if (url.empty()) return "curl.exe " + joinQuotedPSArray(args);  // curl --version, --help ...
    std::ostringstream oss;
    oss << "Invoke-WebRequest -UseBasicParsing -Uri " << psQuote(url);
    if (!outFile.empty()) oss << " -OutFile " << psQuote(outFile);
    return oss.str();
}

std::string tr_wget(const std::vector<std::string>& args) {
    std::string url, outFile;
    for (size_t i = 0; i < args.size(); ++i) {
        if ((args[i] == "-O" || args[i] == "--output-document") && i + 1 < args.size()) outFile = args[++i];
        else if (!args[i].empty() && args[i][0] != '-') url = args[i];
    }
    if (outFile.empty() && !url.empty()) {
        auto pos = url.find_last_of('/');
        outFile = pos == std::string::npos ? url : url.substr(pos + 1);
    }
    return "Invoke-WebRequest -UseBasicParsing -Uri " + psQuote(url) + " -OutFile " + psQuote(outFile);
}

std::string tr_top(const std::vector<std::string>&) { return "Get-Process | Sort-Object CPU -Descending"; }

std::string tr_paste(const std::vector<std::string>& args) {
    std::string delim = "\t";
    bool serial = false;
    std::vector<std::string> files;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-d" && i + 1 < args.size()) delim = args[++i];
        else if (a.rfind("-d", 0) == 0 && a.size() > 2) delim = a.substr(2);
        else if (a == "-s") serial = true;
        else if (a.size() > 1 && a[0] == '-' && a != "-" && a.find_first_not_of("-sd") == std::string::npos) {
            // bundle like -sd+ : the delimiter is glued on
            if (a.find('s') != std::string::npos) serial = true;
            size_t d = a.find('d');
            if (d != std::string::npos && d + 1 < a.size()) delim = a.substr(d + 1);
        } else if (a.rfind("-sd", 0) == 0 && a.size() > 3) { serial = true; delim = a.substr(3); }
        else files.push_back(a);
    }
    bool stdinOnly = files.empty() || (files.size() == 1 && files[0] == "-");
    if (serial) {
        if (stdinOnly) return "& { @($input) -join " + psQuote(delim) + " }";
        return "(Get-Content " + joinQuotedPSArray(files) + ") -join " + psQuote(delim);
    }
    if (files.size() == 2)
        return "& { $a = @(Get-Content " + psQuote(files[0]) + "); $b = @(Get-Content " + psQuote(files[1]) +
               "); 0..([Math]::Max($a.Count, $b.Count) - 1) | ForEach-Object { $a[$_] + " + psQuote(delim) + " + $b[$_] } }";
    return "paste " + joinQuotedPS(args);
}

std::string tr_sort(const std::vector<std::string>& args) {
    bool reverse = false, unique = false, numeric = false;
    std::string sep, key;
    std::vector<std::string> files;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-t" && i + 1 < args.size()) sep = args[++i];
        else if (a.rfind("-t", 0) == 0 && a.size() > 2) sep = a.substr(2);
        else if (a == "-k" && i + 1 < args.size()) key = args[++i];
        else if (a.rfind("-k", 0) == 0 && a.size() > 2) key = a.substr(2);
        else if (a == "--reverse") reverse = true;
        else if (a == "--unique") unique = true;
        else if (a == "--numeric-sort") numeric = true;
        else if (a.size() > 1 && a[0] == '-' && a[1] != '-') {
            for (size_t k = 1; k < a.size(); ++k) {
                if (a[k] == 'r') reverse = true;
                else if (a[k] == 'u') unique = true;
                else if (a[k] == 'n') numeric = true;
            }
        } else if (a != "-" && a != "--") files.push_back(a);
    }
    std::ostringstream oss;
    if (!files.empty()) oss << "Get-Content " << joinQuotedPS(files) << " | ";
    oss << "Sort-Object";
    if (!key.empty()) {
        // -k N[,M][nr]: sort by field N (blank- or -t separated)
        int field = std::atoi(key.c_str());
        if (field < 1) field = 1;
        if (key.find('n') != std::string::npos) numeric = true;
        if (key.find('r') != std::string::npos) reverse = true;
        std::string split = sep.empty() ? "$_.Trim() -split '\\s+'" : "$_ -split " + splitDelim(sep);
        // "-k N" sorts from field N to the end of the line; "-k N,M" only by that field.
        std::string f = key.find(',') != std::string::npos
                            ? "(" + split + ")[" + std::to_string(field - 1) + "]"
                            : "((" + split + ") | Select-Object -Skip " + std::to_string(field - 1) + ") -join ' '";
        if (numeric) oss << " { [double]([regex]::Match(" << f << ", '^\\s*-?[\\d.]+').Value) }, { \"$_\" }";
        else oss << " { " << f << " }, { \"$_\" }";
    } else if (numeric) {
        oss << " { [double]([regex]::Match(\"$_\", '^\\s*-?[\\d.]+').Value) }, { \"$_\" }";
    }
    if (reverse) oss << " -Descending";
    if (unique) oss << " -Unique";
    return oss.str();
}

std::string tr_uniq(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::string head = pa.operands.empty() ? "" : "Get-Content " + psQuote(pa.operands[0]) + " | ";
    if (hasFlag(pa, "-c", "--count"))
        return head + "Group-Object -CaseSensitive | ForEach-Object { '{0,7} {1}' -f $_.Count, $_.Name }";
    return head + "Get-Unique";
}

std::string tr_diff(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.size() < 2) return "Compare-Object " + joinQuotedPS(args);
    return "Compare-Object (Get-Content " + psQuote(pa.operands[0]) + ") (Get-Content " + psQuote(pa.operands[1]) +
           ")";
}

std::string tr_ln(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool symbolic = hasFlag(pa, "-s", "--symbolic");
    std::string itemType = symbolic ? "SymbolicLink" : "HardLink";
    if (pa.operands.size() < 2) return "New-Item -ItemType " + itemType + " " + joinQuotedPS(args);
    // Bash: ln [-s] TARGET LINK_NAME
    return "New-Item -ItemType " + itemType + " -Path " + psQuote(pa.operands[1]) + " -Target " +
           psQuote(pa.operands[0]);
}

std::string tr_tee(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool append = hasFlag(pa, "-a", "--append");
    std::ostringstream oss;
    oss << "Tee-Object";
    if (!pa.operands.empty()) oss << " -FilePath " << psQuote(pa.operands[0]);
    if (append) oss << " -Append";
    return oss.str();
}

std::string tr_basename(const std::vector<std::string>& args) {
    if (args.empty()) return "Split-Path -Leaf";
    return "Split-Path -Leaf " + psQuote(args[0]);
}

std::string tr_dirname(const std::vector<std::string>& args) {
    if (args.empty()) return "Split-Path -Parent";
    return "Split-Path -Parent " + psQuote(args[0]);
}

std::string tr_id(const std::vector<std::string>&) { return "whoami /all"; }
std::string tr_uptime(const std::vector<std::string>&) { return "(Get-CimInstance Win32_OperatingSystem).LastBootUpTime"; }
std::string tr_uname(const std::vector<std::string>&) { return "$PSVersionTable.OS"; }
std::string tr_nproc(const std::vector<std::string>&) {
    return "(Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors";
}
std::string tr_type(const std::vector<std::string>& args) { return "Get-Command " + joinQuotedPS(args); }
std::string tr_man(const std::vector<std::string>& args) { return "Get-Help " + joinQuotedPS(args); }

std::string tr_killall(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool force = hasFlag(pa, "-9") || hasFlag(pa, "-KILL");
    std::ostringstream oss;
    oss << "Stop-Process -Name";
    for (const auto& op : pa.operands) oss << ' ' << psQuote(op);
    if (force) oss << " -Force";
    return oss.str();
}

std::string tr_read(const std::vector<std::string>& args) {
    if (args.empty()) return "$REPLY = Read-Host";
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) oss << "; ";
        oss << "$" << args[i] << " = Read-Host";
    }
    return oss.str();
}

// ---------------------------------------------------------------------------
// Text-processing tools (cut, tr, sed, awk, xargs, printf, seq)
// ---------------------------------------------------------------------------

// Splits a comma-separated list of 1-based field/char specs into 0-based
// PowerShell index expressions, expanding ranges like "2-4" -> 1,2,3.
std::vector<int> parseFieldList(const std::string& spec) {
    std::vector<int> indices;
    std::stringstream ss(spec);
    std::string part;
    while (std::getline(ss, part, ',')) {
        auto dash = part.find('-');
        if (dash != std::string::npos) {
            int lo = std::atoi(part.substr(0, dash).c_str());
            int hi = std::atoi(part.substr(dash + 1).c_str());
            for (int v = lo; v <= hi; ++v) indices.push_back(v - 1);
        } else if (!part.empty()) {
            indices.push_back(std::atoi(part.c_str()) - 1);
        }
    }
    return indices;
}

std::string tr_cut(const std::vector<std::string>& args) {
    std::string delim = "\t";
    std::string fieldSpec, charSpec;
    std::vector<std::string> files;
    for (size_t i = 0; i < args.size(); ++i) {
        if ((args[i] == "-d" || args[i] == "--delimiter") && i + 1 < args.size()) delim = args[++i];
        else if (args[i].rfind("-d", 0) == 0 && args[i].size() > 2) delim = args[i].substr(2);
        else if ((args[i] == "-f" || args[i] == "--fields") && i + 1 < args.size()) fieldSpec = args[++i];
        else if (args[i].rfind("-f", 0) == 0 && args[i].size() > 2 && isdigit((unsigned char)args[i][2])) fieldSpec = args[i].substr(2);
        else if ((args[i] == "-c" || args[i] == "--characters") && i + 1 < args.size()) charSpec = args[++i];
        else if (args[i].rfind("-c", 0) == 0 && args[i].size() > 2 && isdigit((unsigned char)args[i][2])) charSpec = args[i].substr(2);
        else if (args[i][0] != '-') files.push_back(args[i]);
    }

    std::string prefix = files.empty() ? "" : ("Get-Content " + joinQuotedPSArray(files) + " | ");

    std::ostringstream oss;
    if (!charSpec.empty()) {
        auto idx = parseFieldList(charSpec);
        std::ostringstream chars;
        for (size_t i = 0; i < idx.size(); ++i) { if (i) chars << ','; chars << idx[i]; }
        oss << prefix << "ForEach-Object { $c=$_.ToCharArray(); (($" << chars.str()
            << "|ForEach-Object{$c[$_]}) -join '') }";
        return oss.str();
    }

    std::string spec = fieldSpec.empty() ? "1" : fieldSpec;
    // An open range ("2-", "-3") needs the field count, so it takes the longer form.
    bool open = spec.find('-') != std::string::npos &&
                (spec.back() == '-' || spec.find(",-") != std::string::npos || spec[0] == '-');
    if (open) {
        std::ostringstream items;
        std::stringstream ss(spec);
        std::string part;
        bool first = true;
        while (std::getline(ss, part, ',')) {
            if (part.empty()) continue;
            if (!first) items << ',';
            first = false;
            size_t dash = part.find('-');
            if (dash == std::string::npos) items << std::atoi(part.c_str()) - 1;
            else if (dash == 0) items << "0.." << std::atoi(part.c_str() + 1) - 1;
            else if (dash + 1 == part.size()) items << std::atoi(part.c_str()) - 1 << "..($p.Count-1)";
            else items << std::atoi(part.c_str()) - 1 << ".." << std::atoi(part.c_str() + dash + 1) - 1;
        }
        oss << prefix << "ForEach-Object { $p = $_ -split " << splitDelim(delim) << "; $p[" << items.str()
            << "] -join " << psQuote(delim) << " }";
        return oss.str();
    }
    auto idx = parseFieldList(spec);
    std::ostringstream idxList;
    for (size_t i = 0; i < idx.size(); ++i) { if (i) idxList << ','; idxList << idx[i]; }
    oss << prefix << "ForEach-Object { ($_ -split " << splitDelim(delim) << ")[" << idxList.str()
        << "] -join " << psQuote(delim) << " }";
    return oss.str();
}

std::string tr_tr(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool del = hasFlag(pa, "-d", "--delete");
    if (del && !pa.operands.empty()) {
        std::string set = pa.operands[0];
        return "ForEach-Object { $_ -replace \"[" + set + "]\", '' }";
    }
    if (pa.operands.size() >= 2) {
        // \n \t \r in the sets stand for the control characters.
        auto unescape = [](const std::string& s) {
            std::string r;
            for (size_t i = 0; i < s.size(); ++i) {
                if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == 'n' || s[i + 1] == 't' || s[i + 1] == 'r')) {
                    r += s[i + 1] == 'n' ? '\n' : s[i + 1] == 't' ? '\t' : '\r';
                    ++i;
                } else r += s[i];
            }
            return r;
        };
        auto psChar = [](char c) {
            if (c == '\n') return std::string("\"`n\"");
            if (c == '\t') return std::string("\"`t\"");
            if (c == '\r') return std::string("\"`r\"");
            return c == '\'' ? std::string("''''") : std::string("'") + c + "'";
        };
        const std::string from = unescape(pa.operands[0]);
        const std::string to = unescape(pa.operands[1]);
        if (from == "a-z" && to == "A-Z") return "ForEach-Object { $_.ToUpper() }";
        if (from == "A-Z" && to == "a-z") return "ForEach-Object { $_.ToLower() }";
        // General case: char-by-char replacement chain (equal-length sets).
        std::ostringstream oss;
        oss << "ForEach-Object { $s = $_; ";
        size_t n = std::min(from.size(), to.size());
        for (size_t i = 0; i < n; ++i) {
            oss << "$s = $s -replace [regex]::Escape(" << psChar(from[i]) << "), " << psChar(to[i]) << "; ";
        }
        oss << "$s }";
        return oss.str();
    }
    return "ForEach-Object { $_ }";
}

std::string tr_sed(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool inPlace = hasFlag(pa, "-i", "--in-place");
    if (pa.operands.empty()) return "ForEach-Object { $_ }";

    std::string script = pa.operands[0];
    std::vector<std::string> files(pa.operands.begin() + 1, pa.operands.end());
    std::string prefix = files.empty() ? "" : ("Get-Content " + joinQuotedPSArray(files) + " | ");

    // Line selection: Np  N,Mp  $p  /re/p  (with -n)  and  Nd  N,Md  $d  (delete lines)
    {
        bool quiet = hasFlag(pa, "-n", "--quiet");
        char cmd = script.empty() ? ' ' : script.back();
        std::string addr = script.empty() ? "" : script.substr(0, script.size() - 1);
        bool numeric = !addr.empty() && addr.find_first_not_of("0123456789,$") == std::string::npos;
        if (numeric && ((cmd == 'p' && quiet) || cmd == 'd')) {
            size_t comma = addr.find(',');
            std::string a = addr.substr(0, comma);
            std::string b = comma == std::string::npos ? "" : addr.substr(comma + 1);
            int lo = std::atoi(a.c_str());
            int hi = comma == std::string::npos ? lo : (b == "$" ? -1 : std::atoi(b.c_str()));
            std::ostringstream oss;
            oss << prefix;
            if (a == "$") {
                if (cmd == 'p') oss << "Select-Object -Last 1";
                else oss << "& { $l = @($input); $l[0..($l.Count-2)] }";
            } else if (cmd == 'p') {
                if (hi < 0) oss << "Select-Object -Skip " << lo - 1;
                else if (lo <= 1) oss << "Select-Object -First " << hi;
                else oss << "Select-Object -Skip " << lo - 1 << " | Select-Object -First " << hi - lo + 1;
            } else {
                oss << "ForEach-Object -Begin { $n = 0 } -Process { $n++; if (-not ($n -ge " << lo
                    << (hi < 0 ? "" : " -and $n -le " + std::to_string(hi)) << ")) { $_ } }";
            }
            if (inPlace && !files.empty() && cmd == 'd') oss << " | Set-Content " << joinQuotedPSArray(files);
            return oss.str();
        }
        if (quiet && cmd == 'p' && script.size() > 3 && script.front() == '/') {
            size_t close = script.rfind('/');
            if (close > 0 && close == script.size() - 2)
                return prefix + "Where-Object { $_ -match " + psQuote(script.substr(1, close - 1)) + " }";
        }
    }

    // s/pattern/replacement/flags
    if (script.size() > 1 && script[0] == 's') {
        char sep = script[1];
        size_t p1 = script.find(sep, 2);
        size_t p2 = (p1 == std::string::npos) ? std::string::npos : script.find(sep, p1 + 1);
        if (p1 != std::string::npos && p2 != std::string::npos) {
            std::string pattern = script.substr(2, p1 - 2);
            std::string repl = script.substr(p1 + 1, p2 - p1 - 1);
            std::string flags = script.substr(p2 + 1);
            bool ci = flags.find('i') != std::string::npos;
            std::ostringstream oss;
            oss << prefix << "ForEach-Object { $_ -replace " << (ci ? "'(?i)" + pattern + "'" : psQuote(pattern))
                << ", " << psQuote(repl) << " }";
            if (inPlace && !files.empty()) oss << " | Set-Content " << joinQuotedPSArray(files);
            return oss.str();
        }
    }
    // /pattern/d  -- delete matching lines
    if (script.size() > 2 && script.front() == '/' && script.back() == 'd') {
        std::string pattern = script.substr(1, script.size() - 3);
        std::ostringstream oss;
        oss << prefix << "Where-Object { $_ -notmatch " << psQuote(pattern) << " }";
        if (inPlace && !files.empty()) oss << " | Set-Content " << joinQuotedPSArray(files);
        return oss.str();
    }
    // Anything else is not understood: fail loudly instead of passing the text through unchanged.
    return "Write-Error " + psQuote("sed: script not supported by PolyShell: " + script);
}

std::string tr_awk(const std::vector<std::string>& args) {
    std::string fieldSep = "\\s+";
    bool fsDefault = true;
    std::string program;
    bool haveProgram = false;
    std::vector<std::string> files;
    std::vector<std::pair<std::string, std::string>> assigns;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        std::string fs;
        bool isF = false;
        if (a == "-F" && i + 1 < args.size()) { fs = args[++i]; isF = true; }
        else if (a.rfind("-F", 0) == 0 && a.size() > 2) { fs = a.substr(2); isF = true; }
        if (isF) {
            if (fs == " ") continue;
            fsDefault = false;
            if (fs == "t") fs = "\\t";
            {
                std::string re;
                if (fs.size() == 1 && std::string("|.*+?()[]{}^$\\").find(fs[0]) != std::string::npos) re = "\\" + fs;
                else re = fs;
                std::string q = "'";
                for (char c : re) { if (c == '\x27') q += "'"; q += c; }
                fieldSep = q + "'";
            }
            continue;
        }
        if (a == "-v" && i + 1 < args.size()) {
            const std::string& kv = args[++i];
            size_t eq = kv.find('=');
            if (eq == std::string::npos) return "Write-Error 'awk: bad -v assignment'";
            assigns.push_back({kv.substr(0, eq), kv.substr(eq + 1)});
            continue;
        }
        if (!haveProgram) { program = a; haveProgram = true; }
        else files.push_back(a);
    }
    if (!haveProgram) return "Write-Error 'awk: no program given'";
    try {
        std::string stage = awk::transpile(program, fieldSep, fsDefault, assigns, !files.empty());
        if (stage.rfind("& {", 0) == 0) return stage;
        return (files.empty() ? "" : "Get-Content " + joinQuotedPSArray(files) + " | ") + stage;
    } catch (const std::exception& e) {
        return "Write-Error " + psQuote(std::string("awk: program not supported by PolyShell: ") + e.what());
    }
}

// Builds a PowerShell expression for an xargs argument, replacing every
// occurrence of `placeholder` inside it with $_ (string concatenation),
// since xargs -I substitutes mid-argument, not just whole-token matches.
std::string substitutePlaceholder(const std::string& arg, const std::string& placeholder) {
    if (placeholder.empty()) return psQuote(arg);
    std::vector<std::string> pieces;
    size_t prev = 0, pos;
    bool any = false;
    while ((pos = arg.find(placeholder, prev)) != std::string::npos) {
        any = true;
        if (pos > prev) pieces.push_back(psQuote(arg.substr(prev, pos - prev)));
        pieces.push_back("$_");
        prev = pos + placeholder.size();
    }
    if (!any) return psQuote(arg);
    if (prev < arg.size()) pieces.push_back(psQuote(arg.substr(prev)));
    std::ostringstream oss;
    oss << '(';
    for (size_t i = 0; i < pieces.size(); ++i) { if (i) oss << " + "; oss << pieces[i]; }
    oss << ')';
    return oss.str();
}

std::string tr_xargs(const std::vector<std::string>& args) {
    if (args.empty()) return "ForEach-Object { & $_ }";
    std::vector<std::string> cmdArgs = args;
    std::string placeholder;
    // -n N / -P N / -L N / -0 / -r only tune batching; ForEach-Object already runs once per item.
    while (!cmdArgs.empty() && cmdArgs[0].size() >= 2 && cmdArgs[0][0] == '-' && cmdArgs[0].rfind("-I", 0) != 0) {
        std::string o = cmdArgs[0];
        cmdArgs.erase(cmdArgs.begin());
        if ((o == "-n" || o == "-P" || o == "-L") && !cmdArgs.empty()) cmdArgs.erase(cmdArgs.begin());
    }
    for (size_t i = 0; i < cmdArgs.size(); ++i) {
        if (cmdArgs[i] == "-I" && i + 1 < cmdArgs.size()) {
            placeholder = cmdArgs[i + 1];
            cmdArgs.erase(cmdArgs.begin() + i, cmdArgs.begin() + i + 2);
            break;
        }
        if (cmdArgs[i].rfind("-I", 0) == 0 && cmdArgs[i].size() > 2) {
            placeholder = cmdArgs[i].substr(2);
            cmdArgs.erase(cmdArgs.begin() + i);
            break;
        }
    }
    if (cmdArgs.empty()) return "ForEach-Object { & $_ }";

    std::ostringstream oss;
    oss << "ForEach-Object { & " << psQuote(cmdArgs[0]);
    for (size_t i = 1; i < cmdArgs.size(); ++i) {
        oss << ' ' << substitutePlaceholder(cmdArgs[i], placeholder);
    }
    if (placeholder.empty()) oss << " $_";
    oss << " }";
    return oss.str();
}

std::string tr_printf(const std::vector<std::string>& args) {
    if (args.empty()) return "Write-Host -NoNewline";
    std::string format = args[0];
    std::vector<std::string> vals(args.begin() + 1, args.end());

    std::string psFormat;
    size_t valIdx = 0;
    for (size_t i = 0; i < format.size(); ++i) {
        if (format[i] == '%' && i + 1 < format.size()) {
            char c = format[i + 1];
            if (c == 's' || c == 'd' || c == 'f') { psFormat += "{" + std::to_string(valIdx++) + "}"; ++i; continue; }
            if (c == '%') { psFormat += '%'; ++i; continue; }
        }
        if (format[i] == '\\' && i + 1 < format.size()) {
            if (format[i + 1] == 'n') { psFormat += "`n"; ++i; continue; }
            if (format[i + 1] == 't') { psFormat += "`t"; ++i; continue; }
        }
        psFormat += format[i];
    }
    // The pipeline appends its own newline, so a trailing newline in the format
    // would become an extra blank line in the redirected file.
    if (psFormat.size() >= 2 && psFormat.compare(psFormat.size() - 2, 2, "`n") == 0) psFormat.erase(psFormat.size() - 2);
    // Emitted as a bare expression (not Write-Host) so it enters the success
    // pipeline and can be redirected with '>' or piped, like real printf.
    std::ostringstream oss;
    // Like real printf, a format with fewer conversions than arguments is reused
    // for the rest: printf '%s\n' a b c prints three lines.
    if (valIdx >= 1 && vals.size() > valIdx) {
        if (psFormat == "{0}") {
            oss << "(" << joinQuotedPSArray(vals) << ")";
        } else {
            oss << "(";
            for (size_t i = 0; i < vals.size(); i += valIdx) {
                std::vector<std::string> chunk(vals.begin() + i, vals.begin() + std::min(vals.size(), i + valIdx));
                oss << (i ? ", " : "") << "(" << psQuote(psFormat) << " -f " << joinQuotedPSArray(chunk) << ")";
            }
            oss << ")";
        }
        return oss.str();
    }
    if (vals.empty()) {
        oss << "(" << psQuote(psFormat) << ")";
    } else {
        oss << "(" << psQuote(psFormat) << " -f " << joinQuotedPSArray(vals) << ")";
    }
    return oss.str();
}

// ---------------------------------------------------------------------------
// Job control (&, jobs, fg, bg, wait, nohup, disown)
// ---------------------------------------------------------------------------

std::string tr_jobs(const std::vector<std::string>&) { return "Get-Job"; }

std::string tr_fg(const std::vector<std::string>& args) {
    if (!args.empty() && !args[0].empty() && args[0][0] != '-') {
        return "Receive-Job -Id " + psQuote(args[0]) + " -Wait";
    }
    return "Get-Job | Select-Object -Last 1 | Receive-Job -Wait";
}

std::string tr_bg(const std::vector<std::string>& args) {
    if (!args.empty()) return "Get-Job -Id " + psQuote(args[0]);
    return "Get-Job | Where-Object { $_.State -eq 'Suspended' } | Resume-Job";
}

std::string tr_wait(const std::vector<std::string>& args) {
    if (args.empty()) return "Get-Job | Wait-Job";
    std::ostringstream oss;
    oss << "Wait-Job -Id " << joinQuotedPSArray(args);
    return oss.str();
}

std::string tr_nohup(const std::vector<std::string>& args) {
    if (args.empty()) return "Start-Job -ScriptBlock {} | Out-Null";
    std::ostringstream oss;
    oss << "Start-Job -ScriptBlock { & " << psQuote(args[0]);
    for (size_t i = 1; i < args.size(); ++i) oss << ' ' << psQuote(args[i]);
    oss << " } | Out-Null";
    return oss.str();
}

std::string tr_disown(const std::vector<std::string>& args) {
    // Closest analogue: stop tracking a job so it isn't waited on / receives
    // no further output collection. There's no true detach on Windows jobs.
    if (!args.empty()) return "Remove-Job -Id " + psQuote(args[0]) + " -Force";
    return "Get-Job | Remove-Job -Force";
}

// ---------------------------------------------------------------------------
// Permissions & timing
// ---------------------------------------------------------------------------

std::string tr_chown(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.size() < 2) return "Get-Acl";
    std::string owner = pa.operands[0];
    // OWNER[:GROUP] -- Windows ACLs don't model a separate primary group the
    // same way, so only the owner portion is applied.
    auto colon = owner.find(':');
    if (colon != std::string::npos) owner = owner.substr(0, colon);
    std::ostringstream oss;
    for (size_t i = 1; i < pa.operands.size(); ++i) {
        if (i > 1) oss << "; ";
        oss << "icacls " << psQuote(pa.operands[i]) << " /setowner " << psQuote(owner);
    }
    return oss.str();
}

std::string tr_umask(const std::vector<std::string>&) {
    return "Write-Warning 'umask has no Windows equivalent; NTFS uses ACLs, not a creation mask'";
}

std::string tr_time(const std::vector<std::string>& args) {
    if (args.empty()) return "Measure-Command {}";
    std::ostringstream oss;
    oss << "Measure-Command { & " << psQuote(args[0]);
    for (size_t i = 1; i < args.size(); ++i) oss << ' ' << psQuote(args[i]);
    oss << " }";
    return oss.str();
}

// ---------------------------------------------------------------------------
// Archives (zip/unzip native; gzip/gunzip via GZipStream, no cmdlet exists)
// ---------------------------------------------------------------------------

std::string tr_zip(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.size() < 2) return "Compress-Archive";
    std::string archive = pa.operands[0];
    std::vector<std::string> files(pa.operands.begin() + 1, pa.operands.end());
    return "Compress-Archive -Path " + joinQuotedPSArray(files) + " -DestinationPath " + psQuote(archive) + " -Force";
}

std::string tr_unzip(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Expand-Archive";
    std::string dest = ".";
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-d" && i + 1 < args.size()) dest = args[i + 1];
    }
    return "Expand-Archive -Path " + psQuote(pa.operands[0]) + " -DestinationPath " + psQuote(dest) + " -Force";
}

std::string tr_gzip(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool decompress = hasFlag(pa, "-d", "--decompress");
    bool keep = hasFlag(pa, "-k", "--keep");
    if (pa.operands.empty()) return "";
    std::string file = pa.operands[0];
    std::ostringstream oss;
    if (decompress) {
        std::string outFile = file.size() > 3 && file.substr(file.size() - 3) == ".gz"
            ? file.substr(0, file.size() - 3) : file + ".out";
        oss << "$in=[IO.File]::OpenRead(" << psQuote(file) << "); $out=[IO.File]::Create(" << psQuote(outFile)
            << "); $gz=New-Object IO.Compression.GZipStream($in,[IO.Compression.CompressionMode]::Decompress); "
            << "$gz.CopyTo($out); $gz.Close(); $out.Close(); $in.Close()";
    } else {
        std::string outFile = file + ".gz";
        oss << "$in=[IO.File]::OpenRead(" << psQuote(file) << "); $out=[IO.File]::Create(" << psQuote(outFile)
            << "); $gz=New-Object IO.Compression.GZipStream($out,[IO.Compression.CompressionMode]::Compress); "
            << "$in.CopyTo($gz); $gz.Close(); $out.Close(); $in.Close()";
    }
    if (!keep) oss << "; Remove-Item " << psQuote(file);
    return oss.str();
}

std::string tr_gunzip(const std::vector<std::string>& args) {
    std::vector<std::string> withFlag = {"-d"};
    withFlag.insert(withFlag.end(), args.begin(), args.end());
    return tr_gzip(withFlag);
}

std::string tr_netstat(const std::vector<std::string>&) { return "Get-NetTCPConnection"; }

// ---------------------------------------------------------------------------
// File tests, stat/readlink, and arithmetic (expr)
// ---------------------------------------------------------------------------

// Translates `test`/`[ ... ]` argument lists into a PowerShell boolean
// expression. Only the common unary file/string tests and binary
// string/integer comparisons are covered; unknown forms fall back to a
// literal (always-true) expression rather than erroring the pipeline.
std::string tr_test(const std::vector<std::string>& rawArgs) {
    std::vector<std::string> args = rawArgs;
    if (!args.empty() && args.back() == "]") args.pop_back();

    if (args.size() == 2) {
        const std::string& op = args[0];
        const std::string& val = args[1];
        if (op == "-e") return "(Test-Path " + psQuote(val) + ")";
        if (op == "-f") return "(Test-Path " + psQuote(val) + " -PathType Leaf)";
        if (op == "-d") return "(Test-Path " + psQuote(val) + " -PathType Container)";
        if (op == "-z") return "([string]::IsNullOrEmpty(" + psQuote(val) + "))";
        if (op == "-n") return "(-not [string]::IsNullOrEmpty(" + psQuote(val) + "))";
        if (op == "!") return "(-not (" + tr_test({val}) + "))";
    }
    if (args.size() == 3) {
        const std::string& lhs = args[0];
        const std::string& op = args[1];
        const std::string& rhs = args[2];
        if (op == "=" || op == "==") return "(" + psQuote(lhs) + " -ceq " + psQuote(rhs) + ")";
        if (op == "!=") return "(" + psQuote(lhs) + " -cne " + psQuote(rhs) + ")";
        if (op == "-eq" || op == "-ne" || op == "-lt" || op == "-gt" || op == "-le" || op == "-ge")
            return "(" + psQuote(lhs) + " " + op + " " + psQuote(rhs) + ")";
    }
    if (args.size() == 1) return "(-not [string]::IsNullOrEmpty(" + psQuote(args[0]) + "))";
    return "$true";
}

std::string tr_stat(const std::vector<std::string>& args) {
    if (args.empty()) return "Get-Item .";
    if (args.size() >= 3 && (args[0] == "-c" || args[0] == "--format") && (args[1] == "%s" || args[1] == "%n")) {
        // stat -c %s FILE: just the size (or name), nothing else.
        return "(Get-Item " + joinQuotedPSArray(std::vector<std::string>(args.begin() + 2, args.end())) + ")." + (args[1] == "%s" ? "Length" : "Name");
    }
    return "Get-Item " + joinQuotedPSArray(args) + " | Format-List Name,Length,Mode,LastWriteTime,CreationTime";
}

std::string tr_readlink(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Get-Item .";
    bool resolve = hasFlag(pa, "-f", "--canonicalize");
    if (resolve) return "(Resolve-Path " + psQuote(pa.operands[0]) + ").Path";
    return "(Get-Item " + psQuote(pa.operands[0]) + ").Target";
}

std::string tr_expr(const std::vector<std::string>& args) {
    // Best-effort: bash `expr` tokens are mostly valid PowerShell arithmetic
    // operators already (+ - * / %), so joining them raw (unquoted, so they
    // evaluate as arithmetic rather than strings) works for the common case.
    // Integer division semantics can differ from bash's floor-to-int.
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) { if (i) oss << ' '; oss << args[i]; }
    return oss.str();
}

std::string tr_seq(const std::vector<std::string>& args) {
    std::vector<std::string> nums;
    for (const auto& a : args) if (!a.empty() && a[0] != '-') nums.push_back(a);
    if (nums.size() == 1) return "1.." + nums[0];
    if (nums.size() == 2) return nums[0] + ".." + nums[1];
    if (nums.size() >= 3) {
        return "for ($i = " + nums[0] + "; $i -le " + nums[2] + "; $i += " + nums[1] + ") { $i }";
    }
    return "1..10";
}

// --- Bash -> PowerShell, batch 2 -------------------------------------------

// Reverses the pipeline input / file lines (tac).
std::string tr_tac(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::string prefix = pa.operands.empty() ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
    return prefix + "& { $l = @($input); [array]::Reverse($l); $l }";
}

std::string tr_rev(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::string prefix = pa.operands.empty() ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
    return prefix + "ForEach-Object { $c = $_.ToCharArray(); [array]::Reverse($c); -join $c }";
}

std::string tr_nl(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::string prefix = pa.operands.empty() ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
    return prefix + "& { $i = 0; $input | ForEach-Object { $i++; \"{0,6}`t{1}\" -f $i, $_ } }";
}

std::string tr_base64(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    bool decode = hasFlag(pa, "-d", "--decode");
    if (pa.operands.empty()) {
        if (decode)
            return "& { [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String((@($input) -join ''))) }";
        return "& { [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(((@($input) -join \"`n\") + \"`n\"))) }";
    }
    std::string f = psQuote(pa.operands[0]);
    if (decode)
        return "[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String((Get-Content " + f + " -Raw).Trim()))";
    return "[Convert]::ToBase64String([IO.File]::ReadAllBytes((Resolve-Path " + f + ")))";
}

std::string hashSum(const std::vector<std::string>& args, const char* algo) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return std::string("Get-FileHash -Algorithm ") + algo;
    std::ostringstream oss;
    for (size_t i = 0; i < pa.operands.size(); ++i) {
        if (i) oss << "; ";
        oss << "\"$((Get-FileHash -Algorithm " << algo << ' ' << psQuote(pa.operands[i])
            << ").Hash.ToLower())  " << pa.operands[i] << "\"";
    }
    return oss.str();
}
std::string tr_md5sum(const std::vector<std::string>& args) { return hashSum(args, "MD5"); }
std::string tr_sha1sum(const std::vector<std::string>& args) { return hashSum(args, "SHA1"); }
std::string tr_sha256sum(const std::vector<std::string>& args) { return hashSum(args, "SHA256"); }
std::string tr_sha512sum(const std::vector<std::string>& args) { return hashSum(args, "SHA512"); }

std::string tr_shasum(const std::vector<std::string>& args) {
    std::string algo = "SHA1";
    std::vector<std::string> rest;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-a" && i + 1 < args.size()) { algo = "SHA" + args[i + 1]; ++i; }
        else rest.push_back(args[i]);
    }
    return hashSum(rest, algo.c_str());
}

std::string tr_ping(const std::vector<std::string>& args) {
    std::ostringstream oss;
    oss << "ping";
    std::string host;
    bool counted = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-c" && i + 1 < args.size()) { oss << " -n " << args[i + 1]; counted = true; ++i; }
        else if (args[i].size() > 2 && args[i].rfind("-c", 0) == 0) { oss << " -n " << args[i].substr(2); counted = true; }
        else if (!args[i].empty() && args[i][0] == '-') continue;
        else host = args[i];
    }
    if (!counted) oss << " -t";  // Linux ping runs until interrupted; Windows ping stops after 4
    if (!host.empty()) oss << ' ' << psQuote(host);
    return oss.str();
}

// sudo has no Windows counterpart: run the wrapped command as-is.
std::string tr_sudo(const std::vector<std::string>& args) {
    size_t i = 0;
    while (i < args.size() && !args[i].empty() && args[i][0] == '-') ++i;
    if (i >= args.size()) return "";
    std::vector<std::string> rest(args.begin() + static_cast<long>(i) + 1, args.end());
    return translateSimpleCommand(args[i], rest, Direction::BashToPowerShell);
}

std::string tr_mktemp(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (hasFlag(pa, "-d", "--directory"))
        return "(New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString()))).FullName";
    return "(New-TemporaryFile).FullName";
}

std::string tr_less(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Out-Host -Paging";
    return "Get-Content " + joinQuotedPS(pa.operands) + " | Out-Host -Paging";
}

std::string tr_printenv(const std::vector<std::string>& args) {
    if (args.empty())
        return "Get-ChildItem Env: | ForEach-Object { \"{0}={1}\" -f $_.Name, $_.Value }";
    return "[Environment]::GetEnvironmentVariable(" + psQuote(args[0]) + ")";
}

std::string tr_free(const std::vector<std::string>&) {
    return "Get-CimInstance Win32_OperatingSystem | ForEach-Object { \"total {0} MB, free {1} MB\" -f "
           "[int]($_.TotalVisibleMemorySize / 1024), [int]($_.FreePhysicalMemory / 1024) }";
}

std::string tr_lsof(const std::vector<std::string>&) {
    return "Get-NetTCPConnection | Format-Table -AutoSize";
}

std::string tr_nslookup(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Resolve-DnsName";
    return "Resolve-DnsName " + psQuote(pa.operands[0]);
}

std::string tr_ifconfig(const std::vector<std::string>&) { return "Get-NetIPAddress | Format-Table -AutoSize"; }

std::string tr_ip(const std::vector<std::string>& args) {
    if (!args.empty() && (args[0] == "a" || args[0] == "addr" || args[0] == "address"))
        return "Get-NetIPAddress | Format-Table -AutoSize";
    if (!args.empty() && (args[0] == "r" || args[0] == "route")) return "Get-NetRoute | Format-Table -AutoSize";
    return "ip " + joinQuotedPS(args);
}

std::string tr_traceroute(const std::vector<std::string>& args) { return "tracert " + joinQuotedPS(args); }

std::string serviceCommand(const std::string& action, std::string name) {
    if (name.size() > 8 && name.compare(name.size() - 8, 8, ".service") == 0) name.resize(name.size() - 8);
    if (action == "status" || action == "is-active") return "Get-Service " + psQuote(name);
    if (action == "start") return "Start-Service " + psQuote(name);
    if (action == "stop") return "Stop-Service " + psQuote(name);
    if (action == "restart" || action == "reload") return "Restart-Service " + psQuote(name);
    return "";
}

std::string tr_systemctl(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (!pa.operands.empty() && (pa.operands[0] == "list-units" || pa.operands[0] == "list-unit-files"))
        return "Get-Service";
    if (pa.operands.size() >= 2) {
        std::string cmd = serviceCommand(pa.operands[0], pa.operands[1]);
        if (!cmd.empty()) return cmd;
    }
    return "systemctl " + joinQuotedPS(args);
}

std::string tr_service(const std::vector<std::string>& args) {
    if (args.size() >= 2) {
        std::string cmd = serviceCommand(args[1], args[0]);
        if (!cmd.empty()) return cmd;
    }
    return "service " + joinQuotedPS(args);
}

std::string tr_pgrep(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "Get-Process";
    return "Get-Process -Name " + psQuote(pa.operands[0]) +
           " -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id";
}

std::string tr_pkill(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    std::ostringstream oss;
    oss << "Stop-Process -Name";
    for (const auto& op : pa.operands) oss << ' ' << psQuote(op);
    if (hasFlag(pa, "-9") || hasFlag(pa, "-KILL")) oss << " -Force";
    return oss.str();
}

std::string tr_realpath(const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return "(Get-Location).Path";
    return "(Resolve-Path " + psQuote(pa.operands[0]) + ").Path";
}

std::string tr_open(const std::vector<std::string>& args) { return "Start-Process " + joinQuotedPS(args); }

// --- Package managers --------------------------------------------------------
// apt / apt-get / brew <-> winget. Only the common verbs; flags such as -y are
// dropped because winget asks nothing in the same way. Package names are passed
// through unchanged (the names differ between the systems, the user has to check).

// Package names stay unquoted when they are plain words (git, python3, node.js).
std::string pkgArgPS(const std::string& s) {
    bool plain = !s.empty() && s[0] != '$';
    for (char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string("._+-").find(c) != std::string::npos)) plain = false;
    return plain ? s : psQuote(s);
}

// winget takes one package per call, so several packages become a small loop.
std::string wingetFor(const std::string& verb, const std::vector<std::string>& pkgs) {
    if (pkgs.size() <= 1) return "winget " + verb + (pkgs.empty() ? "" : " " + pkgArgPS(pkgs[0]));
    std::string list;
    for (size_t i = 0; i < pkgs.size(); ++i) list += (i ? "," : "") + psQuote(pkgs[i]);
    return list + " | ForEach-Object { winget " + verb + " $_ }";
}

std::string trPackageManager(const std::string& name, const std::vector<std::string>& args) {
    auto pa = splitFlags(args);
    if (pa.operands.empty()) return name + (args.empty() ? "" : " " + joinQuotedPS(args));
    const std::string& verb = pa.operands[0];
    std::vector<std::string> pkgs(pa.operands.begin() + 1, pa.operands.end());
    if (verb == "install" || verb == "add" || verb == "reinstall") return wingetFor("install", pkgs);
    if (verb == "remove" || verb == "uninstall" || verb == "purge" || verb == "rm" || verb == "delete")
        return wingetFor("uninstall", pkgs);
    if (verb == "update") return "winget source update";
    if (verb == "upgrade" || verb == "full-upgrade" || verb == "dist-upgrade")
        return pkgs.empty() ? "winget upgrade --all" : wingetFor("upgrade", pkgs);
    if (verb == "search" || verb == "find") return wingetFor("search", pkgs);
    if (verb == "list") return "winget list";
    if (verb == "show" || verb == "info") return wingetFor("show", pkgs);
    return name + " " + joinQuotedPS(args);
}

std::string tr_apt(const std::vector<std::string>& args) { return trPackageManager("apt", args); }
std::string tr_apt_get(const std::vector<std::string>& args) { return trPackageManager("apt-get", args); }
std::string tr_brew(const std::vector<std::string>& args) { return trPackageManager("brew", args); }

std::string g_packageTarget = "apt";

// Windows package ids -> the usual Unix names. Unknown ids pass through unchanged.
std::string unixPackageName(const std::string& id) {
    static const std::unordered_map<std::string, std::string> names = {
        {"git.git", "git"},
        {"microsoft.visualstudiocode", "code"},
        {"python.python.3", "python3"},
        {"openjs.nodejs", "nodejs"},
        {"openjs.nodejs.lts", "nodejs"},
        {"curl.curl", "curl"},
        {"gnu.wget", "wget"},
        {"vim.vim", "vim"},
        {"7zip.7zip", "p7zip"},
        {"jqlang.jq", "jq"},
        {"docker.dockerdesktop", "docker"},
    };
    std::string lower = toLower(id);
    if (lower.rfind("python.python.3.", 0) == 0) return "python3";
    auto it = names.find(lower);
    return it == names.end() ? id : it->second;
}

std::string rtr_winget(const std::vector<std::string>& args) {
    // --id / --name / --query carry the package; --source, --version ... values are dropped.
    std::vector<std::string> pos;
    for (size_t i = 0; i < args.size(); ++i) {
        std::string lower = toLower(args[i]);
        bool isFlag = args[i].size() > 1 && args[i][0] == '-';
        if (lower == "--id" || lower == "--name" || lower == "--query" || lower == "-q") {
            if (i + 1 < args.size()) pos.push_back(args[++i]);
        } else if (lower == "--source" || lower == "-s" || lower == "--version" || lower == "-v" ||
                   lower == "--scope" || lower == "--location" || lower == "-l" || lower == "--override") {
            ++i;
        } else if (!isFlag) {
            pos.push_back(args[i]);
        }
    }
    bool all = false;
    for (const auto& a : args) all = all || toLower(a) == "--all";
    if (pos.empty() && !all) return "winget " + joinQuotedSh(args);
    std::string verb = pos.empty() ? "upgrade" : toLower(pos[0]);
    std::vector<std::string> pkgs;
    for (size_t i = 1; i < pos.size(); ++i) pkgs.push_back(unixPackageName(pos[i]));
    std::string list = joinQuotedSh(pkgs);
    std::string space = pkgs.empty() ? "" : " ";
    if (g_packageTarget == "brew") {
        if (verb == "install") return "brew install" + space + list;
        if (verb == "uninstall" || verb == "remove") return "brew uninstall" + space + list;
        if (verb == "upgrade" || verb == "update") return "brew upgrade" + space + list;
        if (verb == "source" && !pkgs.empty() && toLower(pkgs[0]) == "update") return "brew update";
        if (verb == "search") return "brew search" + space + list;
        if (verb == "list") return "brew list";
        if (verb == "show") return "brew info" + space + list;
        return "winget " + joinQuotedSh(args);
    }
    if (verb == "install") return "sudo apt install -y" + space + list;
    if (verb == "uninstall" || verb == "remove") return "sudo apt remove -y" + space + list;
    if (verb == "upgrade" || verb == "update") {
        if (all || (pkgs.empty() && verb == "update")) return "sudo apt upgrade -y";
        if (pkgs.empty()) return "apt list --upgradable";
        return "sudo apt install --only-upgrade -y " + list;
    }
    if (verb == "source" && !pkgs.empty() && toLower(pkgs[0]) == "update") return "sudo apt update";
    if (verb == "search") return "apt search" + space + list;
    if (verb == "list") return "apt list --installed";
    if (verb == "show") return "apt show" + space + list;
    return "winget " + joinQuotedSh(args);
}
const std::unordered_map<std::string, Translator>& bashToPowerShellTable() {
    static const std::unordered_map<std::string, Translator> table = {
        {"ls", tr_ls},       {"dir", tr_ls},
        {"cat", tr_cat},     {"rm", tr_rm},
        {"cp", tr_cp},       {"mv", tr_mv},
        {"mkdir", tr_mkdir}, {"mcd", tr_mcd}, {"add_to_file", tr_add_to_file}, {"rmdir", tr_rmdir},
        {"touch", tr_touch}, {"grep", tr_grep},
        {"find", tr_find},   {"ps", tr_ps},
        {"kill", tr_kill},   {"pwd", tr_pwd}, {"true", tr_true}, {"false", tr_false},
        {"echo", tr_echo},   {"head", tr_head},
        {"tail", tr_tail},   {"wc", tr_wc},
        {"clear", tr_clear}, {"cls", tr_clear_alias},
        {"which", tr_which}, {"export", tr_export},
        {"env", tr_env},     {"du", tr_du},
        {"df", tr_df},       {"whoami", tr_whoami},
        {"hostname", tr_hostname}, {"date", tr_date},
        {"sleep", tr_sleep}, {"chmod", tr_chmod},
        {"history", tr_history}, {"alias", tr_alias},
        {"cd", tr_cd}, {"tar", tr_tar},
        {"curl", tr_curl}, {"wget", tr_wget},
        {"top", tr_top}, {"sort", tr_sort}, {"paste", tr_paste},
        {"uniq", tr_uniq}, {"diff", tr_diff},
        {"ln", tr_ln}, {"tee", tr_tee},
        {"basename", tr_basename}, {"dirname", tr_dirname},
        {"id", tr_id}, {"uptime", tr_uptime},
        {"uname", tr_uname}, {"nproc", tr_nproc},
        {"type", tr_type}, {"man", tr_man},
        {"tac", tr_tac}, {"rev", tr_rev}, {"nl", tr_nl}, {"base64", tr_base64},
        {"md5sum", tr_md5sum}, {"sha1sum", tr_sha1sum}, {"sha256sum", tr_sha256sum},
        {"sha512sum", tr_sha512sum}, {"shasum", tr_shasum},
        {"ping", tr_ping}, {"sudo", tr_sudo}, {"mktemp", tr_mktemp},
        {"less", tr_less}, {"more", tr_less}, {"printenv", tr_printenv},
        {"free", tr_free}, {"lsof", tr_lsof}, {"nslookup", tr_nslookup}, {"dig", tr_nslookup},
        {"ifconfig", tr_ifconfig}, {"ip", tr_ip}, {"traceroute", tr_traceroute},
        {"systemctl", tr_systemctl}, {"service", tr_service},
        {"pgrep", tr_pgrep}, {"pkill", tr_pkill}, {"realpath", tr_realpath},
        {"open", tr_open}, {"xdg-open", tr_open},
        {"killall", tr_killall}, {"read", tr_read},
        {"cut", tr_cut}, {"tr", tr_tr},
        {"sed", tr_sed}, {"awk", tr_awk},
        {"xargs", tr_xargs}, {"printf", tr_printf},
        {"seq", tr_seq},
        {"jobs", tr_jobs}, {"fg", tr_fg},
        {"bg", tr_bg}, {"wait", tr_wait},
        {"nohup", tr_nohup}, {"disown", tr_disown},
        {"chown", tr_chown}, {"umask", tr_umask},
        {"time", tr_time},
        {"zip", tr_zip}, {"unzip", tr_unzip},
        {"gzip", tr_gzip}, {"gunzip", tr_gunzip},
        {"netstat", tr_netstat},
        {"unset", tr_unset}, {"source", tr_source},
        {".", tr_source}, {"test", tr_test},
        {"[", tr_test}, {"stat", tr_stat},
        {"readlink", tr_readlink}, {"expr", tr_expr},
        {"apt", tr_apt}, {"apt-get", tr_apt_get}, {"brew", tr_brew},
    };
    return table;
}

// ===========================================================================
// PowerShell -> Bash
//
// Note: several PowerShell cmdlets are reused by multiple Bash commands
// (Get-ChildItem backs both `ls` and `find`; Get-Content backs both `cat`,
// `head` and `tail`). Reverse translation resolves this by inspecting the
// PowerShell-style flags actually present. Genuinely ambiguous cases fall
// back to the most common Bash command for that cmdlet — a known, documented
// limitation of reverse translation rather than something solvable per-call.
// ===========================================================================

std::string rtr_get_childitem(const std::vector<std::string>& args) {
    // `Get-ChildItem Env:` is how `env` was forward-translated; recognize it
    // so the round trip stays correct instead of misreading it as `ls Env:`.
    for (const auto& a : args) {
        if (toLower(a) == "env:") return "env";
    }

    bool recurse = hasPSFlag(args, "-Recurse");
    bool force = hasPSFlag(args, "-Force");
    std::string filter = psParamValue(args, "-Filter");

    if (!filter.empty()) {
        // Came from `find -name PATTERN [path]`.
        std::string path = psParamValue(args, "-Path");
        std::ostringstream oss;
        oss << "find " << (path.empty() ? "." : shQuote(path)) << " -name " << shQuote(filter);
        return oss.str();
    }

    std::ostringstream oss;
    oss << "ls";
    if (force) oss << " -a";
    if (recurse) oss << " -R";
    for (const auto& a : args) {
        if (a.empty() || a[0] == '-') continue;
        oss << ' ' << shQuote(a);
    }
    return oss.str();
}

std::string rtr_get_content(const std::vector<std::string>& args) {
    std::string totalCount = psParamValue(args, "-TotalCount");
    std::string tail = psParamValue(args, "-Tail");
    bool follow = hasPSFlag(args, "-Wait");

    std::vector<std::string> paths;
    for (size_t i = 0; i < args.size(); ++i) {
        std::string lower = toLower(args[i]);
        if (lower == "-totalcount" || lower == "-tail") { ++i; continue; }
        if (args[i].empty() || args[i][0] == '-') continue;
        paths.push_back(args[i]);
    }

    std::ostringstream oss;
    if (!totalCount.empty()) {
        oss << "head -n " << totalCount;
    } else if (!tail.empty()) {
        oss << "tail -n " << tail;
        if (follow) oss << " -f";
    } else {
        oss << "cat";
    }
    for (const auto& p : paths) oss << ' ' << shQuote(p);
    return oss.str();
}

std::string rtr_remove_item(const std::vector<std::string>& args) {
    bool recurse = hasPSFlag(args, "-Recurse");
    bool force = hasPSFlag(args, "-Force");
    std::ostringstream oss;
    oss << "rm";
    if (recurse) oss << " -r";
    if (force) oss << " -f";
    for (const auto& a : args) {
        if (a.empty() || a[0] == '-') continue;
        oss << ' ' << shQuote(a);
    }
    return oss.str();
}

// rd / rmdir only remove empty folders, same as bash's rmdir.
std::string rtr_rmdir(const std::vector<std::string>& args) {
    std::ostringstream oss;
    oss << "rmdir";
    for (const auto& a : args) {
        if (a.empty() || a[0] == '-') continue;
        oss << ' ' << shQuote(a);
    }
    return oss.str();
}

std::string rtr_copy_item(const std::vector<std::string>& args) {
    bool recurse = hasPSFlag(args, "-Recurse");
    std::ostringstream oss;
    oss << "cp";
    if (recurse) oss << " -r";
    for (const auto& a : args) {
        if (a.empty() || a[0] == '-') continue;
        oss << ' ' << shQuote(a);
    }
    return oss.str();
}

std::string rtr_move_item(const std::vector<std::string>& args) {
    return "mv " + joinQuotedSh(args);
}

std::string rtr_new_item(const std::vector<std::string>& args) {
    std::string itemType = psParamValue(args, "-ItemType");
    std::vector<std::string> paths;
    for (size_t i = 0; i < args.size(); ++i) {
        std::string lower = toLower(args[i]);
        if (lower == "-itemtype") { ++i; continue; }
        if (args[i].empty() || args[i][0] == '-') continue;
        paths.push_back(args[i]);
    }
    std::ostringstream oss;
    oss << (toLower(itemType) == "directory" ? "mkdir" : "touch");
    for (const auto& p : paths) oss << ' ' << shQuote(p);
    return oss.str();
}

std::vector<std::string> psPositionals(const std::vector<std::string>& args,
                                       const std::vector<std::string>& valueParams);

std::string rtr_select_string(const std::vector<std::string>& args) {
    bool invert = hasPSFlag(args, "-NotMatch");
    bool caseSensitive = hasPSFlag(args, "-CaseSensitive");
    std::string pattern = psParamValue(args, "-Pattern");
    std::string pathArg = psParamValue(args, "-Path");
    // Positional form: Select-String PATTERN [PATH]
    auto pos = psPositionals(args, {"-pattern", "-path"});
    size_t next = 0;
    if (pattern.empty() && next < pos.size()) pattern = pos[next++];
    if (pathArg.empty() && next < pos.size()) pathArg = pos[next++];

    std::ostringstream oss;
    oss << "grep";
    if (!caseSensitive) oss << " -i";
    if (invert) oss << " -v";
    if (!pattern.empty()) oss << ' ' << shQuote(pattern);
    if (!pathArg.empty()) {
        std::stringstream ss(pathArg);
        std::string item;
        while (std::getline(ss, item, ',')) oss << ' ' << shQuote(item);
    }
    return oss.str();
}

std::string rtr_get_process(const std::vector<std::string>&) { return "ps"; }

std::string rtr_stop_process(const std::vector<std::string>& args) {
    bool force = hasPSFlag(args, "-Force");
    std::string id = psParamValue(args, "-Id");
    if (id.empty())
        for (const auto& a : args)
            if (!a.empty() && a[0] != '-') { id = a; break; }  // "kill 123": positional id
    std::ostringstream oss;
    oss << "kill";
    if (force) oss << " -9";
    if (!id.empty()) oss << ' ' << shQuote(id);
    return oss.str();
}

std::string rtr_get_location(const std::vector<std::string>&) { return "pwd"; }
std::string rtr_write_output(const std::vector<std::string>& args) { return "echo " + joinQuotedSh(args); }

std::string rtr_measure_object(const std::vector<std::string>& args) {
    // Counting is the common use; the flag picks what is counted.
    if (hasPSFlag(args, "-Word")) return "wc -w";
    if (hasPSFlag(args, "-Character")) return "wc -m";
    return "wc -l";
}

std::string rtr_clear_host(const std::vector<std::string>&) { return "clear"; }
std::string rtr_get_command(const std::vector<std::string>& args) { return "which " + joinQuotedSh(args); }
std::string rtr_get_psdrive(const std::vector<std::string>&) { return "df"; }
std::string rtr_whoami(const std::vector<std::string>&) { return "whoami"; }
std::string rtr_get_date(const std::vector<std::string>&) { return "date"; }
std::string rtr_start_sleep(const std::vector<std::string>& args) {
    std::string seconds = psParamValue(args, "-Seconds");
    return "sleep " + (seconds.empty() ? joinQuotedSh(args) : shQuote(seconds));
}
std::string rtr_get_history(const std::vector<std::string>&) { return "history"; }
std::string rtr_get_alias(const std::vector<std::string>&) { return "alias"; }
std::string rtr_set_alias(const std::vector<std::string>& args) {
    if (args.size() < 2) return "alias " + joinQuotedSh(args);
    return "alias " + args[0] + "=" + shQuote(args[1]);
}

// --- PowerShell -> Bash, batch 2 -------------------------------------------
// Only the portable subset of flags is emitted (works with GNU and BSD/macOS
// userland): no readlink -f, date -d, stat -c, sed -r, ps --sort, xargs -r.

// Positional (non "-Name") arguments; a parameter listed in `valueParams`
// swallows the argument after it, any other "-Name" is treated as a switch.
std::vector<std::string> psPositionals(const std::vector<std::string>& args,
                                       const std::vector<std::string>& valueParams) {
    std::vector<std::string> out;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.size() > 1 && a[0] == '-' && !isdigit(static_cast<unsigned char>(a[1]))) {
            std::string lower = toLower(a);
            for (const auto& vp : valueParams) {
                if (lower == vp) { ++i; break; }
            }
            continue;
        }
        out.push_back(a);
    }
    return out;
}

// Value of a named parameter, falling back to the n-th positional argument.
std::string psArg(const std::vector<std::string>& args, const std::string& name,
                  const std::vector<std::string>& valueParams, size_t position) {
    std::string v = psParamValue(args, name);
    if (!v.empty()) return v;
    auto pos = psPositionals(args, valueParams);
    return position < pos.size() ? pos[position] : "";
}

std::string rtr_test_path(const std::vector<std::string>& args) {
    std::string type = toLower(psParamValue(args, "-PathType"));
    auto pos = psPositionals(args, {"-pathtype"});
    std::string path = psParamValue(args, "-Path");
    if (path.empty() && !pos.empty()) path = pos[0];
    std::string flag = type == "container" ? "-d" : type == "leaf" ? "-f" : "-e";
    return "test " + flag + " " + shQuote(path);
}

std::string rtr_set_location(const std::vector<std::string>& args) {
    std::string path = psArg(args, "-Path", {"-path", "-literalpath"}, 0);
    return path.empty() ? "cd" : "cd " + shQuote(path);
}

// Set-Content / Add-Content: with a value it becomes printf into the file,
// without one the content is expected on the pipeline, so it becomes a cat.
std::string writeContent(const std::vector<std::string>& args, const char* redirect) {
    auto pos = psPositionals(args, {"-path", "-value", "-encoding", "-literalpath"});
    std::string path = psParamValue(args, "-Path");
    std::string value = psParamValue(args, "-Value");
    if (path.empty() && !pos.empty()) path = pos[0];
    if (value.empty() && pos.size() > (psParamValue(args, "-Path").empty() ? 1u : 0u))
        value = pos[psParamValue(args, "-Path").empty() ? 1 : 0];
    std::ostringstream oss;
    if (!value.empty()) oss << "printf '%s\\n' " << shQuote(value) << ' ';
    else oss << "cat ";
    oss << redirect << ' ' << shQuote(path);
    return oss.str();
}
std::string rtr_set_content(const std::vector<std::string>& args) { return writeContent(args, ">"); }
std::string rtr_add_content(const std::vector<std::string>& args) { return writeContent(args, ">>"); }

std::string rtr_out_file(const std::vector<std::string>& args) {
    auto pos = psPositionals(args, {"-filepath", "-encoding", "-width"});
    std::string path = psParamValue(args, "-FilePath");
    if (path.empty() && !pos.empty()) path = pos[0];
    return std::string("cat ") + (hasPSFlag(args, "-Append") ? ">>" : ">") + " " + shQuote(path);
}

std::string rtr_clear_content(const std::vector<std::string>& args) {
    return ": > " + shQuote(psArg(args, "-Path", {"-path"}, 0));
}

std::string rtr_rename_item(const std::vector<std::string>& args) {
    std::string path = psArg(args, "-Path", {"-path", "-newname"}, 0);
    std::string newName = psParamValue(args, "-NewName");
    if (newName.empty()) {
        auto pos = psPositionals(args, {"-path", "-newname"});
        if (pos.size() > 1) newName = pos[1];
    }
    return "mv " + shQuote(path) + " " + shQuote(newName);
}

std::string rtr_resolve_path(const std::vector<std::string>& args) {
    return "realpath " + shQuote(psArg(args, "-Path", {"-path"}, 0));
}

std::string rtr_join_path(const std::vector<std::string>& args) {
    auto pos = psPositionals(args, {"-path", "-childpath"});
    std::string path = psParamValue(args, "-Path");
    std::string child = psParamValue(args, "-ChildPath");
    size_t next = 0;
    if (path.empty() && next < pos.size()) path = pos[next++];
    if (child.empty() && next < pos.size()) child = pos[next++];
    while (!path.empty() && path.back() == '/') path.pop_back();
    return "printf '%s\\n' " + shQuote(path + "/" + child);
}

std::string rtr_split_path(const std::vector<std::string>& args) {
    std::string path = psArg(args, "-Path", {"-path"}, 0);
    return std::string(hasPSFlag(args, "-Leaf") ? "basename " : "dirname ") + shQuote(path);
}

std::string rtr_invoke_webrequest(const std::vector<std::string>& args) {
    std::string uri = psArg(args, "-Uri", {"-uri", "-outfile", "-method", "-body"}, 0);
    std::string out = psParamValue(args, "-OutFile");
    std::string method = psParamValue(args, "-Method");
    std::string body = psParamValue(args, "-Body");
    std::ostringstream oss;
    oss << "curl -sSL";
    if (!method.empty() && toLower(method) != "get") oss << " -X " << method;
    if (!body.empty()) oss << " -d " << shQuote(body);
    if (!out.empty()) oss << " -o " << shQuote(out);
    oss << ' ' << shQuote(uri);
    return oss.str();
}

std::string rtr_get_filehash(const std::vector<std::string>& args) {
    std::string algo = toLower(psParamValue(args, "-Algorithm"));
    std::string path = psArg(args, "-Path", {"-path", "-algorithm"}, 0);
    if (algo == "md5") return "openssl md5 " + shQuote(path);
    if (algo == "sha1") return "shasum -a 1 " + shQuote(path);
    if (algo == "sha512") return "shasum -a 512 " + shQuote(path);
    return "shasum -a 256 " + shQuote(path);
}

std::string rtr_select_object(const std::vector<std::string>& args) {
    std::string first = psParamValue(args, "-First");
    std::string last = psParamValue(args, "-Last");
    if (!first.empty()) return "head -n " + shQuote(first);
    if (!last.empty()) return "tail -n " + shQuote(last);
    if (hasPSFlag(args, "-Unique")) return "uniq";
    return "cat";  // -ExpandProperty / property selection has no text equivalent
}

std::string rtr_sort_object(const std::vector<std::string>& args) {
    std::string out = "sort";
    if (hasPSFlag(args, "-Descending")) out += " -r";
    if (hasPSFlag(args, "-Unique")) out += " -u";
    return out;
}

std::string rtr_get_item(const std::vector<std::string>& args) {
    return "ls -ld " + shQuote(psArg(args, "-Path", {"-path"}, 0));
}
std::string rtr_get_help(const std::vector<std::string>& args) { return "man " + joinQuotedSh(args); }
std::string rtr_passthrough_cat(const std::vector<std::string>&) { return "cat"; }
std::string rtr_out_null(const std::vector<std::string>&) { return "cat > /dev/null"; }
std::string rtr_get_random(const std::vector<std::string>&) {
    return "awk 'BEGIN{srand(); print int(rand()*2147483647)}'";
}
std::string rtr_test_connection(const std::vector<std::string>& args) {
    std::string host = psArg(args, "-ComputerName", {"-computername", "-count"}, 0);
    std::string count = psParamValue(args, "-Count");
    return "ping -c " + (count.empty() ? std::string("4") : count) + " " + shQuote(host);
}
std::string rtr_resolve_dnsname(const std::vector<std::string>& args) {
    return "nslookup " + shQuote(psArg(args, "-Name", {"-name"}, 0));
}
std::string rtr_tee_object(const std::vector<std::string>& args) {
    std::string path = psArg(args, "-FilePath", {"-filepath"}, 0);
    return std::string("tee ") + (hasPSFlag(args, "-Append") ? "-a " : "") + shQuote(path);
}
std::string rtr_get_unique(const std::vector<std::string>&) { return "uniq"; }
std::string rtr_invoke_expression(const std::vector<std::string>& args) { return "eval " + joinQuotedSh(args); }
std::string rtr_get_uptime(const std::vector<std::string>&) { return "uptime"; }
std::string rtr_get_volume(const std::vector<std::string>&) { return "df -h"; }
std::string rtr_write_host(const std::vector<std::string>& args) {
    std::vector<std::string> rest;
    for (const auto& a : args) {
        std::string l = toLower(a);
        if (l == "-nonewline" || l == "-object") continue;
        if (!a.empty() && a[0] == '-' && a.size() > 1 && !isdigit(static_cast<unsigned char>(a[1]))) continue;
        rest.push_back(a);
    }
    return std::string("echo ") + (hasPSFlag(args, "-NoNewline") ? "-n " : "") + joinQuotedSh(rest);
}
std::string rtr_new_directory(const std::vector<std::string>& args) {
    return "mkdir -p " + shQuote(psArg(args, "-Path", {"-path"}, 0));
}

const std::unordered_map<std::string, Translator>& powerShellToBashTable() {
    static const std::unordered_map<std::string, Translator> table = {
        {"test-path", rtr_test_path},
        {"set-location", rtr_set_location},
        {"sl", rtr_set_location},
        {"set-content", rtr_set_content},
        {"sc", rtr_set_content},
        {"add-content", rtr_add_content},
        {"ac", rtr_add_content},
        {"out-file", rtr_out_file},
        {"clear-content", rtr_clear_content},
        {"rename-item", rtr_rename_item},
        {"rni", rtr_rename_item},
        {"resolve-path", rtr_resolve_path},
        {"rvpa", rtr_resolve_path},
        {"join-path", rtr_join_path},
        {"split-path", rtr_split_path},
        {"invoke-webrequest", rtr_invoke_webrequest},
        {"iwr", rtr_invoke_webrequest},
        {"invoke-restmethod", rtr_invoke_webrequest},
        {"irm", rtr_invoke_webrequest},
        {"get-filehash", rtr_get_filehash},
        {"select-object", rtr_select_object},
        {"select", rtr_select_object},
        {"sort-object", rtr_sort_object},
        {"get-item", rtr_get_item},
        {"gi", rtr_get_item},
        {"get-help", rtr_get_help},
        {"format-table", rtr_passthrough_cat},
        {"ft", rtr_passthrough_cat},
        {"format-list", rtr_passthrough_cat},
        {"fl", rtr_passthrough_cat},
        {"out-host", rtr_passthrough_cat},
        {"out-string", rtr_passthrough_cat},
        {"out-null", rtr_out_null},
        {"get-random", rtr_get_random},
        {"test-connection", rtr_test_connection},
        {"resolve-dnsname", rtr_resolve_dnsname},
        {"tee-object", rtr_tee_object},
        {"get-unique", rtr_get_unique},
        {"invoke-expression", rtr_invoke_expression},
        {"iex", rtr_invoke_expression},
        {"get-uptime", rtr_get_uptime},
        {"get-volume", rtr_get_volume},
        {"write-host", rtr_write_host},
        {"cpi", rtr_copy_item},
        {"mi", rtr_move_item},
        {"ni", rtr_new_item},
        {"del", rtr_remove_item},
        {"erase", rtr_remove_item},
        {"rd", rtr_rmdir},
        {"md", rtr_new_directory},
        {"gl", rtr_get_location},
        {"measure", rtr_measure_object},
        {"get-childitem", rtr_get_childitem},
        {"dir", rtr_get_childitem},
        {"gci", rtr_get_childitem},
        {"get-content", rtr_get_content},
        {"gc", rtr_get_content},
        {"remove-item", rtr_remove_item},
        {"ri", rtr_remove_item},
        {"copy-item", rtr_copy_item},
        {"move-item", rtr_move_item},
        {"new-item", rtr_new_item},
        {"select-string", rtr_select_string},
        {"sls", rtr_select_string},
        {"get-process", rtr_get_process},
        {"gps", rtr_get_process},
        {"stop-process", rtr_stop_process},
        {"kill", rtr_stop_process},
        {"get-location", rtr_get_location},
        {"pwd", rtr_get_location},
        {"write-output", rtr_write_output},
        {"echo", rtr_write_output},
        {"measure-object", rtr_measure_object},
        {"clear-host", rtr_clear_host},
        {"cls", rtr_clear_host},
        {"clear", rtr_clear_host},
        {"get-command", rtr_get_command},
        {"gcm", rtr_get_command},
        {"get-psdrive", rtr_get_psdrive},
        {"whoami", rtr_whoami},
        {"get-date", rtr_get_date},
        {"start-sleep", rtr_start_sleep},
        {"sleep", rtr_start_sleep},
        {"get-history", rtr_get_history},
        {"get-alias", rtr_get_alias},
        {"set-alias", rtr_set_alias},
        {"winget", rtr_winget},
    };
    return table;
}

MappingConfig& externalMappings() {
    static MappingConfig config;
    return config;
}

} // namespace

void setExternalMappings(const MappingConfig& config) { externalMappings() = config; }
void setPackageTarget(const std::string& target) { g_packageTarget = target == "brew" ? "brew" : "apt"; }

// Pass-through for native programs: leave plain words alone, quote only what needs it.
static std::string passThrough(const std::string& name, const std::vector<std::string>& args, bool ps) {
    std::string out = name;
    for (const auto& a : args) {
        bool plain = !a.empty();
        for (char c : a)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string("_./:@=+,%-").find(c) != std::string::npos)) plain = false;
        out += " " + (plain ? a : ps ? psQuote(a) : shQuote(a));
    }
    return out;
}

std::string translateSimpleCommand(const std::string& name, const std::vector<std::string>& args,
                                    Direction dir) {
    if (dir == Direction::BashToPowerShell) {
        auto ext = externalMappings().bashToPowerShell.find(name);
        if (ext != externalMappings().bashToPowerShell.end()) {
            return ext->second + (args.empty() ? "" : " " + joinQuotedPS(args));
        }

        const auto& table = bashToPowerShellTable();
        auto it = table.find(name);
        if (it != table.end()) return it->second(args);

        // Same program on both sides (git, docker, npm ...): pass through as-is.
        if (isCrossPlatformCommand(name)) return passThrough(name, args, true);

        std::ostringstream oss;
        oss << name;
        for (const auto& a : args) oss << ' ' << psQuote(a);
        return oss.str();
    }

    auto ext = externalMappings().powerShellToBash.find(toLower(name));
    if (ext != externalMappings().powerShellToBash.end()) {
        return ext->second + (args.empty() ? "" : " " + joinQuotedSh(args));
    }

    const auto& table = powerShellToBashTable();
    auto it = table.find(toLower(name));
    if (it != table.end()) return it->second(args);

    if (isCrossPlatformCommand(toLower(name))) return passThrough(name, args, false);

    std::ostringstream oss;
    oss << name;
    for (const auto& a : args) oss << ' ' << shQuote(a);
    return oss.str();
}

std::vector<std::string> knownCommands(Direction dir) {
    std::vector<std::string> names;
    const auto& table = dir == Direction::BashToPowerShell ? bashToPowerShellTable() : powerShellToBashTable();
    names.reserve(table.size());
    for (const auto& entry : table) names.push_back(entry.first);

    const auto& externalTable =
        dir == Direction::BashToPowerShell ? externalMappings().bashToPowerShell : externalMappings().powerShellToBash;
    for (const auto& entry : externalTable) names.push_back(entry.first);
    for (const auto& n : crossPlatformCommands()) names.push_back(n);

    return names;
}
