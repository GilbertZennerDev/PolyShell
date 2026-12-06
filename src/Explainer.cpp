#include "Explainer.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "Theme.h"

namespace explainer {

namespace {

namespace fs = std::filesystem;

std::string trimmed(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string lowered(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isNumber(const std::string& s) {
    return !s.empty() && s.size() <= 3 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool plainWord(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.'; });
}

// Folder paths go into a command line in double quotes.
std::string quotePath(const std::string& path) { return "\"" + path + "\""; }

bool isFolder(const std::string& path) {
    std::error_code ec;
    return fs::is_directory(fs::u8path(path), ec);
}

std::string stripQuotes(std::string s) {
    s = trimmed(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return s;
}

// ---- the topics ------------------------------------------------------------

std::vector<Topic> buildTopics() {
    std::vector<Topic> t;
    t.push_back({"alias", "Short names for commands (aliases)",
                 "An alias gives a long command a short name. You type the short name, PolyShell runs the long one.",
                 {"$ alias ll=ls -la  # now 'll' runs 'ls -la'",
                  "$ alias gs=git status  # now 'gs' runs 'git status'",
                  "$ gs -s  # extra words are added at the end: runs 'git status -s'",
                  "$ alias work=C:\\dev\\apps  # an alias that points to a folder jumps there: type 'work'",
                  "$ alias  # list all your aliases",
                  "$ unalias ll  # remove one",
                  "",
                  "Aliases are saved in ~/.polyshellrc, so they are still there tomorrow.",
                  "Only the first word of a line is replaced. No spaces in the name, and no '=' in it."},
                 "alias"});
    t.push_back({"folder", "Short names for folders (cd shortcuts)",
                 "Give a folder a short name or number, then jump there with 'cd NAME'.",
                 {"$ cd --alias 1 avs*modern  # '1' now means the folder whose name matches avs*modern",
                  "$ cd 1  # jump there",
                  "$ cd --alias work  # no folder given: takes the folder you are in right now",
                  "$ cd --alias  # list your shortcuts",
                  "$ cd --unalias 1  # remove one",
                  "",
                  "The difference to 'alias': a cd shortcut can use * as a wildcard and only ever changes the folder."},
                 "folder"});
    t.push_back({"exec", "Run your scripts by name (exec)",
                 "'exec NAME' finds a script in your script folders and runs it. No extension, no path.",
                 {"$ exec add C:/dev/scripts  # remember a folder that holds scripts",
                  "$ exec list  # which folders are remembered",
                  "$ exec deploy  # runs deploy.ps1 (or .py, .js, .bat ... whatever is there)",
                  "$ exec deploy --fast  # everything after the name goes to the script",
                  "$ exec remove C:/dev/scripts  # forget a folder",
                  "",
                  "If exec says 'no script', the script is in a folder PolyShell does not know yet: use 'exec add'.",
                  "Tab helps: type 'exec reb' and press Tab."},
                 "scriptdir"});
    t.push_back({"newscript", "Make a script from a few lines",
                 "A script is a text file with commands. The wizard writes it for you, one line per question.",
                 {"$ wizard newscript  # asks for a name and the lines, writes name.ps1, can run it",
                  "$ exec NAME  # run it later from anywhere",
                  "",
                  "The lines are PowerShell. Example lines: Get-ChildItem *.log | Remove-Item   or   git pull",
                  "The status line (OK or failed, and the time) shows after every script run."},
                 "newscript"});
    t.push_back({"sethome", "Choose the folder PolyShell starts in",
                 "Normally PolyShell starts where you launched it. 'sethome' pins a start folder.",
                 {"$ sethome C:\\dev  # always start in C:\\dev",
                  "$ sethome  # no folder given: takes the folder you are in",
                  "$ sethome off  # back to the normal behaviour"},
                 "sethome"});
    t.push_back({"cd", "Jump to folders by name (cd, go)",
                 "You do not have to type the full path. Name a folder and PolyShell finds it.",
                 {"$ cd vantage  # finds a folder called vantage anywhere in the index",
                  "$ go vantage  # same thing",
                  "$ go  # lists the folders you visited lately, pick one by number",
                  "$ cd -  # back to the previous folder",
                  "$ cd --reindex  # scan again after you created new folders",
                  "",
                  "Where it looks: the index_root= and start_dir= lines in ~/.polyshellrc."},
                 ""});
    t.push_back({"explain", "Understand a command (explain)",
                 "Shows what a command does, part by part. Offline, no AI.",
                 {"$ explain tar -xzf a.tgz | head  # program, each flag, the pipe",
                  "$ explain find . -name '*.log'",
                  "$ explain list files  # a plain sentence works too"},
                 ""});
    t.push_back({"sentences", "Plain sentences instead of commands",
                 "You can write what you want. PolyShell turns the sentence into a command and shows it.",
                 {"$ list files",
                  "$ where am i",
                  "$ copy a.txt to b.txt",
                  "$ help words  # all the sentences it knows"},
                 ""});
    t.push_back({"bashps", "Bash or PowerShell, mixed",
                 "Type either one. Every line is translated for the shell you really have, and the grey line shows how.",
                 {"$ ls -la  # Bash style, runs on Windows too",
                  "$ Get-ChildItem  # PowerShell style, runs on Linux and Mac too",
                  "$ find . -name '*.cpp'  # find with Bash flags works on Windows",
                  "$ cards off  # hide the grey 'what I ran' line",
                  "$ cards on  # show it again"},
                 ""});
    t.push_back({"jobs", "Run something in the background",
                 "End a line with & and it runs in the background. You keep typing.",
                 {"$ npm run build &  # starts and gives the prompt back",
                  "$ jobs  # what is running",
                  "$ jobs stop 1  # end job 1"},
                 ""});
    t.push_back({"next", "Suggestions: what to type next",
                 "After a command PolyShell shows a 'next:' line with up to three ideas based on what you just did.",
                 {"$ 1  # type a digit: runs suggestion 1",
                  "$ next  # more suggestions",
                  "$ next goals  # ready-made jobs (several steps)",
                  "$ hints off  # switch the 'next:' line off",
                  "$ hints on  # and on again"},
                 ""});
    t.push_back({"keys", "Keys that save typing",
                 "These work while you type a line.",
                 {"Tab  # complete a name; press Tab again to cycle through the choices",
                  "Ctrl+R  # search the history (Ctrl+R again = older match)",
                  "Up / Down  # earlier lines",
                  "Ctrl+W  # delete the last word",
                  "Ctrl+U / Ctrl+K  # delete to the start / to the end of the line",
                  "Ctrl+D  # quit"},
                 ""});
    t.push_back({"tools", "Small tools: password, lorem, compare, rmnm",
                 "Little helpers that are built in.",
                 {"$ pw 20 mixed  # random password, 20 characters",
                  "$ lorem 50  # 50 words of filler text",
                  "$ compare A B  # compare two folders byte for byte",
                  "$ rmnm  # delete node_modules folders (asks first)"},
                 "pw"});
    t.push_back({"theme", "Colours and look",
                 "Change the colours, hide hints, hide the grey line.",
                 {"$ theme  # list the colour themes",
                  "$ theme NAME  # take one (saved)",
                  "$ cards off  # hide the grey 'what I ran' line",
                  "$ hints off  # hide the 'next:' line"},
                 ""});
    return t;
}

// ---- printing ----------------------------------------------------------------

void printBodyLine(const std::string& line) {
    if (line.rfind("$ ", 0) == 0 || line.find("  # ") != std::string::npos) {
        std::string cmd = line.rfind("$ ", 0) == 0 ? line.substr(2) : line;
        std::string note;
        size_t hash = cmd.find("  # ");
        if (hash != std::string::npos) { note = cmd.substr(hash + 4); cmd = cmd.substr(0, hash); }
        std::cout << "    " << paint(Role::Typed, cmd);
        if (!note.empty()) std::cout << paint(Role::Dim, "   " + note);
        std::cout << "\n";
    } else if (line.empty()) {
        std::cout << "\n";
    } else {
        std::cout << "  " << paint(Role::Dim, line) << "\n";
    }
}

void printMenu() {
    std::cout << "\n  " << bold("What do you want to learn about?") << "  "
              << paint(Role::Dim, "Number + Enter. Enter alone leaves.") << "\n\n";
    const auto& all = topics();
    for (size_t i = 0; i < all.size(); ++i) {
        std::string num = std::to_string(i + 1);
        std::cout << "  " << paint(Role::Accent, std::string(2 - std::min<size_t>(2, num.size()), ' ') + num) << "  " << all[i].title;
        if (!all[i].wizard.empty()) std::cout << paint(Role::Dim, "   (+ wizard)");
        std::cout << "\n";
    }
    std::cout << "\n  " << paint(Role::Dim, "Wizards ask you question after question and do the work. Pick a topic marked (+ wizard), or type: ")
              << paint(Role::Typed, "wizard") << "\n\n";
}

// ---- the wizards ----------------------------------------------------------------

enum class Cancel { No, Yes };

// One question. Empty answer = default. `q` or Ctrl+D = stop the wizard (nullopt).
std::optional<std::string> question(const Ask& ask, const std::string& text, const std::string& def = "", const std::string& hint = "") {
    if (!hint.empty()) std::cout << "  " << paint(Role::Dim, hint) << "\n";
    auto in = ask("  " + bold(text) + (def.empty() ? "" : paint(Role::Dim, " [" + def + "]")) + ": ");
    if (!in) return std::nullopt;
    std::string s = trimmed(*in);
    if (s == "q" || s == "quit") return std::nullopt;
    return s.empty() ? def : s;
}

// y/n question, default yes. nullopt = stop.
std::optional<bool> yesNo(const Ask& ask, const std::string& text, bool def = true) {
    auto in = ask("  " + bold(text) + paint(Role::Dim, def ? " [Y/n]" : " [y/N]") + ": ");
    if (!in) return std::nullopt;
    std::string s = lowered(trimmed(*in));
    if (s == "q" || s == "quit") return std::nullopt;
    if (s.empty()) return def;
    return s == "y" || s == "yes" || s == "j" || s == "ja";
}

// Shows the lines and asks for the go. Returns them when confirmed.
std::vector<std::string> confirmSteps(const Ask& ask, const std::vector<std::string>& steps) {
    std::cout << "\n  " << paint(Role::Dim, "I will run:") << "\n";
    for (const auto& s : steps) std::cout << "    " << paint(Role::Translated, s) << "\n";
    auto go = yesNo(ask, "Go ahead?");
    if (!go || !*go) {
        std::cout << paint(Role::Dim, "  Nothing done.") << "\n\n";
        return {};
    }
    return steps;
}

std::vector<std::string> wizardAlias(const Ask& ask, const Context&) {
    std::cout << "\n  " << bold("Wizard: make a short name for a command") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    std::string name;
    while (true) {
        auto n = question(ask, "1. The short name you want to type", "", "One word, for example: gs   or   ll   or   work");
        if (!n) return {};
        if (n->find_first_of(" \t=\"'") != std::string::npos || n->empty() || n->rfind("-", 0) == 0) {
            std::cout << paint(Role::Error, "  Please use one word without spaces, quotes or '='.") << "\n";
            continue;
        }
        name = *n;
        break;
    }
    std::string value;
    while (true) {
        auto v = question(ask, "2. What should '" + name + "' run?", "",
                          "The full command, for example: git status   or   ls -la   or a folder like C:\\dev\\apps");
        if (!v) return {};
        value = stripQuotes(*v);
        if (value.empty()) { std::cout << paint(Role::Error, "  Please type something to run.") << "\n"; continue; }
        break;
    }
    auto steps = confirmSteps(ask, {"alias " + name + "=" + value});
    if (!steps.empty()) {
        std::cout << paint(Role::Dim, "  After that, type '" + name + "' to use it. 'unalias " + name + "' removes it.") << "\n";
    }
    return steps;
}

std::vector<std::string> wizardFolder(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: make a short name for a folder") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    std::string name;
    while (true) {
        auto n = question(ask, "1. The short name or number", "", "One word, for example: 1   or   work");
        if (!n) return {};
        if (!plainWord(*n) || n->rfind("--", 0) == 0) {
            std::cout << paint(Role::Error, "  Please use a plain word (letters, digits, - _ .).") << "\n";
            continue;
        }
        name = *n;
        break;
    }
    std::string folder;
    while (true) {
        auto f = question(ask, "2. Which folder?", ctx.currentDir,
                          "Press Enter for the folder you are in now. A name with * works too, like avs*modern.");
        if (!f) return {};
        folder = stripQuotes(*f);
        if (folder.empty()) { std::cout << paint(Role::Error, "  Please give a folder.") << "\n"; continue; }
        if (folder.find('"') != std::string::npos) { std::cout << paint(Role::Error, "  No quotes inside the name, please.") << "\n"; continue; }
        if (folder.find('*') == std::string::npos && !isFolder(folder)) {
            std::cout << paint(Role::Error, "  This folder does not exist: " + folder) << "\n";
            continue;
        }
        break;
    }
    auto steps = confirmSteps(ask, {"cd --alias " + name + " " + quotePath(folder)});
    if (!steps.empty()) std::cout << paint(Role::Dim, "  After that, 'cd " + name + "' jumps there.") << "\n";
    return steps;
}

std::vector<std::string> wizardScriptDir(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: teach 'exec' a folder with scripts") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    if (!ctx.scriptDirs.empty()) {
        std::cout << "  " << paint(Role::Dim, "Known script folders now:") << "\n";
        for (const auto& d : ctx.scriptDirs) std::cout << "    " << d << "\n";
        std::cout << "\n";
    }
    std::string folder;
    while (true) {
        auto f = question(ask, "1. Folder with your scripts", ctx.currentDir, "Press Enter for the folder you are in now.");
        if (!f) return {};
        folder = stripQuotes(*f);
        if (folder.empty() || folder.find('"') != std::string::npos) { std::cout << paint(Role::Error, "  Please give a folder.") << "\n"; continue; }
        if (!isFolder(folder)) { std::cout << paint(Role::Error, "  This folder does not exist: " + folder) << "\n"; continue; }
        break;
    }
    auto steps = confirmSteps(ask, {"exec add " + quotePath(folder), "exec list"});
    if (!steps.empty()) std::cout << paint(Role::Dim, "  After that, 'exec NAME' finds the scripts in it. Tab completes the names.") << "\n";
    return steps;
}

std::vector<std::string> wizardNewScript(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: write a script, line by line") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    std::string dir = !ctx.scriptDirs.empty() ? ctx.scriptDirs.front() : ctx.currentDir;
    if (dir.empty() || !isFolder(dir)) { std::cout << paint(Role::Error, "  No folder to write to. Run 'wizard scriptdir' first.") << "\n\n"; return {}; }

    std::string name;
    fs::path file;
    while (true) {
        auto n = question(ask, "1. Name of the script", "", "One word, for example: cleanup   (it becomes cleanup.ps1 in " + dir + ")");
        if (!n) return {};
        std::string nm = *n;
        if (nm.size() > 4 && lowered(nm.substr(nm.size() - 4)) == ".ps1") nm.resize(nm.size() - 4);
        if (!plainWord(nm) || nm.find('.') != std::string::npos) {
            std::cout << paint(Role::Error, "  Please use letters, digits, - and _ only.") << "\n";
            continue;
        }
        file = fs::u8path(dir) / (nm + ".ps1");
        std::error_code ec;
        if (fs::exists(file, ec)) {
            std::cout << paint(Role::Error, "  " + file.u8string() + " exists already. I do not overwrite it. Pick another name.") << "\n";
            continue;
        }
        name = nm;
        break;
    }

    std::cout << "\n  " << paint(Role::Dim, "2. Now the lines. One command per question, PowerShell style. An empty line ends the script.") << "\n"
              << "  " << paint(Role::Dim, "Examples: git pull   or   Get-ChildItem *.log | Remove-Item") << "\n";
    std::vector<std::string> lines;
    while (true) {
        auto l = ask("  " + paint(Role::Accent, "line " + std::to_string(lines.size() + 1)) + ": ");
        if (!l) return {};
        std::string s = trimmed(*l);
        if (s == "q" && lines.empty()) return {};
        if (s.empty()) {
            if (lines.empty()) { std::cout << paint(Role::Dim, "  The script needs at least one line (or q to stop).") << "\n"; continue; }
            break;
        }
        lines.push_back(s);
    }

    std::cout << "\n  " << paint(Role::Dim, "This is the script:") << "\n";
    for (const auto& l : lines) std::cout << "    " << paint(Role::Translated, l) << "\n";
    auto save = yesNo(ask, "Save it as " + file.u8string() + "?");
    if (!save || !*save) { std::cout << paint(Role::Dim, "  Nothing saved.") << "\n\n"; return {}; }
    {
        std::ofstream out(file, std::ios::binary);
        if (!out) { std::cout << paint(Role::Error, "  Could not write " + file.u8string()) << "\n\n"; return {}; }
        out << "# " << name << ".ps1 - written by the PolyShell wizard\r\n";
        for (const auto& l : lines) out << l << "\r\n";
    }
    std::cout << paint(Role::Ok, "  Saved.") << " " << paint(Role::Dim, "Run it any time with: exec " + name) << "\n";
    auto run = yesNo(ask, "Run it now?", false);
    if (run && *run) return {"exec " + name};
    std::cout << "\n";
    return {};
}

std::vector<std::string> wizardSetHome(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: choose the start folder") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    std::string folder;
    while (true) {
        auto f = question(ask, "1. Which folder should PolyShell start in?", ctx.currentDir,
                          "Press Enter for the folder you are in now. Type 'off' to remove the start folder.");
        if (!f) return {};
        folder = stripQuotes(*f);
        if (folder == "off") return confirmSteps(ask, {"sethome off"});
        if (folder.empty() || folder.find('"') != std::string::npos) { std::cout << paint(Role::Error, "  Please give a folder.") << "\n"; continue; }
        if (!isFolder(folder)) { std::cout << paint(Role::Error, "  This folder does not exist: " + folder) << "\n"; continue; }
        break;
    }
    return confirmSteps(ask, {"sethome " + quotePath(folder)});
}

std::vector<std::string> wizardPassword(const Ask& ask, const Context&) {
    std::cout << "\n  " << bold("Wizard: make a random password") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    int len = 0;
    while (true) {
        auto l = question(ask, "1. How many characters?", "16", "Longer is stronger. 16 is a good start, 20 or more for important accounts.");
        if (!l) return {};
        if (isNumber(*l) && std::stoi(*l) >= 4 && std::stoi(*l) <= 1024) { len = std::stoi(*l); break; }
        std::cout << paint(Role::Error, "  Please type a number between 4 and 1024.") << "\n";
    }
    static const char* const sets[][2] = {
        {"stable", "letters and digits without look-alikes (easy to read out loud)"},
        {"mixed", "upper and lower case letters and digits"},
        {"lower", "lower case letters only"},
        {"digits", "digits only (a PIN)"},
        {"ascii", "everything, including symbols"},
    };
    std::cout << "\n  " << bold("2. Which characters?") << "\n";
    for (size_t i = 0; i < 5; ++i) std::cout << "    " << paint(Role::Accent, std::to_string(i + 1)) << "  " << sets[i][0] << paint(Role::Dim, "   " + std::string(sets[i][1])) << "\n";
    std::string set;
    while (true) {
        auto c = question(ask, "   Your choice", "1");
        if (!c) return {};
        if (isNumber(*c) && std::stoi(*c) >= 1 && std::stoi(*c) <= 5) { set = sets[std::stoi(*c) - 1][0]; break; }
        std::cout << paint(Role::Error, "  Please type 1 to 5.") << "\n";
    }
    return confirmSteps(ask, {"pw " + std::to_string(len) + " " + set});
}

std::vector<std::string> wizardCompare(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: compare two folders") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    std::string a, b;
    for (int i = 0; i < 2; ++i) {
        std::string& dst = i == 0 ? a : b;
        while (true) {
            auto f = question(ask, std::string(i == 0 ? "1. First" : "2. Second") + " folder", i == 0 ? ctx.currentDir : "");
            if (!f) return {};
            dst = stripQuotes(*f);
            if (dst.empty() || dst.find('"') != std::string::npos) { std::cout << paint(Role::Error, "  Please give a folder.") << "\n"; continue; }
            if (!isFolder(dst)) { std::cout << paint(Role::Error, "  This folder does not exist: " + dst) << "\n"; continue; }
            break;
        }
    }
    return confirmSteps(ask, {"compare " + quotePath(a) + " " + quotePath(b)});
}

std::vector<std::string> wizardClone(const Ask& ask, const Context& ctx) {
    std::cout << "\n  " << bold("Wizard: clone this repo onto a server") << "  " << paint(Role::Dim, "(q = stop)") << "\n\n";
    auto word = [&](const std::string& text, const std::string& def, const std::string& hint) -> std::optional<std::string> {
        while (true) {
            auto v = question(ask, text, def, hint);
            if (!v) return std::nullopt;
            if (!v->empty() && v->find_first_of(" \t\"'`$;&|<>") == std::string::npos) return v;
            std::cout << paint(Role::Error, "  Please type one word without spaces or quotes.") << "\n";
        }
    };
    std::string folder = ctx.currentDir;
    while (folder.size() > 1 && (folder.back() == '/' || folder.back() == '\\')) folder.pop_back();
    size_t slash = folder.find_last_of("/\\");
    if (slash != std::string::npos) folder = folder.substr(slash + 1);

    auto host = word("1. Server (user@address)", "root@89.167.25.230", "The machine you log into with ssh.");
    if (!host) return {};
    auto dir = word("2. Folder on the server", "/opt", "The repo lands in a new subfolder of this folder.");
    if (!dir) return {};
    auto owner = word("3. GitHub account", "gilbertzennerdev", "The part before the slash in github.com/ACCOUNT/REPO.");
    if (!owner) return {};
    auto repo = word("4. Repo name", folder, "Default is the name of the current folder.");
    if (!repo) return {};
    return confirmSteps(ask, {"ssh " + *host + " \"cd " + *dir + " && git clone git@github.com:" + *owner + "/" + *repo + ".git\""});
}

struct WizardEntry { const char* id; const char* title; std::vector<std::string> (*run)(const Ask&, const Context&); };

const std::vector<WizardEntry>& wizards() {
    static const std::vector<WizardEntry> w = {
        {"alias", "Short name for a command", wizardAlias},
        {"folder", "Short name for a folder", wizardFolder},
        {"scriptdir", "Teach 'exec' a folder with scripts", wizardScriptDir},
        {"newscript", "Write a new script, line by line", wizardNewScript},
        {"sethome", "Choose the start folder", wizardSetHome},
        {"pw", "Make a random password", wizardPassword},
        {"compare", "Compare two folders", wizardCompare},
        {"clone", "Clone this repo onto a server over ssh", wizardClone},
    };
    return w;
}

}  // namespace

const std::vector<Topic>& topics() {
    static const std::vector<Topic> t = buildTopics();
    return t;
}

const Topic* findTopic(const std::string& idOrNumber) {
    std::string key = lowered(trimmed(idOrNumber));
    const auto& all = topics();
    if (isNumber(key)) {
        size_t n = static_cast<size_t>(std::stoi(key));
        return n >= 1 && n <= all.size() ? &all[n - 1] : nullptr;
    }
    for (const auto& t : all) if (t.id == key) return &t;
    return nullptr;
}

std::vector<std::string> wizardIds() {
    std::vector<std::string> ids;
    for (const auto& w : wizards()) ids.push_back(w.id);
    return ids;
}

void showTopic(const Topic& t) {
    std::cout << "\n  " << bold(t.title) << "\n  " << t.summary << "\n\n";
    for (const auto& l : t.body) printBodyLine(l);
    if (!t.wizard.empty()) {
        std::cout << "\n  " << paint(Role::Dim, "Want it done for you? Type: ") << paint(Role::Typed, "wizard " + t.wizard) << "\n";
    }
    std::cout << "\n";
}

std::vector<std::string> runWizard(const std::string& id, const Ask& ask, const Context& ctx) {
    std::string key = lowered(trimmed(id));
    if (isNumber(key)) {
        size_t n = static_cast<size_t>(std::stoi(key));
        if (n >= 1 && n <= wizards().size()) key = wizards()[n - 1].id;
    }
    for (const auto& w : wizards()) {
        if (key == w.id) return w.run(ask, ctx);
    }
    if (!key.empty()) std::cout << "polyshell: no wizard '" << id << "'.\n";
    std::cout << "\n  " << bold("Wizards") << "  " << paint(Role::Dim, "ask question after question and do the work") << "\n\n";
    for (size_t i = 0; i < wizards().size(); ++i)
        std::cout << "  " << paint(Role::Accent, std::to_string(i + 1)) << "  " << paint(Role::Typed, wizards()[i].id) << paint(Role::Dim, "   " + std::string(wizards()[i].title)) << "\n";
    std::cout << "\n  " << paint(Role::Dim, "Start one with: ") << paint(Role::Typed, "wizard NAME") << "\n\n";
    return {};
}

std::vector<std::string> runMenu(const Ask& ask, const Context& ctx) {
    while (true) {
        printMenu();
        auto in = ask("  your choice: ");
        if (!in) return {};
        std::string s = trimmed(*in);
        if (s.empty() || s == "q" || s == "quit" || s == "exit") return {};
        if (s == "wizard" || s == "wizards" || s == "w") {
            std::cout << "\n";
            for (size_t i = 0; i < wizards().size(); ++i)
                std::cout << "  " << paint(Role::Accent, std::to_string(i + 1)) << "  " << wizards()[i].title << "\n";
            auto pick = ask("  which wizard (number, Enter = back): ");
            if (!pick) return {};
            std::string p = trimmed(*pick);
            if (p.empty()) continue;
            if (!isNumber(p) || std::stoi(p) < 1 || static_cast<size_t>(std::stoi(p)) > wizards().size()) {
                std::cout << paint(Role::Dim, "  please type one of the numbers") << "\n";
                continue;
            }
            auto steps = wizards()[static_cast<size_t>(std::stoi(p)) - 1].run(ask, ctx);
            if (!steps.empty()) return steps;
            continue;
        }
        const Topic* t = findTopic(s);
        if (!t) {
            std::cout << paint(Role::Dim, "  please type one of the numbers (or q to leave)") << "\n";
            continue;
        }
        showTopic(*t);
        if (t->wizard.empty()) {
            auto back = ask(paint(Role::Dim, "  Enter = back to the list, q = leave: "));
            if (!back) return {};
            std::string b = trimmed(*back);
            if (b == "q" || b == "quit") return {};
            continue;
        }
        auto next = ask(paint(Role::Dim, "  w = start the wizard, Enter = back to the list, q = leave: "));
        if (!next) return {};
        std::string n = lowered(trimmed(*next));
        if (n == "q" || n == "quit") return {};
        if (n == "w" || n == "wizard" || n == "y" || n == "yes") {
            auto steps = runWizard(t->wizard, ask, ctx);
            if (!steps.empty()) return steps;
        }
    }
}

}  // namespace explainer
