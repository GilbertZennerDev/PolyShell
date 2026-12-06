#include "Explain.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>

namespace explain {
namespace {

struct Info {
    std::string summary;
    std::map<std::string, std::string> flags;
    std::map<std::string, std::string> subs;
};

// One line per program: name|summary|-flag:meaning|...|@subcommand:meaning
// PowerShell cmdlets are written in lower case (their flags too); lookups lower-case them.
const char* const kTable[] = {
    // ---- files and folders
    "ls|list the files in a folder|-l:long list with sizes and dates|-a:include hidden files|-h:human-readable sizes (with -l)|-t:newest first|-r:reverse the order|-R:go into sub folders too|-1:one name per line|-S:biggest first",
    "cd|change the current folder",
    "pwd|print the current folder",
    "cat|print the content of files|-n:number the lines",
    "cp|copy files|-r:folders too, with everything inside|-R:folders too|-i:ask before overwriting|-v:say what is copied|-p:keep dates and permissions|-f:force",
    "mv|move or rename files|-i:ask before overwriting|-v:say what is moved|-f:force",
    "rm|delete files (no recycle bin!)|-r:folders too, with everything inside|-R:folders too|-f:no questions, ignore missing files|-i:ask for each file|-v:say what is deleted",
    "mkdir|create folders|-p:create parent folders as needed, no error if it exists",
    "rmdir|delete empty folders",
    "touch|create an empty file or update its time",
    "ln|make a link to a file|-s:symbolic (soft) link",
    "chmod|change who may read, write or run a file|-R:including everything inside",
    "chown|change the owner of a file|-R:including everything inside",
    "head|show the first lines|-n:how many lines",
    "tail|show the last lines|-n:how many lines|-f:keep watching and print new lines",
    "less|read a file page by page (q quits)",
    "wc|count lines, words and bytes|-l:lines|-w:words|-c:bytes",
    "du|show how much space files use|-h:human-readable sizes|-s:only the total per argument",
    "df|show free and used disk space|-h:human-readable sizes",
    "diff|show how two files differ|-u:unified format|-r:compare folders|-q:only say whether they differ",
    "which|show where a program lives",
    "tee|copy the input to a file and also pass it on|-a:append instead of replace",
    // ---- text
    "grep|search text for lines that match a pattern|-i:ignore upper/lower case|-r:search folders recursively|-R:search folders recursively|-n:show line numbers|-v:show lines that do NOT match|-l:only list file names|-c:only count matching lines|-E:extended regex|-w:match whole words|-o:print only the matching part|-A:also show lines after a match|-B:also show lines before a match|-C:also show lines around a match",
    "find|search for files and folders|-name:match the file name (wildcards allowed)|-iname:name match, ignoring case|-type:f = files, d = folders|-mtime:changed N days ago|-size:file size|-exec:run a command on every hit|-delete:delete every hit|-maxdepth:stay at most N levels deep",
    "sed|edit text as it streams by|-i:change the file in place|-n:only print what is asked for|-e:script to run|-E:extended regex",
    "awk|process text column by column|-F:column separator",
    "sort|sort lines|-r:reverse|-n:sort as numbers|-u:remove duplicates|-k:sort by this column|-t:column separator",
    "uniq|collapse repeated neighbouring lines|-c:count the repeats|-d:only show repeated lines",
    "cut|cut columns out of each line|-d:column separator|-f:which columns|-c:which characters",
    "tr|replace or delete single characters|-d:delete these characters",
    "xargs|turn input lines into arguments of another command|-n:arguments per call|-I:placeholder for the input|-0:input is separated by NUL",
    "echo|print text|-n:no newline at the end|-e:understand \\n and similar",
    // ---- archives, network
    "tar|pack or unpack archives|-x:extract|-c:create an archive|-z:gzip compression|-j:bzip2 compression|-v:list files while working|-f:the archive file name comes next|-t:list the content|-C:change into this folder first",
    "zip|pack files into a zip archive|-r:folders too",
    "unzip|unpack a zip archive|-d:target folder|-l:only list the content",
    "curl|transfer data from or to a URL|-o:save to this file|-O:save under the remote name|-L:follow redirects|-s:silent|-X:HTTP method|-H:extra header|-d:data to send|-I:headers only|-f:fail on HTTP errors|-k:skip the certificate check (unsafe)",
    "wget|download a file|-O:save under this name|-q:quiet|-c:continue a partial download|-r:download recursively",
    "ssh|log in to another computer|-i:key file|-p:port|-L:forward a local port|-v:verbose",
    "scp|copy files over ssh|-r:folders too|-P:port|-i:key file",
    "ping|check whether a computer answers|-c:how many pings|-n:how many pings (Windows)",
    // ---- processes, system
    "ps|list running processes|aux:all processes with details|-e:all processes|-f:full format",
    "kill|ask a process to end (by id)|-9:force it, no cleanup|-15:ask politely (default)",
    "sudo|run the next command with administrator rights",
    "time|measure how long the next command takes",
    "nohup|keep the next command running after the terminal closes",
    "export|set an environment variable for later commands",
    "source|run a script in the current shell",
    "date|show or set the date and time",
    "env|show environment variables",
    "clear|clear the screen",
    "exit|leave the shell",
    "make|build a project from its Makefile|-j:parallel jobs|-C:go into this folder first",
    // ---- tools with subcommands
    "git|version control|@status:show what changed|@add:stage files for the next commit|@commit:record the staged changes|@push:upload commits|@pull:download and merge|@clone:copy a repository|@checkout:switch branch or restore files|@switch:switch branch|@branch:list or create branches|@merge:merge another branch into this one|@rebase:replay commits on top of another branch|@log:show the history|@diff:show line changes|@stash:park uncommitted work|@reset:move the branch pointer / unstage|@fetch:download without merging|@init:create a repository|@restore:restore files|@tag:name a commit|@remote:manage remote repositories|@show:show one commit"
    "|-m:commit message|-a:all tracked changes|-b:create a new branch|-u:set the upstream branch|--amend:change the last commit|--force:overwrite remote history (dangerous)|--hard:throw away all local changes (dangerous)|--oneline:one line per commit|--stat:summary of changes|-f:force|-v:verbose",
    "docker|run programs in containers|@run:start a new container|@ps:list running containers|@build:build an image|@images:list images|@exec:run a command in a running container|@compose:run several containers together|@stop:stop a container|@rm:delete a container|@rmi:delete an image|@pull:download an image|@push:upload an image|@logs:show container output|@start:start a stopped container"
    "|-d:in the background|-i:keep input open|-t:give it a terminal|-p:publish a port host:container|-v:mount a folder or volume|--rm:delete the container when it stops|-e:set an environment variable|--name:name the container|-f:file or filter",
    "npm|JavaScript package manager|@install:install packages|@i:install packages|@ci:clean install from the lock file|@run:run a script from package.json|@test:run the tests|@start:start the project|@init:create a package.json|@publish:publish the package|@update:update packages|@uninstall:remove a package"
    "|-g:install globally|-D:as a development dependency|--save-dev:as a development dependency|-y:answer yes to everything|--force:ignore safety checks",
    "pip|Python package manager|@install:install packages|@uninstall:remove a package|@list:list installed packages|@freeze:list packages with versions|-r:read the packages from a file|-U:upgrade|--upgrade:upgrade",
    "python|run Python|-m:run a module as a script|-c:run the code that follows|-V:print the version",
    "node|run JavaScript|-e:run the code that follows|-v:print the version",
    "apt|Debian/Ubuntu package manager|@install:install packages|@update:refresh the package list|@upgrade:upgrade installed packages|@remove:remove a package|@search:search packages|-y:answer yes to everything",
    "brew|Homebrew package manager|@install:install packages|@update:refresh Homebrew|@upgrade:upgrade packages|@uninstall:remove a package",
    "systemctl|control system services|@start:start a service|@stop:stop a service|@restart:restart a service|@status:show a service|@enable:start at boot|@disable:do not start at boot",
    "winget|Windows package manager|@install:install a program|@search:search programs|@upgrade:upgrade programs|@uninstall:remove a program|@list:list installed programs",
    // ---- PowerShell
    "get-childitem|list files and folders (PowerShell)|-recurse:go into sub folders too|-force:include hidden files|-name:names only|-filter:name pattern, fast|-include:only these patterns|-exclude:leave these out|-file:files only|-directory:folders only",
    "set-location|change the current folder (PowerShell)",
    "get-location|print the current folder (PowerShell)",
    "get-content|print the content of a file (PowerShell)|-tail:only the last N lines|-totalcount:only the first N lines|-wait:keep watching|-raw:one single string",
    "select-string|search text for a pattern (PowerShell grep)|-pattern:what to search|-path:where to search|-casesensitive:respect upper/lower case|-notmatch:lines that do NOT match|-context:lines around a match",
    "remove-item|delete files or folders (PowerShell)|-recurse:with everything inside|-force:also hidden or read-only|-whatif:only show what would happen",
    "copy-item|copy files (PowerShell)|-recurse:folders too|-force:overwrite|-destination:where to",
    "move-item|move or rename files (PowerShell)|-destination:where to|-force:overwrite",
    "new-item|create a file or folder (PowerShell)|-itemtype:file or directory|-name:name|-path:where|-force:overwrite",
    "get-process|list running processes (PowerShell)|-name:only this process",
    "stop-process|end a process (PowerShell)|-name:by name|-id:by id|-force:no questions",
    "where-object|keep only the items that match (PowerShell filter)",
    "foreach-object|run something for each item (PowerShell loop)",
    "select-object|pick properties or the first/last items (PowerShell)|-first:the first N|-last:the last N|-property:which properties|-unique:remove duplicates",
    "sort-object|sort items (PowerShell)|-descending:biggest first|-property:sort by this property",
    "measure-object|count or sum items (PowerShell)|-line:count lines|-sum:add up|-property:which property",
    "write-output|print a value (PowerShell)",
    "write-host|print text to the screen (PowerShell)",
    "out-file|write the input to a file (PowerShell)|-append:append|-encoding:text encoding",
    "test-path|check whether a path exists (PowerShell)",
    "get-date|show the date and time (PowerShell)",
    "invoke-webrequest|download from a URL (PowerShell)|-uri:the address|-outfile:save to this file|-method:HTTP method",
    "invoke-restmethod|call a web API and parse the answer (PowerShell)|-uri:the address|-method:HTTP method|-body:data to send",
    "get-help|show help for a command (PowerShell)",
};

const std::map<std::string, std::string>& aliases() {
    static const std::map<std::string, std::string> a = {
        {"gci", "get-childitem"}, {"dir", "get-childitem"}, {"sl", "set-location"}, {"gc", "get-content"},
        {"sls", "select-string"}, {"ri", "remove-item"}, {"cpi", "copy-item"}, {"mi", "move-item"},
        {"gps", "get-process"}, {"spps", "stop-process"}, {"?", "where-object"}, {"%", "foreach-object"},
        {"select", "select-object"}, {"measure", "measure-object"}, {"iwr", "invoke-webrequest"},
        {"irm", "invoke-restmethod"}, {"gl", "get-location"}, {"echo", "echo"},
    };
    return a;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

const std::map<std::string, Info>& infos() {
    static const std::map<std::string, Info> table = [] {
        std::map<std::string, Info> t;
        std::string lastName;
        for (const char* raw : kTable) {
            std::vector<std::string> parts = split(raw, '|');
            size_t first = 1;
            Info* info;
            if (parts[0].empty()) {                // continuation line: more flags for the previous program
                info = &t[lastName];
            } else {
                lastName = parts[0];
                info = &t[lastName];
                info->summary = parts.size() > 1 ? parts[1] : "";
                first = 2;
            }
            for (size_t i = first; i < parts.size(); ++i) {
                const std::string& p = parts[i];
                size_t colon = p.find(':', 1);
                if (colon == std::string::npos) continue;
                std::string key = p.substr(0, colon), val = p.substr(colon + 1);
                if (key[0] == '@') info->subs[key.substr(1)] = val;
                else info->flags[key] = val;
            }
        }
        return t;
    }();
    return table;
}

struct Token {
    std::string text;
    bool op;
};

std::vector<Token> tokenize(const std::string& s) {
    std::vector<Token> out;
    std::string cur;
    char quote = 0;
    auto flush = [&] { if (!cur.empty()) { out.push_back({cur, false}); cur.clear(); } };
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (quote) {
            cur += c;
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; cur += c; continue; }
        if (c == ' ' || c == '\t') { flush(); continue; }
        // "2>&1", "2>", "&>" and the plain operators
        if (c == '2' && cur.empty() && i + 1 < s.size() && s[i + 1] == '>') {
            if (s.compare(i, 4, "2>&1") == 0) { out.push_back({"2>&1", true}); i += 3; continue; }
            if (s.compare(i, 3, "2>>") == 0) { out.push_back({"2>>", true}); i += 2; continue; }
            out.push_back({"2>", true}); i += 1; continue;
        }
        if (c == '|' || c == '&' || c == ';' || c == '>' || c == '<') {
            flush();
            std::string op(1, c);
            if (i + 1 < s.size() && s[i + 1] == c && c != ';' && c != '<') { op += c; ++i; }
            out.push_back({op, true});
            continue;
        }
        cur += c;
    }
    flush();
    return out;
}

std::string opMeaning(const std::string& op) {
    if (op == "|") return "pipe: the output of the left side becomes the input of the right side";
    if (op == "||") return "run the right side only if the left side failed";
    if (op == "&&") return "run the right side only if the left side worked";
    if (op == ";") return "next command, whatever happened before";
    if (op == "&") return "run in the background";
    if (op == ">") return "write the output to a file (replaces it!)";
    if (op == ">>") return "append the output to a file";
    if (op == "<") return "read the input from a file";
    if (op == "2>") return "write error messages to a file";
    if (op == "2>>") return "append error messages to a file";
    if (op == "2>&1") return "send error messages to the same place as normal output";
    return "";
}

bool isLetters(const std::string& s, size_t from) {
    if (s.size() <= from) return false;
    for (size_t i = from; i < s.size(); ++i)
        if (!std::isalpha(static_cast<unsigned char>(s[i]))) return false;
    return true;
}

void describeFlag(const Info* info, bool powershell, const std::string& tok, std::vector<Line>& out) {
    std::string t = tok;
    std::string value;
    size_t eq = t.find('=');
    if (eq != std::string::npos) { value = t.substr(eq + 1); t = t.substr(0, eq); }
    std::string key = powershell ? lower(t) : t;
    auto find = [&](const std::string& k) -> const std::string* {
        if (!info) return nullptr;
        auto it = info->flags.find(k);
        return it == info->flags.end() ? nullptr : &it->second;
    };
    auto withValue = [&](std::string m) { return value.empty() ? m : m + " (value: " + value + ")"; };

    if (const std::string* m = find(key)) { out.push_back({1, tok, withValue(*m)}); return; }

    bool dashOnly = t.size() > 2 && t[0] == '-' && t[1] != '-';
    if (!powershell && dashOnly && isLetters(t, 1)) {
        // -xzf = -x -z -f
        std::vector<Line> parts;
        bool any = false;
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string* m = find(std::string("-") + t[i]);
            if (m) any = true;
            parts.push_back({2, std::string("-") + t[i], m ? *m : "option (not in my list)"});
        }
        if (any) {
            out.push_back({1, tok, "several short options together:"});
            out.insert(out.end(), parts.begin(), parts.end());
            return;
        }
    }
    if (dashOnly) {  // -n5, -d, -f1: short option with the value stuck to it
        if (const std::string* m = find(t.substr(0, 2))) {
            out.push_back({1, tok, *m + " (value: " + t.substr(2) + ")"});
            return;
        }
    }
    out.push_back({1, tok, "option (not in my list)"});
}

} // namespace

std::vector<Line> explainCommand(const std::string& command) {
    std::vector<Line> out;
    std::vector<Token> tokens = tokenize(command);
    bool expectProgram = true, redirectTarget = false;
    const Info* info = nullptr;
    bool powershell = false;
    size_t positional = 0;

    for (const Token& tok : tokens) {
        if (tok.op) {
            out.push_back({0, tok.text, opMeaning(tok.text)});
            redirectTarget = tok.text.find('>') != std::string::npos && tok.text != "2>&1" || tok.text == "<";
            if (tok.text == "|" || tok.text == "||" || tok.text == "&&" || tok.text == ";" || tok.text == "&") {
                expectProgram = true;
                info = nullptr;
            }
            continue;
        }
        if (redirectTarget) {
            out.push_back({1, tok.text, "the file"});
            redirectTarget = false;
            continue;
        }
        if (expectProgram) {
            size_t eq = tok.text.find('=');
            if (eq != std::string::npos && eq > 0 && tok.text[0] != '-' && tok.text.find('/') > eq) {
                out.push_back({0, tok.text, "sets a variable for the command that follows"});
                continue;
            }
            std::string name = lower(tok.text);
            auto al = aliases().find(name);
            if (al != aliases().end()) name = al->second;
            auto it = infos().find(name);
            info = it == infos().end() ? nullptr : &it->second;
            powershell = name.find('-') != std::string::npos;
            std::string meaning = info ? info->summary : "(not in my list yet)";
            if (al != aliases().end() && al->second != lower(tok.text)) meaning += " [short for " + al->second + "]";
            out.push_back({0, tok.text, meaning});
            expectProgram = (name == "sudo" || name == "time" || name == "nohup");
            positional = 0;
            continue;
        }
        if (tok.text.size() > 1 && tok.text[0] == '-' && !std::isdigit(static_cast<unsigned char>(tok.text[1]))) {
            describeFlag(info, powershell, tok.text, out);
        } else if (tok.text.size() > 1 && tok.text[0] == '-') {
            describeFlag(info, powershell, tok.text, out);
        } else {
            std::string meaning = "argument";
            if (info && positional == 0) {
                auto s = info->subs.find(tok.text);
                if (s != info->subs.end()) meaning = s->second;
            }
            out.push_back({1, tok.text, meaning});
            ++positional;
        }
    }
    return out;
}

} // namespace explain
