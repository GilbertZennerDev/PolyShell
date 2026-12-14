#include <iostream>

#include "AnsiBuffer.h"
#include "InputHistory.h"
#include "LineRouter.h"
#include "TabComplete.h"

#include <filesystem>
#include <fstream>

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

static void ownChecks() {
    for (const char* l : {"cd --reindex", "cd --alias", "cd Farm", "go", "lorem 5", "pw", "history", "help", "theme", "explain ls", "alias", "jobs", "hints on"})
        check(isOwnCommand(l), std::string("own command: ") + l);
    for (const char* l : {"cd ..", "cd ~", "cd /tmp", "cd -", "ls", "go build", "echo hi", "hints", "cd C:\\x"})
        check(!isOwnCommand(l), std::string("not an own command: ") + l);
    check(routeLine("cd --reindex").action == Routed::Action::Own, "route: cd --reindex is Own");
    check(routeLine("go Farm").action == Routed::Action::Own, "route: go Farm becomes cd Farm (Own)");
}

int main() {
    ownChecks();
    // router
    check(routeLine("   ").action == Routed::Action::Nothing, "blank line does nothing");
    check(routeLine("clear").action == Routed::Action::Clear, "clear clears");
    check(routeLine("cls").action == Routed::Action::Clear, "cls clears");
    Routed ls = routeLine("ls -la");
    check(ls.action == Routed::Action::Run && ls.command.find("Get-ChildItem") != std::string::npos, "ls becomes Get-ChildItem: " + ls.command);
    check(!ls.notes.empty() && ls.notes[0].rfind("\xE2\x86\xB3 ", 0) == 0, "translation shows a arrow line");
    Routed ps = routeLine("Get-Process | Select-Object -First 1");
    check(ps.command == "Get-Process | Select-Object -First 1" && ps.notes.empty(), "PowerShell passes through unchanged");
    Routed go = routeLine("go build");
    check(go.command.rfind("cd", 0) != 0 && go.command.rfind("Set-Location", 0) != 0, "go build stays a Go tool call: " + go.command);
    Routed goCd = routeLine("Go src");
    check(goCd.command.rfind("cd", 0) == 0 || goCd.command.rfind("Set-Location", 0) == 0, "go src is a cd: " + goCd.command);

    // ansi buffer
    AnsiBuffer b;
    b.feed("plain\r\n\x1b[31mred\x1b[0m done\n");
    check(b.lines().size() == 3, "two lines plus the open one");
    check(b.lines()[1].size() == 2 && b.lines()[1][0].fg == 0xcd3131 && b.lines()[1][1].fg == -1, "red then default span");
    check(b.plain() == "plain\nred done\n", "plain text has no escapes");
    AnsiBuffer c;
    c.feed("a\x1b[3");
    c.feed("8;2;1;2;3mX");
    check(c.lines()[0].size() == 2 && c.lines()[0][1].fg == 0x010203 && c.lines()[0][1].text == "X", "escape split across chunks");
    AnsiBuffer d(3);
    d.feed("1\n2\n3\n4\n5\n");
    check(d.lines().size() == 3, "line cap holds");
    d.clear();
    check(d.plain().empty(), "clear empties");
    AnsiBuffer u;
    u.feed("\xC3\xA4\xC3\xB6\xC3\xBC \xE2\x86\xB3");
    check(u.plain() == "\xC3\xA4\xC3\xB6\xC3\xBC \xE2\x86\xB3", "UTF-8 survives");

    // history
    InputHistory h;
    check(h.up("x") == "x", "empty history keeps the text");
    h.add("one"); h.add("two"); h.add("two");
    check(h.items().size() == 2, "duplicates are skipped");
    check(h.up("draft") == "two", "up gives the latest");
    check(h.up("two") == "one", "up again goes back");
    check(h.up("one") == "one", "stops at the oldest");
    check(h.down("one") == "two", "down goes forward");
    check(h.down("two") == "draft", "down returns the draft");

    // tab completion
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / "polyshell_tab_test";
    fs::remove_all(tmp);
    fs::create_directories(tmp / "Documents");
    fs::create_directories(tmp / "Downloads");
    std::ofstream(tmp / "notes.txt") << "x";
    std::string cwd = tmp.string();
    check(completeWord("cat no", cwd) == "cat notes.txt", "unique file completes: " + completeWord("cat no", cwd));
    check(completeWord("cd Doc", cwd) == "cd Documents/", "unique folder gets a separator");
    check(completeWord("cd Do", cwd) == "cd Do", "ambiguous stays at the common prefix");
    std::vector<std::string> m;
    completeWord("cd Do", cwd, &m);
    check(m.size() == 2, "both matches are listed");
    check(completeWord("cd NOTES", cwd) == "cd notes.txt", "matching ignores case");
    check(completeWord("cd zzz", cwd) == "cd zzz", "no match changes nothing");
    check(completeWord("cd Documents/", cwd) == "cd Documents/", "empty prefix inside a folder keeps the line");
    fs::remove_all(tmp);

    if (failures == 0) std::cout << "gui_core_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
