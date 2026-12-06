#include "../src/NewWindow.h"
#include "../src/Config.h"
#include <cstdlib>
#include <iostream>
static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { std::cout << "FAIL: " << what << "\n"; ++failures; } }
int main() {
    newwin::Request r; r.exe = "C:\\x\\polyshell.exe"; r.dir = "C:\\my dir";
    auto plain = newwin::buildArgv(r);
    check(!plain.empty(), "plain argv not empty");
    bool hasCwd = false;
    for (auto& a : plain) if (a.rfind("--cwd=", 0) == 0) hasCwd = true;
    check(hasCwd, "--cwd passed");
    r.inWindowsTerminal = true;
    auto wt = newwin::buildArgv(r);
    check(!wt.empty(), "wt argv not empty");
    std::string cl = newwin::commandLine(wt);
    check(cl.find("my dir") != std::string::npos, "dir kept in command line");
    r.inVSCode = true;
    std::string uri = newwin::vscodeUri(r);
    check(uri == "vscode://gilbertzenner.polyshell-terminal/new?exe=C%3A%5Cx%5Cpolyshell.exe&cwd=C%3A%5Cmy%20dir", "vscode uri encoded");
    check(newwin::buildArgv(r).back() == uri, "vscode argv ends with uri");
    std::cout << (failures ? "FAILED\n" : "newwindow_test OK\n");
    return failures;
}
