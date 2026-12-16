#include "ScriptRunner.h"

#include <filesystem>
#include <fstream>
#include <iostream>

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

int main() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "polyshell-script-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    for (const char* f : {"a.ps1", "b.sh", "c.py", "d.js", "e.bat", "my script.ps1", "f.txt", "G.PS1", "hello.alb"})
        std::ofstream(dir / f) << "x\n";
    const std::string d = dir.string();

    auto call = [&](const std::string& line, bool win) { return scriptCall(line, d, win); };

    auto a = call("a.ps1", true);
    check(a && a->command == "pwsh -NoProfile -File a.ps1", "a.ps1 -> pwsh");
    a = call(".\\a.ps1 -Name x", true);
    check(a && a->command == "pwsh -NoProfile -File .\\a.ps1 -Name x", "args and .\\ kept");
    a = call("./a.ps1", false);
    check(a && (a->missing || a->command == "pwsh -NoProfile -File ./a.ps1"), "./a.ps1 on unix");
    a = call("G.PS1", true);
    check(a && a->command == "pwsh -NoProfile -File G.PS1", "upper case extension");
    a = call("\"my script.ps1\" 1", true);
    check(a && a->command == "pwsh -NoProfile -File \"my script.ps1\" 1", "quoted name with space");
    a = call("b.sh one", true);
    check(a && (a->missing || a->command == "bash b.sh one"), "b.sh -> bash");
    a = call("c.py", true);
    check(a && (a->missing || a->command == "python c.py"), "c.py -> python");
    a = call("d.js", true);
    check(a && (a->missing || a->command == "node d.js"), "d.js -> node");
    a = call("e.bat", true);
    check(a && a->command == "cmd /c e.bat", "e.bat -> cmd on Windows");
    check(!call("e.bat", false), "e.bat ignored on unix");

    a = call("hello.alb 1", true);
    check(a && (a->missing || (a->command.rfind("python \"", 0) == 0 && a->command.find("albus.py\" hello.alb 1") != std::string::npos)),
          "hello.alb -> python albus.py");

    check(!call("f.txt", true), "txt is no script");
    check(!call("missing.ps1", true), "file must exist");
    check(!call("a.ps1 | sort", true), "pipe left to the translator");
    check(!call("a.ps1 && b.sh", true), "chain left to the translator");
    check(!call("python c.py", true), "interpreter already named");
    check(!call("ls", true), "plain command");
    check(!call("", true), "empty line");

    auto in = [&](const std::string& line) { return scriptCallsIn(line, d, true); };
    auto r = in("a.ps1 \"msg (x)\" $env:HOME");
    check(r && r->command == "pwsh -NoProfile -File a.ps1 \"msg (x)\" $env:HOME", "args with parens and $");
    r = in("cd . && a.ps1 -Force");
    check(r && r->command == "cd . && pwsh -NoProfile -File a.ps1 -Force", "after &&");
    r = in("a.ps1 | Select-Object -First 1; b.sh");
    check(r && (r->missing || r->command == "pwsh -NoProfile -File a.ps1 | Select-Object -First 1; bash b.sh"), "pipe and ;");
    r = in("(a.ps1)");
    check(r && r->command == "(pwsh -NoProfile -File a.ps1)", "in parens");
    r = in("\"my script.ps1\" 1 && echo ok");
    check(r && r->command == "pwsh -NoProfile -File \"my script.ps1\" 1 && echo ok", "quoted name in chain");
    check(!in("echo a.ps1"), "script word as argument stays");
    check(!in("pwsh -File a.ps1"), "interpreter already named");
    check(!in("cat f.txt && missing.ps1"), "missing file stays");
    fs::create_directories(dir / "sub");
    std::ofstream(dir / "sub" / "s.ps1") << "x\n";
    r = in("cd sub && s.ps1");
    check(r && r->command == "cd sub && pwsh -NoProfile -File s.ps1", "cd then script in that folder");

    check(interpreterFor(".PS1", true) == "pwsh -NoProfile -File", "interpreterFor");
    check(interpreterFor(".py", false) == "python3", "python3 on unix");
    check(interpreterFor(".xyz", true).empty(), "unknown extension");

    // exec NAME: lookup in the script folders, extension optional.
    fs::path other = dir / "scripts2";
    fs::create_directories(other);
    std::ofstream(other / "deploy.ps1") << "x\n";
    std::ofstream(other / "tool.sh") << "x\n";
    const std::vector<std::string> dirs = {(dir / "nowhere").string(), other.string()};
    auto code = [&](const std::string& line) { return codeScriptLine(line, dirs, d, true); };
    auto cs = code("exec deploy");
    check(cs && *cs == (other / "deploy.ps1").string(), "code deploy -> deploy.ps1 without extension");
    cs = code("exec deploy.ps1 -Force");
    check(cs && *cs == (other / "deploy.ps1").string() + " -Force", "code with extension and args");
    cs = code("exec tool x");
    check(cs && *cs == (other / "tool.sh").string() + " x", "code finds .sh");
    cs = code("exec a");
    check(cs && *cs == (dir / "a.ps1").string(), "code falls back to the current folder");
    check(!code("exec nothing-here"), "unknown name finds nothing");
    check(!code("exec ."), "code . finds nothing");
    check(!code("exec -r deploy"), "option finds nothing");
    check(!code("exec"), "bare exec finds nothing");
    check(!code("execx deploy"), "other program");
    cs = code("exec \"my script\" 1");
    check(cs && *cs == "\"" + (dir / "my script.ps1").string() + "\" 1", "quoted name with space");

    fs::remove_all(dir);
    std::cout << (failures ? "script_test: FAILED\n" : "script_test: ok\n");
    return failures ? 1 : 0;
}
