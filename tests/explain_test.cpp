#include "Explain.h"

#include <iostream>

using namespace explain;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}
static bool has(const std::vector<Line>& v, const std::string& token, const std::string& part) {
    for (const auto& l : v)
        if (l.token == token && l.meaning.find(part) != std::string::npos) return true;
    return false;
}

int main() {
    auto t = explainCommand("tar -xzf a.tgz");
    check(has(t, "tar", "archives"), "tar program");
    check(has(t, "-xzf", "together"), "combined flag");
    check(has(t, "-x", "extract") && has(t, "-z", "gzip") && has(t, "-f", "file name"), "flag letters");

    auto g = explainCommand("git commit -m \"a b\" && git push");
    check(has(g, "commit", "record"), "git subcommand");
    check(has(g, "-m", "message"), "git flag");
    check(has(g, "\"a b\"", "argument"), "quoted argument stays whole");
    check(has(g, "&&", "worked"), "and operator");
    check(has(g, "push", "upload"), "second command subcommand");

    auto p = explainCommand("cat x.log | grep -i err 2>&1 > out.txt");
    check(has(p, "|", "pipe"), "pipe");
    check(has(p, "-i", "case"), "grep -i");
    check(has(p, "2>&1", "same place"), "2>&1");
    check(has(p, ">", "replaces") && has(p, "out.txt", "file"), "redirect target");

    auto u = explainCommand("frobnicate --x");
    check(has(u, "frobnicate", "not in my list"), "unknown program");

    auto ps = explainCommand("gci -Recurse | sort-object -Descending");
    check(has(ps, "gci", "short for get-childitem"), "alias");
    check(has(ps, "-Recurse", "sub folders"), "PowerShell flag case-insensitive");

    check(has(explainCommand("sudo rm -rf x"), "rm", "delete"), "sudo then program");
    check(has(explainCommand("FOO=1 ls"), "ls", "list"), "env prefix");
    check(explainCommand("").empty(), "empty");

    if (failures == 0) std::cout << "explain_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
