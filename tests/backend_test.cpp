#include "ShellBackend.h"

#include <iostream>

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

int main() {
    ShellBackend sh = ShellBackend::forPowerShell();
    if (!sh.start()) { std::cout << "SKIP: no PowerShell\n"; return 0; }

    std::string out = sh.run("Write-Output hello");
    check(out == "hello\r\n" || out == "hello\n", "plain output stays clean: [" + out + "]");
    check(sh.lastExitCode() == 0, "success is 0");

    sh.run("cmd /c exit 3");
    check(sh.lastExitCode() == 3, "native exit code 3, got " + std::to_string(sh.lastExitCode()));

    sh.run("Get-Item C:\\this\\does\\not\\exist -ErrorAction Stop");
    check(sh.lastExitCode() == 1, "failing cmdlet is 1, got " + std::to_string(sh.lastExitCode()));

    sh.run("Write-Output fine");
    check(sh.lastExitCode() == 0, "success after native failure is 0 (no stale code), got " + std::to_string(sh.lastExitCode()));

    sh.run("cmd /c exit 2");
    sh.run("Get-Date | Out-Null");
    check(sh.lastExitCode() == 0, "cmdlet after failed native is 0, got " + std::to_string(sh.lastExitCode()));

    std::string cwd = sh.run("(Get-Location).Path");
    check(!cwd.empty() && cwd.find("__POLYSHELL") == std::string::npos, "cwd query is clean: [" + cwd + "]");
    check(sh.lastExitCode() == 0, "cwd query is 0");

    std::string streamed;
    sh.run("Write-Output a; Write-Output b", [&](const std::string& c) { streamed += c; });
    check(streamed.find("a") != std::string::npos && streamed.find("__POLYSHELL") == std::string::npos,
          "streamed output has no marker: [" + streamed + "]");

    if (failures == 0) std::cout << "backend_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
