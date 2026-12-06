#include "Next.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>

namespace nextcmd {

namespace {

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    char quote = 0;
    bool any = false;
    for (char c : s) {
        if (quote) {
            if (c == quote) quote = 0;
            else cur += c;
        } else if (c == '"' || c == '\'') {
            quote = c;
            any = true;
        } else if (c == ' ' || c == '\t') {
            if (any || !cur.empty()) out.push_back(cur);
            cur.clear();
            any = false;
        } else {
            cur += c;
        }
    }
    if (any || !cur.empty()) out.push_back(cur);
    return out;
}

// One command in one dialect: first line only, no sudo, PowerShell cmdlets as their Bash twins.
std::string normalize(const std::string& line) {
    std::string s = trim(line.substr(0, line.find('\n')));
    if (s.rfind("sudo ", 0) == 0) s = trim(s.substr(5));
    size_t sp = s.find(' ');
    std::string head = lower(s.substr(0, sp));
    static const std::map<std::string, std::string> ps = {
        {"set-location", "cd"}, {"get-childitem", "ls"}, {"get-content", "cat"}, {"remove-item", "rm"},
        {"copy-item", "cp"},    {"move-item", "mv"},     {"get-location", "pwd"}, {"new-item", "touch"}};
    auto it = ps.find(head);
    if (it != ps.end()) return it->second + (sp == std::string::npos ? "" : s.substr(sp));
    return s;
}

// PolyShell's own commands and the number shortcuts are not "work", so they never count.
bool isOwnCommand(const std::string& head, const std::string& whole) {
    static const std::set<std::string> own = {"next",  "hints",  "history", "help",   "ideas",   "demo",   "guide",
                                              "theme", "cards",  "clean",   "jobs",   "update",  "clear",  "cls",
                                              "exit",  "quit",   "clear-host", "!!", "unknown-log", "terminal-profile",
                                              "wizard"};
    if (own.count(lower(head))) return true;
    return !whole.empty() && whole.find_first_not_of("0123456789") == std::string::npos;
}

std::string quoteArg(const std::string& a) {
    if (a.find_first_of(" \t&;|<>()$`") == std::string::npos) return a;
    return "\"" + a + "\"";
}

// Last word that is not a flag ("mkdir -p a/b" -> "a/b").
std::string lastArg(const std::vector<std::string>& w) {
    for (size_t i = w.size(); i-- > 1;)
        if (!w[i].empty() && w[i][0] != '-') return w[i];
    return "";
}

std::string family(const std::string& sig) {
    std::string head = sig.substr(0, sig.find(' '));
    if (head == "git") return "git";
    if (head == "npm" || head == "pnpm" || head == "yarn" || head == "node") return "npm";
    if (head == "docker") return "docker";
    if (head == "cmake" || head == "ctest" || head == "make") return "build";
    if (head == "cd" || head == "ls" || head == "mkdir" || head == "cp" || head == "mv" || head == "rm" || head == "touch" ||
        head == "cat" || head == "rmdir" || head == "pwd")
        return "files";
    return head;
}

struct Builder {
    std::vector<Suggestion> out;

    void add(double score, const std::string& why, std::vector<std::string> steps, std::string label = "") {
        Suggestion s;
        s.score = score;
        s.why = why;
        s.steps = std::move(steps);
        s.label = label.empty() ? (s.steps.size() == 1 ? s.steps[0] : s.steps[0] + " ...") : label;
        for (const auto& st : s.steps)
            if (isDestructive(st)) s.confirm = true;
        for (auto& e : out) {
            if (e.steps == s.steps) {  // same idea twice: keep the better score, add a little for agreement
                e.score = std::max(e.score, s.score) + 0.5;
                return;
            }
        }
        out.push_back(std::move(s));
    }
};

}  // namespace

bool isDestructive(const std::string& line) {
    std::string s = lower(normalize(line));
    std::vector<std::string> w = words(s);
    if (w.empty()) return false;
    const std::string& h = w[0];
    static const std::set<std::string> bad = {"rm", "rmdir", "kill", "killall", "pkill", "shred", "dd", "remove-item", "format", "del", "rd"};
    if (bad.count(h)) return true;
    if (h.find("deploy") != std::string::npos || h.find("gship") != std::string::npos) return true;
    auto has = [&](const char* x) { return std::find(w.begin(), w.end(), x) != w.end(); };
    if (h == "git" && w.size() > 1) {
        const std::string& g = w[1];
        if (g == "push" || g == "clean" || g == "rebase" || g == "filter-branch") return true;
        if (g == "reset" && has("--hard")) return true;
        if ((g == "checkout" || g == "restore") && (has(".") || has("--"))) return true;
        if (g == "branch" && (has("-D") || has("-d"))) return true;
        if (has("--force") || has("-f") || has("--force-with-lease")) return true;
    }
    if (h == "docker" && w.size() > 1) {
        const std::string& d = w[1];
        if (d == "rm" || d == "rmi" || d == "prune" || d == "kill") return true;
        if ((d == "system" || d == "volume" || d == "image" || d == "container") && (has("prune") || has("rm"))) return true;
    }
    if ((h == "npm" || h == "pnpm" || h == "yarn") && has("publish")) return true;
    return false;
}

std::string signature(const std::string& line) {
    std::string n = normalize(line);
    std::vector<std::string> w = words(n);
    if (w.empty()) return "";
    if (isOwnCommand(w[0], n)) return "";
    const std::string h = lower(w[0]);
    auto second = [&]() -> std::string {
        for (size_t i = 1; i < w.size(); ++i)
            if (!w[i].empty() && w[i][0] != '-') return lower(w[i]);
        return "";
    };
    if (h == "git" || h == "docker") {
        std::string s = second();
        if (h == "docker" && s == "compose") return "docker compose";
        return s.empty() ? h : h + " " + s;
    }
    if (h == "npm" || h == "pnpm" || h == "yarn") {
        std::string s = second();
        if (s == "i" || s == "add" || s == "ci") s = "install";
        if (s == "run" || s == "run-script") {
            // npm run build -> "npm run build"
            int seen = 0;
            for (size_t i = 1; i < w.size(); ++i) {
                if (w[i].empty() || w[i][0] == '-') continue;
                if (++seen == 2) return "npm run " + lower(w[i]);
            }
            return "npm run";
        }
        if (s == "build" || s == "dev" || s == "start") return "npm run " + s;
        return s.empty() ? "npm" : "npm " + s;
    }
    if (h == "cmake") {
        for (const auto& x : w)
            if (x == "--build") return "cmake --build";
        return "cmake";
    }
    if (h == "echo" || h == "printf") {
        if (n.find('>') != std::string::npos) return "echo >";
        return h;
    }
    if (h == "ls" || h == "dir") return "ls";
    return h;
}

Probe probeDir(const std::string& dir) {
    namespace fs = std::filesystem;
    Probe p;
    std::error_code ec;
    fs::path d = dir.empty() ? fs::current_path(ec) : fs::path(dir);
    auto has = [&](const char* name) { return fs::exists(d / name, ec); };
    p.node = has("package.json");
    p.cmake = has("CMakeLists.txt");
    p.docker = has("Dockerfile") || has("docker-compose.yml") || has("compose.yaml") || has("compose.yml");
    p.python = has("pyproject.toml") || has("requirements.txt") || has("setup.py");
    p.makefile = has("Makefile");
    fs::path up = d;
    for (int i = 0; i < 6 && !up.empty(); ++i) {  // a sub-folder of a repository counts as git too
        if (fs::exists(up / ".git", ec)) {
            p.git = true;
            break;
        }
        fs::path parent = up.parent_path();
        if (parent == up) break;
        up = parent;
    }
    return p;
}

std::vector<Suggestion> suggest(const std::vector<std::string>& recentIn, const Probe& probe, size_t max) {
    // The window: the last 30 real commands.
    std::vector<std::string> recent;
    for (const auto& r : recentIn)
        if (!signature(r).empty()) recent.push_back(normalize(r));
    if (recent.size() > 30) recent.erase(recent.begin(), recent.end() - 30);
    if (recent.empty()) return {};

    const std::string last = recent.back();
    const std::string sig = signature(last);
    const std::vector<std::string> w = words(last);
    Builder b;

    // 1. What usually comes after the last command.
    if (sig == "mkdir") {
        std::string a = lastArg(w);
        if (!a.empty() && a.find_first_of("*?") == std::string::npos) b.add(10, "step into the new folder", {"cd " + quoteArg(a)});
    } else if (sig == "cd") {
        b.add(6, "see what is in here", {"ls"});
        if (probe.git) b.add(7, "this is a git folder", {"git status"});
        if (probe.node) b.add(5, "a Node project", {"npm install"});
        if (probe.cmake) b.add(4, "a CMake project", {"cmake -S . -B build"});
    } else if (sig == "git clone") {
        std::vector<std::string> args;
        bool afterClone = false;
        for (size_t i = 1; i < w.size(); ++i) {
            if (w[i] == "clone") { afterClone = true; continue; }
            if (afterClone && !w[i].empty() && w[i][0] != '-') args.push_back(w[i]);
        }
        std::string name;
        if (args.size() >= 2) {
            name = args[1];
        } else if (args.size() == 1) {
            name = args[0];
            while (!name.empty() && (name.back() == '/' || name.back() == '\\')) name.pop_back();
            size_t cut = name.find_last_of("/\\:");
            if (cut != std::string::npos) name = name.substr(cut + 1);
            if (name.size() > 4 && name.compare(name.size() - 4, 4, ".git") == 0) name.erase(name.size() - 4);
        }
        if (!name.empty()) b.add(10, "step into the cloned repository", {"cd " + quoteArg(name)});
    } else if (sig == "git init") {
        b.add(8, "stage the first files", {"git add -A"});
        b.add(5, "check the state", {"git status"});
    } else if (sig == "git status") {
        b.add(8, "stage what changed", {"git add -A"});
        b.add(5, "see the changes", {"git diff"});
    } else if (sig == "git diff") {
        b.add(7, "stage what you saw", {"git add -A"});
    } else if (sig == "git add") {
        b.add(10, "save the staged files", {"git commit -m {msg}"});
        b.add(4, "check what is staged", {"git status"});
    } else if (sig == "git commit") {
        b.add(7, "send it to the remote", {"git push"});
        b.add(6, "see the result", {"git log --oneline -5"});
        b.add(4, "check the state", {"git status"});
    } else if (sig == "git push") {
        b.add(5, "see the history", {"git log --oneline -5"});
        b.add(4, "check the state", {"git status"});
    } else if (sig == "git pull" || sig == "git merge") {
        b.add(6, "see what came in", {"git log --oneline -5"});
        b.add(5, "check the state", {"git status"});
    } else if (sig == "git checkout" || sig == "git switch" || sig == "git branch") {
        b.add(6, "check the state", {"git status"});
        b.add(4, "see the history", {"git log --oneline -5"});
    } else if (sig == "npm install") {
        b.add(8, "build it", {"npm run build"});
        b.add(6, "start it", {"npm run dev"});
        b.add(5, "run the tests", {"npm test"});
    } else if (sig == "npm run build") {
        b.add(6, "run the tests", {"npm test"});
    } else if (sig == "npm test") {
        if (probe.git) b.add(5, "tests done: look at the changes", {"git status"});
    } else if (sig == "cmake") {
        std::string dir = "build";
        for (size_t i = 0; i + 1 < w.size(); ++i)
            if (w[i] == "-B") dir = w[i + 1];
        b.add(10, "build what was configured", {"cmake --build " + quoteArg(dir)});
    } else if (sig == "cmake --build") {
        std::string dir = "build";
        for (size_t i = 0; i + 1 < w.size(); ++i)
            if (w[i] == "--build") dir = w[i + 1];
        b.add(8, "run the tests", {"ctest --test-dir " + quoteArg(dir)});
    } else if (sig == "docker build") {
        b.add(6, "see the image", {"docker images"});
        b.add(4, "see what runs", {"docker ps"});
    } else if (sig == "docker compose" || sig == "docker run") {
        b.add(7, "see what runs", {"docker ps"});
    } else if (sig == "echo >") {
        std::string target;
        size_t gt = last.rfind('>');
        if (gt != std::string::npos) {
            std::vector<std::string> tw = words(last.substr(gt + 1));
            if (!tw.empty()) target = tw[0] == ">" && tw.size() > 1 ? tw[1] : tw[0];
        }
        if (!target.empty() && target[0] != '&') b.add(8, "check what was written", {"cat " + quoteArg(target)});
    } else if (sig == "touch") {
        b.add(5, "check the file is there", {"ls"});
    } else if (sig == "cp" || sig == "mv" || sig == "rm" || sig == "rmdir") {
        b.add(6, "check the result", {"ls"});
    } else if (sig == "tar" || sig == "unzip" || sig == "curl" || sig == "wget") {
        b.add(3, "see what is here now", {"ls -la"});
    } else if (sig == "ls" && probe.git) {
        b.add(3, "this is a git folder", {"git status"});
    }

    // 2. What happened after the same command earlier in this session (your own habit).
    std::map<std::string, int> followers;
    for (size_t i = 0; i + 1 < recent.size(); ++i) {
        if (signature(recent[i]) != sig) continue;
        const std::string& nxt = recent[i + 1];
        if (nxt == last || isDestructive(nxt)) continue;
        followers[nxt]++;
    }
    for (const auto& [cmd, n] : followers) b.add(2.0 + 2.0 * std::min(n, 3), "after '" + sig + "' you did this before", {cmd});

    // 3. What the folder offers, only if nothing better is known.
    if (b.out.empty()) {
        if (probe.git) b.add(3, "this is a git folder", {"git status"});
        if (probe.node) b.add(2.5, "a Node project", {"npm run dev"});
    }

    // 4. Ties go to the topic you are busy with (most common family in the window).
    std::map<std::string, int> fam;
    for (const auto& r : recent) fam[family(signature(r))]++;
    std::string topic;
    int best = 0;
    for (const auto& [f, n] : fam)
        if (n > best) { best = n; topic = f; }
    for (auto& s : b.out)
        if (family(signature(s.steps[0])) == topic) s.score += 0.25;

    std::stable_sort(b.out.begin(), b.out.end(), [](const Suggestion& x, const Suggestion& y) { return x.score > y.score; });
    if (b.out.size() > max) b.out.resize(max);
    return b.out;
}

std::vector<Suggestion> goals(const Probe& probe) {
    Builder b;
    if (probe.git) {
        b.add(5, "stage everything and commit", {"git add -A", "git commit -m {msg}"}, "Save my work to git");
        b.add(4.9, "commit, then send it (asks first)", {"git add -A", "git commit -m {msg}", "git push"}, "Save and publish");
        b.add(4.8, "what changed since the last commit", {"git status", "git diff --stat"}, "What changed?");
        b.add(4.7, "the last ten commits", {"git log --oneline -10"}, "Show the history");
    }
    if (probe.node) {
        b.add(4.6, "install, then build", {"npm install", "npm run build"}, "Install and build");
        b.add(4.5, "start the dev server", {"npm run dev"}, "Start the dev server");
        b.add(4.4, "run the tests", {"npm test"}, "Run the tests");
    }
    if (probe.cmake)
        b.add(4.3, "configure, build, test", {"cmake -S . -B build", "cmake --build build", "ctest --test-dir build"}, "Build and test");
    if (probe.python) b.add(4.2, "run the tests", {"python -m pytest"}, "Run the tests");
    if (probe.makefile) b.add(4.1, "run make", {"make"}, "Run make");
    if (probe.docker) b.add(4.0, "what runs right now", {"docker ps"}, "Containers running?");
    b.add(3.0, "everything in this folder", {"ls -la"}, "What is in this folder?");
    return b.out;
}

}  // namespace nextcmd
