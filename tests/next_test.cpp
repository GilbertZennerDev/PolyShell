#include "Next.h"

#include <filesystem>
#include <fstream>
#include <iostream>

using namespace nextcmd;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

static std::string first(const std::vector<std::string>& recent, const Probe& p = Probe()) {
    auto s = suggest(recent, p);
    return s.empty() ? "" : s[0].steps[0];
}

int main(int argc, char** argv) {
    // transitions
    check(first({"mkdir proj"}) == "cd proj", "mkdir -> cd into it");
    check(first({"mkdir -p a/b"}) == "cd a/b", "mkdir -p -> cd into it");
    check(first({"git clone https://x.org/foo/bar.git"}) == "cd bar", "git clone -> cd bar");
    check(first({"git clone https://x.org/foo/bar.git mydir"}) == "cd mydir", "git clone with name");
    check(first({"git add -A"}) == "git commit -m {msg}", "git add -> commit");
    check(first({"git commit -m x"}) == "git push", "commit -> push");
    check(first({"git status"}) == "git add -A", "status -> add");
    check(first({"npm install"}) == "npm run build", "npm install -> build");
    check(first({"cmake -S . -B out"}) == "cmake --build out", "cmake configure -> build with same dir");
    check(first({"cmake --build out"}) == "ctest --test-dir out", "build -> ctest");
    check(first({"echo hi > a.txt"}) == "cat a.txt", "echo > file -> cat file");
    check(first({"Set-Location foo"}).size() > 0, "PowerShell cd counts like cd");

    // the folder decides when a cd happened
    {
        Probe p; p.git = true;
        auto s = suggest({"cd repo"}, p);
        bool gs = false;
        for (auto& x : s) gs |= x.steps[0] == "git status";
        check(gs, "cd into git folder -> git status offered");
    }

    // silence: own commands and empty history give nothing
    check(suggest({}, Probe()).empty(), "no history -> nothing");
    check(suggest({"help", "history", "next", "3"}, Probe()).empty(), "own commands are ignored");

    // push is never a first guess that runs without asking
    {
        auto s = suggest({"git commit -m x"}, Probe());
        bool ok = false;
        for (auto& x : s) if (x.steps[0] == "git push") ok = x.confirm;
        check(ok, "git push needs confirmation");
    }
    check(isDestructive("rm -rf x"), "rm destructive");
    check(isDestructive("git reset --hard"), "reset --hard destructive");
    check(isDestructive("sudo git push --force"), "force push destructive");
    check(!isDestructive("git status"), "status harmless");
    check(!isDestructive("ls -la"), "ls harmless");

    // own habit: what followed the command before comes back
    {
        auto s = suggest({"make", "./run.sh", "make"}, Probe());
        check(!s.empty() && s[0].steps[0] == "./run.sh", "habit: make -> ./run.sh");
    }

    // probe
    {
        namespace fs = std::filesystem;
        fs::path d = fs::temp_directory_path() / "polyshell_next_probe";
        fs::remove_all(d);
        fs::create_directories(d / "sub");
        std::ofstream(d / "package.json") << "{}";
        Probe p = probeDir(d.string());
        check(p.node && !p.git && !p.cmake, "probe: package.json -> node only");
        fs::create_directories(d / ".git");
        check(probeDir((d / "sub").string()).git, "probe: sub-folder of a repo is git");
        fs::remove_all(d);
    }

    // goals
    {
        Probe p; p.git = true;
        auto g = goals(p);
        check(!g.empty() && g[0].steps.size() == 2, "goals: git offers save-to-git");
        bool pushConfirm = false;
        for (auto& x : g) for (auto& st : x.steps) if (st == "git push") pushConfirm = x.confirm;
        check(pushConfirm, "goals: publish asks first");
    }

    // replay of the demo days: how often is the real next line within the top 3?
    if (argc > 1) {
        int total = 0, hit = 0;
        for (auto& e : std::filesystem::directory_iterator(argv[1])) {
            if (e.path().filename().string().find("-day.txt") == std::string::npos) continue;
            std::ifstream in(e.path());
            std::vector<std::string> lines, all;
            for (std::string l; std::getline(in, l);) {
                if (l.empty() || l[0] == '#') continue;
                all.push_back(l);
            }
            for (size_t i = 0; i + 1 < all.size(); ++i) {
                lines.push_back(all[i]);
                auto s = suggest(lines, Probe(), 3);
                ++total;
                for (auto& x : s) {
                    std::string st = x.steps[0];
                    if (all[i + 1] == st || all[i + 1].rfind(st.substr(0, st.find(" {msg}")), 0) == 0) { ++hit; break; }
                }
            }
        }
        std::cout << "replay: " << hit << " of " << total << " next lines in the top 3\n";
        check(total > 0, "replay found the workload days");
    }

    if (failures == 0) std::cout << "next_test: all ok\n";
    return failures ? 1 : 0;
}
