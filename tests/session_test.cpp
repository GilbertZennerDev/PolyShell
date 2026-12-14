// Drives a real TerminalSession (and so a real PowerShell) without any window.
#include <filesystem>
#include <iostream>

#include "TerminalSession.h"

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}
static bool has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

int main() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "polyshell_session_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "sub");

    TerminalSession t(dir.string());
    if (!t.waitIdle(15000)) { std::cout << "SKIP: no shell\n"; return 0; }
    check(!t.cwd().empty(), "start folder is known: [" + t.cwd() + "]");
    check(fs::equivalent(t.cwd(), dir), "starts in the configured folder");

    t.submit("echo hello \xC3\xA4\xC3\xB6\xC3\xBC");
    check(t.waitIdle(20000), "echo finishes");
    std::string out = t.plainOutput();
    check(has(out, "> echo hello"), "typed line is echoed");
    check(has(out, "hello"), "output arrives: [" + out + "]");

    t.submit("ls");
    check(t.waitIdle(20000), "ls finishes");
    check(has(t.plainOutput(), "sub"), "ls lists the folder");
    check(has(t.plainOutput(), "\xE2\x86\xB3"), "translation line is shown");

    t.submit("cd sub");
    check(t.waitIdle(20000), "cd finishes");
    check(fs::equivalent(t.cwd(), dir / "sub"), "cwd follows cd: [" + t.cwd() + "]");

    t.submit("Write-Output first");
    t.submit("Write-Output second");
    t.submit("Write-Output third");
    check(t.waitIdle(30000), "queued lines finish");
    out = t.plainOutput();
    size_t a = out.find("first"), b = out.find("second"), c = out.find("third");
    check(a != std::string::npos && b != std::string::npos && c != std::string::npos && a < b && b < c,
          "queued lines run in order and none is lost");

    t.submit("cmd /c exit 3");
    check(t.waitIdle(20000), "failing command finishes");
    check(t.lastExitCode() == 3 && has(t.plainOutput(), "(exit 3)"), "exit code is shown");

    t.submit("clear");
    check(t.waitIdle(20000), "clear finishes");
    check(!has(t.plainOutput(), "hello"), "clear empties the output");

    t.submit("Start-Sleep -Seconds 30");
    for (int i = 0; i < 100 && !t.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(t.busy(), "long command is running");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    t.interrupt();
    check(t.waitIdle(20000), "interrupt ends the long command");
    check(has(t.plainOutput(), "^C"), "interrupt is shown");
    check(fs::equivalent(t.cwd(), dir / "sub"), "folder survives the interrupt: [" + t.cwd() + "]");
    t.submit("Write-Output alive");
    check(t.waitIdle(30000), "terminal works after an interrupt");
    check(has(t.plainOutput(), "alive"), "shell was restarted");

    t.shutdown();
    t.submit("Write-Output nope");
    check(!has(t.plainOutput(), "> Write-Output nope"), "nothing runs after shutdown");

    fs::current_path(fs::temp_directory_path());
    fs::remove_all(dir);
    if (failures == 0) std::cout << "session_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
