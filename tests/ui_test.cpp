#include "Friendly.h"
#include "LineEditor.h"
#include "Theme.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static int failures = 0;

static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::cout << "FAIL: " << what << "\n";
        ++failures;
    }
}

int main() {
    {
        std::vector<std::string> h = {"git status", "npm test", "git commit -m x", "ls"};
        check(historySearch(h, "git", h.size()) == 2, "Ctrl+R: newest match first");
        check(historySearch(h, "git", 2) == 0, "Ctrl+R: next older match");
        check(historySearch(h, "git", 0) == h.size(), "Ctrl+R: no older match");
        check(historySearch(h, "commit", h.size()) == 2, "Ctrl+R: substring inside the line");
        check(historySearch(h, "", h.size()) == h.size(), "Ctrl+R: empty query finds nothing");
        check(historySearch(h, "zzz", h.size()) == h.size(), "Ctrl+R: unknown text finds nothing");
    }
    // paint at the different colour levels
    setColorLevelForTest(ColorLevel::Plain);
    check(paint(Role::Ok, "hi") == "hi", "plain paint has no escapes");
    check(gradient("abc") == "abc", "plain gradient has no escapes");
    setColorLevelForTest(ColorLevel::TrueColor);
    check(paint(Role::Ok, "hi").find("38;2;") != std::string::npos, "truecolor uses 38;2");
    setColorLevelForTest(ColorLevel::Basic16);
    check(paint(Role::Ok, "hi").find("38;2;") == std::string::npos, "16 colours avoid truecolor");
    check(paint(Role::Ok, "hi").rfind("\x1b[", 0) == 0, "16 colours still colour");

    // visible width ignores escapes, counts UTF-8 characters once
    setColorLevelForTest(ColorLevel::TrueColor);
    check(visibleWidth(paint(Role::Typed, "abc")) == 3, "width of coloured text");
    check(visibleWidth("\xE2\x9D\xAF x") == 3, "width of UTF-8 text");
    check(visibleWidth(gradient("PolyShell")) == 9, "gradient keeps width");

    // friendly errors
    std::vector<std::string> known = {"grep", "cat", "ls", "Get-ChildItem", "sed"};
    setColorLevelForTest(ColorLevel::Plain);
    auto e1 = friendlyError("bash: grpe: command not found\n", known);
    check(e1 && e1->find("grpe") != std::string::npos && e1->find("grep") != std::string::npos, "did-you-mean for grpe");
    auto e2 = friendlyError("The term 'catt' is not recognized as a name of a cmdlet, function, script file, or executable program.\n", known);
    check(e2 && e2->find("cat") != std::string::npos, "pwsh unknown command");
    auto eg = friendlyError("grpe: Der Begriff „grpe“ wird nicht als Name eines Cmdlets erkannt.\n", known);
    check(eg && eg->find("grep") != std::string::npos, "German pwsh message suggests grep");
    auto e3 = friendlyError("Cannot find path 'C:\\nope' because it does not exist.\n", known);
    check(e3 && e3->find("Not found") != std::string::npos, "missing path");
    check(!friendlyError("hello\nworld\n", known), "normal output untouched");
    check(closestCommands("xyzxyz", known).empty(), "no suggestion for nonsense");
    check(stripAnsi("\x1b[1mhi\x1b[0m") == "hi", "stripAnsi");

    // Tab completion: commands, scripts in the current folder, paths.
    {
        namespace fs = std::filesystem;
        fs::path old = fs::current_path();
        fs::path dir = fs::temp_directory_path() / "polyshell-complete-test";
        fs::remove_all(dir);
        fs::create_directories(dir / "tools");
        for (const char* n : {"deploy.ps1", "deploy-old.sh", "notes.txt", "tools/gen-workloads.ps1"}) std::ofstream((dir / n).string()) << "x";
        fs::current_path(dir);
        LineEditor ed("", {"ls", "dir", "deploy-cmd"});
        auto has = [](const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); };
        auto c1 = ed.completions("dep");
        check(has(c1, "deploy.ps1") && has(c1, "deploy-old.sh") && has(c1, "deploy-cmd"), "first word: script names and commands");
        check(!has(ed.completions("not"), "notes.txt"), "first word: plain .txt is no command");
        check(has(ed.completions("./dep"), "./deploy.ps1"), "./ prefix completes scripts");
        check(has(ed.completions("tools/gen"), "tools/gen-workloads.ps1"), "path prefix completes");
        check(has(ed.completions("cat no"), "notes.txt"), "after a space: any file");
        check(has(ed.completions("ls to"), "tools/"), "folders get a slash");
        check(!has(ed.completions("to"), "tools/"), "first word: no bare folders");
        check(ed.completions("zzz").empty(), "no match, no candidates");

        // The shell's own folder counts, not the process folder; "&&" starts a new command.
        fs::path other = fs::temp_directory_path() / "polyshell-complete-test-b";
        fs::remove_all(other);
        fs::create_directories(other / "scripts");
        for (const char* n : {"rebuild-all.ps1", "notes.md"}) std::ofstream((other / n).string()) << "x";
        std::ofstream((other / "scripts" / "reboot-test.py").string()) << "x";
        LineEditor ed2("", {"ls"});
        ed2.setBaseDir([&]() { return other.string(); });
        ed2.setScriptDirs({(other / "scripts").string()});
        check(has(ed2.completions("reb"), "rebuild-all.ps1"), "reb[tab] finds rebuild-all in the shell's folder");
        check(!has(ed2.completions("reb"), "deploy.ps1"), "process folder is not used");
        check(has(ed2.completions("cd x && reb"), "rebuild-all.ps1"), "after && a command starts");
        check(has(ed2.completions("ls | reb"), "rebuild-all.ps1"), "after | a command starts");
        check(has(ed2.completions("cat no"), "notes.md"), "arguments use the shell's folder");
        auto ex = ed2.completions("exec reb");
        check(has(ex, "rebuild-all") && has(ex, "reboot-test") && ex.size() == 2, "exec <name>: script names without extension");
        check(ed2.completions("exec zzz").empty(), "exec: no match");
        fs::remove_all(other);
        fs::current_path(old);
        fs::remove_all(dir);
    }

    if (failures == 0) std::cout << "ui_test: all passed\n";
    return failures == 0 ? 0 : 1;
}
