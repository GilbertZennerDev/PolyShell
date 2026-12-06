#include "Explainer.h"
#include "Theme.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace explainer;
namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

// Answers come from a list; when it runs dry the user "pressed Ctrl+D" (so a bug cannot loop forever).
static Ask scripted(std::deque<std::string>& answers) {
    return [&answers](const std::string&) -> std::optional<std::string> {
        if (answers.empty()) return std::nullopt;
        std::string a = answers.front();
        answers.pop_front();
        return a;
    };
}

static std::vector<std::string> run(const std::string& wiz, std::deque<std::string> answers, const Context& ctx) {
    return runWizard(wiz, scripted(answers), ctx);
}

int main() {
    setColorLevelForTest(ColorLevel::Plain);

    // topics
    {
        const auto& t = topics();
        check(t.size() >= 10, "enough topics");
        std::vector<std::string> ids;
        for (const auto& x : t) {
            check(!x.id.empty() && !x.title.empty() && !x.summary.empty() && !x.body.empty(), "topic " + x.id + " is filled");
            ids.push_back(x.id);
            if (!x.wizard.empty()) {
                auto w = wizardIds();
                check(std::find(w.begin(), w.end(), x.wizard) != w.end(), "topic " + x.id + " points to an existing wizard");
            }
        }
        std::sort(ids.begin(), ids.end());
        check(std::adjacent_find(ids.begin(), ids.end()) == ids.end(), "topic ids are unique");
        check(findTopic("alias") && findTopic("alias")->id == "alias", "find by id");
        check(findTopic("ALIAS") != nullptr, "id is case-insensitive");
        check(findTopic("1") == &t[0], "find by number");
        check(findTopic("999") == nullptr && findTopic("nonsense") == nullptr, "unknown topic");
        // the alias topic must actually show how to make one
        std::string all;
        for (const auto& l : findTopic("alias")->body) all += l + "\n";
        check(all.find("alias ll=") != std::string::npos && all.find("unalias") != std::string::npos, "alias topic has examples");
    }

    fs::path root = fs::temp_directory_path() / "polyshell-explainer-test";
    fs::remove_all(root);
    fs::create_directories(root / "scripts");
    fs::create_directories(root / "other");
    Context ctx{{(root / "scripts").string()}, (root / "other").string()};

    // alias wizard
    {
        auto s = run("alias", {"gs", "git status", ""}, ctx);
        check(s.size() == 1 && s[0] == "alias gs=git status", "alias wizard builds the line");
        s = run("alias", {"two words", "bad=name", "ll", "\"ls -la\"", "y"}, ctx);
        check(s.size() == 1 && s[0] == "alias ll=ls -la", "alias wizard re-asks for a bad name and strips quotes");
        check(run("alias", {"gs", "git status", "n"}, ctx).empty(), "answering n runs nothing");
        check(run("alias", {"q"}, ctx).empty(), "q stops");
        check(run("alias", {"gs", "q"}, ctx).empty(), "q in the second question stops");
        check(run("alias", {}, ctx).empty(), "Ctrl+D stops");
    }
    // folder shortcut
    {
        auto s = run("folder", {"work", "", ""}, ctx);
        check(s.size() == 1 && s[0] == "cd --alias work \"" + ctx.currentDir + "\"", "folder wizard: Enter takes the current folder");
        s = run("folder", {"1", "C:/does/not/exist", "avs*modern", ""}, ctx);
        check(s.size() == 1 && s[0] == "cd --alias 1 \"avs*modern\"", "folder wizard: missing folder is refused, wildcard is fine");
    }
    // script folder
    {
        auto s = run("scriptdir", {(root / "scripts").string(), ""}, ctx);
        check(s.size() == 2 && s[0].rfind("exec add \"", 0) == 0 && s[1] == "exec list", "scriptdir wizard adds and lists");
    }
    // new script
    {
        auto s = run("newscript", {"cleanup", "git pull", "Get-ChildItem", "", "y", "n"}, ctx);
        fs::path f = root / "scripts" / "cleanup.ps1";
        check(s.empty() && fs::exists(f), "newscript writes the file in the first script folder");
        std::ifstream in(f);
        std::stringstream ss;
        ss << in.rdbuf();
        check(ss.str().find("git pull") != std::string::npos && ss.str().find("Get-ChildItem") != std::string::npos, "newscript has the lines");
        s = run("newscript", {"cleanup", "other", "echo hi", "", "y", "y"}, ctx);
        check(s.size() == 1 && s[0] == "exec other", "existing name is refused, 'run now' returns exec NAME");
        check(fs::exists(root / "scripts" / "other.ps1"), "second script written");
        check(run("newscript", {"nope", "echo x", "", "n"}, ctx).empty() && !fs::exists(root / "scripts" / "nope.ps1"), "declining saves nothing");
        check(run("newscript", {"bad/name", "q"}, ctx).empty(), "bad name is refused");
    }
    // start folder, password, compare
    {
        auto s = run("sethome", {"off", ""}, ctx);
        check(s.size() == 1 && s[0] == "sethome off", "sethome off");
        s = run("sethome", {"", ""}, ctx);
        check(s.size() == 1 && s[0] == "sethome \"" + ctx.currentDir + "\"", "sethome takes the current folder");
        s = run("pw", {"abc", "2", "20", "2", ""}, ctx);
        check(s.size() == 1 && s[0] == "pw 20 mixed", "password wizard");
        s = run("pw", {"", "", ""}, ctx);
        check(s.size() == 1 && s[0] == "pw 16 stable", "password defaults");
        s = run("compare", {(root / "scripts").string(), (root / "other").string(), ""}, ctx);
        check(s.size() == 1 && s[0].rfind("compare \"", 0) == 0, "compare wizard");
    }
    // unknown wizard
    check(run("nothing", {}, ctx).empty(), "unknown wizard returns nothing");
    // wizard by number
    {
        auto s = run("1", {"gs", "git status", ""}, ctx);
        check(s.size() == 1 && s[0] == "alias gs=git status", "wizard by number");
    }

    // the menu
    {
        std::deque<std::string> a = {"1", "w", "gs", "git status", ""};
        auto s = runMenu(scripted(a), ctx);
        check(s.size() == 1 && s[0] == "alias gs=git status", "menu: topic 1 -> wizard -> line");
    }
    {
        std::deque<std::string> a = {"7", "", "zzz", ""};
        check(runMenu(scripted(a), ctx).empty() && a.empty(), "menu: a topic without wizard, a bad entry, then leave");
    }
    {
        std::deque<std::string> a = {"w", "1", "gs", "git status", ""};
        auto s = runMenu(scripted(a), ctx);
        check(s.size() == 1 && s[0] == "alias gs=git status", "menu: wizard list");
    }
    {
        std::deque<std::string> a = {"1", "w", "q", ""};
        check(runMenu(scripted(a), ctx).empty(), "menu: a cancelled wizard returns to the list");
    }

    fs::remove_all(root);
    if (failures == 0) std::cout << "explainer_test: all passed\n";
    return failures == 0 ? 0 : 1;
}
