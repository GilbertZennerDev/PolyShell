// Table-driven regression test for the Bash <-> PowerShell translator.
//
//   translate_test <cases-file>          checks every case, exit 1 on mismatch
//   translate_test --dump <inputs-file>  prints "dir<TAB>input<TAB>output" lines
//                                        (used to snapshot new batches)
//
// Case line format (tab separated, '#' starts a comment):
//   b2p<TAB>bash input<TAB>expected PowerShell
//   p2b<TAB>powershell input<TAB>expected Bash
#include <cctype>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "CommandMap.h"
#include "Environment.h"
#include "Phrases.h"
#include "Translator.h"

namespace {

std::vector<std::string> splitTabs(const std::string& line) {
    std::vector<std::string> parts;
    std::string cur;
    std::stringstream ss(line);
    while (std::getline(ss, cur, '\t')) parts.push_back(cur);
    return parts;
}

bool readLine(std::istream& in, std::string& line) {
    if (!std::getline(in, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
}

} // namespace

int main(int argc, char** argv) {
    bool dump = argc >= 3 && std::string(argv[1]) == "--dump";
    const char* path = dump ? argv[2] : (argc >= 2 ? argv[1] : "translate_cases.txt");
    // --dump <datei> brew: Paketbefehle wie auf einem Mac (brew) statt apt ausgeben
    if (dump && argc >= 4 && std::string(argv[3]) == "brew") setPackageTarget("brew");
    std::ifstream in(path);
    if (!in) {
        std::cerr << "cannot open " << path << "\n";
        return 2;
    }

    int total = 0, failed = 0;

    // Backend shell choice (pure function, so the macOS case is testable here).
    struct { const char* os; std::vector<std::string> shells; const char* want; } shellCases[] = {
        {"macOS", {"pwsh", "zsh", "bash"}, "zsh"},
        {"macOS", {"bash"}, "bash"},
        {"Linux", {"pwsh", "bash", "zsh"}, "bash"},
        {"Windows", {"pwsh", "bash"}, "bash"},
    };
    for (const auto& c : shellCases) {
        ++total;
        if (chooseUnixShell(c.os, c.shells) != c.want) {
            ++failed;
            std::cout << "FAIL chooseUnixShell(" << c.os << ")\n";
        }
    }
    // winget -> brew on macOS (the target is a setting, so it is checked here, not in the case file).
    struct { const char* in; const char* want; } brewCases[] = {
        {"winget install Git.Git", "brew install git"},
        {"winget upgrade --all", "brew upgrade"},
        {"winget uninstall Microsoft.VisualStudioCode", "brew uninstall code"},
        {"winget search python", "brew search python"},
        {"winget list", "brew list"},
        {"winget source update", "brew update"},
    };
    setPackageTarget("brew");
    for (const auto& c : brewCases) {
        ++total;
        std::string got = translateLine(c.in, Direction::PowerShellToBash);
        if (got != c.want) {
            ++failed;
            std::cout << "FAIL brew: " << c.in << "\n  got:  " << got << "\n  want: " << c.want << "\n";
        }
    }
    setPackageTarget(dump && argc >= 4 && std::string(argv[3]) == "brew" ? "brew" : "apt");
    std::string line;
    while (readLine(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        auto parts = splitTabs(line);
        if (parts.size() < 2) continue;
        if (parts[0] == "ph") {
            auto r = phraseToBash(parts[1]);
            std::string got = r ? *r : "<none>";
            if (dump) {
                std::cout << "ph\t" << parts[1] << "\t" << got << "\n";
                continue;
            }
            if (parts.size() < 3) continue;
            ++total;
            if (got != parts[2]) {
                ++failed;
                std::cout << "FAIL [ph] " << parts[1] << "\n  expected: " << parts[2] << "\n  actual:   " << got << "\n";
            }
            continue;
        }
        Direction dir = parts[0] == "b2p" ? Direction::BashToPowerShell : Direction::PowerShellToBash;
        std::string actual = translateLine(parts[1], dir);
        if (dump) {
            std::cout << parts[0] << '\t' << parts[1] << '\t' << actual << "\n";
            continue;
        }
        if (parts.size() < 3) continue;
        ++total;
        if (actual != parts[2]) {
            ++failed;
            std::cout << "FAIL [" << parts[0] << "] " << parts[1] << "\n  expected: " << parts[2]
                      << "\n  actual:   " << actual << "\n";
        }
    }
    if (!dump) std::cout << (total - failed) << "/" << total << " translation cases passed\n";

    // Every command PolyShell knows needs at least one case of its own.
    if (!dump) {
        std::ifstream again(path);
        std::set<std::string> covered[2];
        while (readLine(again, line)) {
            if (line.empty() || line[0] == '#') continue;
            auto parts = splitTabs(line);
            if (parts.size() < 3 || parts[0] == "ph") continue;
            std::stringstream words(parts[1]);
            std::string w;
            std::string prev;
            int side = parts[0] == "b2p" ? 0 : 1;
            // first word of every command in the line (after | && ; ||)
            bool atStart = true;
            while (words >> w) {
                if (atStart) { std::string lw = w; for (auto& ch : lw) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); covered[side].insert(lw); }
                atStart = w == "|" || w == "&&" || w == "||" || w == ";";
            }
        }
        int missing = 0;
        for (int side = 0; side < 2; ++side) {
            Direction dir = side == 0 ? Direction::BashToPowerShell : Direction::PowerShellToBash;
            std::set<std::string> names;
            for (const auto& n : knownCommands(dir)) names.insert(n);
            for (const auto& n : names)
                if (!covered[side].count(n)) {
                    ++missing;
                    std::cout << "NO CASE [" << (side == 0 ? "b2p" : "p2b") << "] " << n << "\n";
                }
        }
        std::cout << (missing == 0 ? "every known command has a case\n" : std::to_string(missing) + " commands without a case\n");
        if (missing > 0) failed = 1;
    }
    return failed == 0 ? 0 : 1;
}
