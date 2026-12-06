#include "LangGuide.h"

#include <iostream>
#include <sstream>

using namespace langguide;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

static std::string top(int purpose, int follow, int priority, int level, int known) {
    Answers a;
    a.purpose = purpose; a.follow = follow; a.priority = priority; a.level = level; a.known = known;
    return recommend(a, 1).at(0).lang;
}

int main() {
    // purpose: 0 web, 1 backend, 2 mobile, 3 desktop, 4 game, 5 data, 6 script, 7 systems, 8 learn
    // priority: 0 quick, 1 fast, 2 maintainable, 3 libraries   level: 0 beginner  known: 0 none
    check(top(0, 1, 0, 1, 0) == "TypeScript", "interactive web app -> TypeScript");
    check(top(2, 1, 0, 1, 0) == "Swift", "iPhone only -> Swift");
    check(top(2, 0, 0, 1, 0) == "Kotlin", "Android only -> Kotlin");
    {
        std::string t = top(2, 2, 0, 1, 0);
        check(t == "Dart" || t == "TypeScript", "both phones -> cross-platform (" + t + ")");
    }
    check(top(5, 1, 3, 1, 0) == "Python", "machine learning -> Python");
    check(top(7, 0, 1, 2, 0) == "C", "microcontroller, speed -> C");
    check(top(4, 2, 0, 1, 0) == "TypeScript", "browser game -> TypeScript");
    check(top(4, 0, 0, 0, 0) == "GDScript", "small 2D game for a beginner -> GDScript");
    check(top(8, 0, 0, 0, 0) == "Python", "learning -> Python");
    {
        std::string t = top(6, 2, 0, 1, 0);
        check(t == "Go" || t == "Rust", "tool for anyone, nothing to install -> single binary (" + t + ")");
    }
    check(top(6, 0, 0, 1, 0) == "Bash / PowerShell" || top(6, 0, 0, 1, 0) == "Python", "chores only for me -> shell or Python");
    check(top(1, 2, 2, 2, 3) == "C#" || top(1, 2, 2, 2, 3) == "Java", "company backend, knows C#/Java -> C# or Java");

    // Known language pulls the result towards it when the fit is close.
    check(top(1, 0, 0, 1, 1) == "Python", "small backend, knows Python -> Python");

    // Every combination yields up to 3 picks, best first, with a reason and a start tip.
    size_t combos = 0;
    for (int p = 0; p < static_cast<int>(purposes().options.size()); ++p)
        for (int f = 0; f < static_cast<int>(followUp(p).options.size()); ++f)
            for (int pr = 0; pr < static_cast<int>(priorities().options.size()); ++pr)
                for (int l = 0; l < static_cast<int>(levels().options.size()); ++l)
                    for (int k = 0; k < static_cast<int>(knownLanguages().options.size()); ++k) {
                        Answers a;
                        a.purpose = p; a.follow = f; a.priority = pr; a.level = l; a.known = k;
                        auto r = recommend(a, 3);
                        ++combos;
                        bool ok = r.size() == 3 || (p == 7 && r.size() == 3);
                        for (size_t i = 0; i < r.size(); ++i) {
                            ok = ok && !r[i].reasons.empty() && !r[i].framework.empty();
                            if (i > 0) ok = ok && r[i - 1].score >= r[i].score;
                        }
                        if (!ok) check(false, "combo " + std::to_string(p) + "," + std::to_string(f) + "," + std::to_string(pr) + "," + std::to_string(l) + "," + std::to_string(k));
                    }
    check(combos > 1000, "all combinations covered");

    // Same answers, same result.
    Answers a; a.purpose = 3; a.follow = 2; a.priority = 2; a.level = 1; a.known = 4;
    auto r1 = recommend(a), r2 = recommend(a);
    check(r1.size() == r2.size() && r1[0].lang == r2[0].lang && r1[0].score == r2[0].score, "deterministic");

    // The interactive part: scripted answers, bad input is asked again, 'q' stops.
    auto runWith = [](std::vector<std::string> answers) {
        std::ostringstream captured;
        std::streambuf* old = std::cout.rdbuf(captured.rdbuf());
        size_t i = 0;
        runGuide([&](const std::string&) -> std::optional<std::string> {
            if (i >= answers.size()) return std::nullopt;
            return answers[i++];
        });
        std::cout.rdbuf(old);
        return captured.str();
    };
    std::string out = runWith({"1", "2", "1", "2", "1"});
    check(out.find("My recommendation") != std::string::npos && out.find("TypeScript") != std::string::npos, "scripted run recommends");
    out = runWith({"x", "99", "0", "1", "2", "1", "2", "1"});
    check(out.find("please type one of the numbers") != std::string::npos && out.find("My recommendation") != std::string::npos, "bad input is asked again");
    out = runWith({"1", "q"});
    check(out.find("My recommendation") == std::string::npos, "q stops without a result");

    if (failures == 0) std::cout << "guide: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
