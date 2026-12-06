#include "CommandClean.h"

#include <iostream>
#include <string>
#include <vector>

static int failures = 0;

static void expect(const std::string& in, const std::string& want) {
    std::string got = cleanCommand(in);
    if (got != want) {
        std::cout << "FAIL: [" << in << "] -> [" << got << "], wanted [" << want << "]\n";
        ++failures;
    }
}

int main() {
    // 1-5 characters
    expect("\xEF\xBB\xBF" "ls", "ls");
    expect("ls\xE2\x80\x8B -la", "ls -la");
    expect("ls\xC2\xA0-la", "ls -la");
    expect("ls\t-la", "ls -la");
    expect("ls    -la   src", "ls -la src");
    expect("echo \xE2\x80\x9Chi\xE2\x80\x9D", "echo \"hi\"");
    expect("echo \xE2\x80\x98hi\xE2\x80\x99", "echo 'hi'");
    expect("ls \xE2\x80\x93" "la", "ls -la");
    expect("git --version", "git --version");
    expect("git \xE2\x80\x94version", "git --version");
    expect("echo a \xE2\x80\x93 b", "echo a \xE2\x80\x93 b"); // dash between words stays
    // wrappers
    expect("```bash", "");
    expect("`ls -la`", "ls -la");
    expect("$ git status", "git status");
    expect("% ls", "ls");
    expect("PS C:\\Users\\me> Get-ChildItem", "Get-ChildItem");
    expect("C:\\Users\\me> dir", "dir");
    expect("me@box:~/src$ ls -la", "ls -la");
    expect("$HOME", "$HOME");
    expect("$x = 1", "$x = 1");
    // glued / typo / caps / repeat
    expect("cd..", "cd ..");
    expect("cd/", "cd /");
    expect("ls-la", "ls -la");
    expect("rm-rf build", "rm -rf build");
    expect("git-lfs install", "git-lfs install");
    expect("LS -la", "ls -la");
    expect("CD ..", "cd ..");
    expect("gti status", "git status");
    expect("claer", "clear");
    expect("cat a.txt | grpe x", "cat a.txt | grep x");
    expect("ls && cta f", "ls && cat f");
    expect("git git status", "git status");
    expect("sudo sudo apt update", "sudo apt update");
    expect("git comit -m \"x\"", "git commit -m \"x\"");
    expect("git stauts", "git status");
    expect("git psuh origin main", "git push origin main");
    expect("git add.", "git add .");
    expect("npm instal", "npm install");
    // must stay untouched
    expect("echo \"gti  comit\"", "echo \"gti  comit\"");
    expect("echo 'a    b'", "echo 'a    b'");
    expect("cd -", "cd -");
    expect("cd ..", "cd ..");
    expect("ls 2>&1 | grep x", "ls 2>&1 | grep x");
    expect("rm -rf /tmp/x", "rm -rf /tmp/x");
    expect("cd C:\\", "cd C:\\");
    expect("list files", "list files");
    expect("exti", "exit");
    expect("git-lfs track", "git-lfs track");

    std::vector<std::string> fixes;
    cleanCommand("  gti   status", &fixes);
    if (fixes.size() != 2) { std::cout << "FAIL: fixes list size " << fixes.size() << "\n"; ++failures; }
    fixes.clear();
    cleanCommand("  ls  ", &fixes);
    if (!fixes.empty()) { std::cout << "FAIL: plain trim must not report\n"; ++failures; }

    if (failures == 0) std::cout << "clean_test: all passed\n";
    return failures == 0 ? 0 : 1;
}
