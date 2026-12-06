#include "LangGuide.h"

#include "Theme.h"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <map>

namespace langguide {
namespace {

// Strengths per language, 0-5.  build = fast to get something running, run = speed at
// runtime, learn = easy first language, maint = stays manageable when big or long-lived,
// jobs = many libraries, answers online and jobs.
struct Traits { int build, run, learn, maint, jobs; };

const std::map<std::string, Traits>& traits() {
    static const std::map<std::string, Traits> t = {
        {"Python", {5, 2, 5, 3, 5}},      {"TypeScript", {4, 3, 3, 4, 5}}, {"Java", {3, 4, 2, 5, 5}},
        {"Kotlin", {4, 4, 3, 5, 3}},      {"Swift", {4, 4, 3, 4, 2}},      {"C#", {4, 4, 3, 5, 4}},
        {"C", {1, 5, 1, 2, 3}},           {"C++", {1, 5, 1, 2, 4}},        {"Rust", {2, 5, 1, 5, 2}},
        {"Go", {4, 4, 4, 4, 4}},          {"Dart", {4, 3, 4, 4, 2}},       {"R", {4, 2, 3, 2, 2}},
        {"GDScript", {5, 2, 5, 2, 1}},    {"Bash / PowerShell", {5, 1, 3, 1, 3}},
    };
    return t;
}

// How well a language fits a purpose (0-10), what to start with, and why.
struct Fit { const char* lang; int fit; const char* framework; const char* why; };

const std::vector<std::vector<Fit>>& fits() {
    static const std::vector<std::vector<Fit>> t = {
        /* 0 website / web app in the browser */ {
            {"TypeScript", 10, "React, Vue or Svelte with Vite", "browsers run JavaScript; TypeScript adds safety on top"},
            {"C#", 4, "Blazor", "web pages in C# if the rest of your stack is .NET"},
            {"Dart", 4, "Flutter Web", "one code base for web and apps"},
            {"Rust", 3, "Leptos or Yew (WebAssembly)", "only worth it for heavy computation in the page"},
            {"Python", 3, "Streamlit or Reflex", "quick data dashboards, not full websites"},
        },
        /* 1 server / API / backend */ {
            {"Go", 9, "standard library + chi", "simple, fast, one file to deploy"},
            {"C#", 9, "ASP.NET Core", "mature, fast, great tooling"},
            {"TypeScript", 8, "Node with Fastify or NestJS", "same language as your front end"},
            {"Python", 8, "FastAPI or Django", "quickest to write, huge library choice"},
            {"Java", 8, "Spring Boot", "the safe choice for big companies and long-lived systems"},
            {"Kotlin", 7, "Ktor or Spring Boot", "Java's world with nicer syntax"},
            {"Rust", 7, "Axum", "top speed and safety, slower to write"},
        },
        /* 2 mobile app */ {
            {"Kotlin", 9, "Jetpack Compose (Android)", "the official language for Android"},
            {"Swift", 9, "SwiftUI (iPhone/iPad)", "the official language for Apple devices"},
            {"Dart", 8, "Flutter (Android + iPhone)", "one code base for both phones"},
            {"TypeScript", 7, "React Native or Expo (Android + iPhone)", "one code base, web skills carry over"},
            {"C#", 6, ".NET MAUI", "one code base if you live in .NET"},
        },
        /* 3 desktop program */ {
            {"C#", 9, "WPF/WinUI (Windows) or Avalonia (all)", "the natural choice for Windows programs"},
            {"TypeScript", 7, "Electron or Tauri", "web skills become a desktop app"},
            {"C++", 7, "Qt", "native speed on every system"},
            {"Rust", 6, "Tauri or egui", "small, fast programs"},
            {"Java", 6, "JavaFX", "runs anywhere Java runs"},
            {"Dart", 6, "Flutter desktop", "one code base with mobile"},
            {"Kotlin", 5, "Compose Multiplatform", "Android skills reused on desktop"},
            {"Swift", 5, "SwiftUI (Mac only)", "best choice if it is Mac-only"},
            {"Python", 5, "PySide or Tkinter", "fine for small tools, not for polished products"},
        },
        /* 4 game */ {
            {"C#", 9, "Unity", "the most used engine for indie and mobile games"},
            {"C++", 9, "Unreal Engine", "top-end 3D games and engines"},
            {"GDScript", 8, "Godot", "simple, free, made for small games"},
            {"TypeScript", 5, "Phaser", "games that run in the browser"},
            {"Rust", 5, "Bevy", "modern engine, young ecosystem"},
            {"Python", 4, "pygame", "good for learning, not for shipping"},
        },
        /* 5 data analysis / machine learning */ {
            {"Python", 10, "pandas, scikit-learn, PyTorch, Jupyter", "the standard for data and ML"},
            {"R", 8, "tidyverse, ggplot2", "made for statistics and charts"},
            {"Java", 4, "Apache Spark", "large data pipelines"},
            {"Rust", 3, "Polars", "very fast tables, small ecosystem"},
            {"TypeScript", 3, "Observable Plot / D3", "charts for the web"},
        },
        /* 6 script / automation / command-line tool */ {
            {"Python", 9, "argparse or Typer", "quick to write, readable, runs everywhere with Python"},
            {"Bash / PowerShell", 8, "the shell you already have (PolyShell translates between them)", "best for small file and system chores"},
            {"Go", 8, "cobra", "one executable, nothing to install on the target"},
            {"Rust", 7, "clap", "one fast executable, more effort to write"},
            {"TypeScript", 5, "Node with commander", "fine if you already live in Node"},
            {"C#", 5, ".NET single-file publish", "good on Windows"},
        },
        /* 7 systems / embedded / maximum performance */ {
            {"C", 9, "plain C with a Makefile or CMake", "tiny and everywhere: microcontrollers, kernels"},
            {"Rust", 9, "Cargo", "systems code without whole classes of memory bugs"},
            {"C++", 9, "CMake", "huge existing ecosystem: engines, finance, tools"},
            {"Go", 5, "standard library", "network services and tools, not hardware"},
        },
        /* 8 learning to program */ {
            {"Python", 10, "just the interpreter and a notebook", "readable, results after minutes"},
            {"TypeScript", 6, "a browser and VS Code", "you see what you build right away"},
            {"GDScript", 5, "Godot", "learn by making small games"},
            {"Go", 5, "the Go tour", "small language, little to unlearn"},
            {"C#", 5, "Unity or the .NET console", "strict but friendly, good tooling"},
            {"Bash / PowerShell", 4, "your terminal", "useful from day one for daily chores"},
            {"C", 4, "a compiler and a text editor", "teaches how the machine really works (harder)"},
        },
    };
    return t;
}

Question make(const std::string& text, std::vector<Option> options) { return Question{text, std::move(options)}; }

}  // namespace

const Question& purposes() {
    static const Question q = make("What are you building?",
        {{"A website or web app (runs in the browser)", {}},
         {"The server side of something (API, backend)", {}},
         {"A mobile app", {}},
         {"A desktop program", {}},
         {"A game", {}},
         {"Data analysis or machine learning", {}},
         {"A script, automation or command-line tool", {}},
         {"Systems / embedded / maximum performance", {}},
         {"I want to learn programming", {}}});
    return q;
}

const Question& followUp(int purpose) {
    static const std::vector<Question> q = {
        make("What kind of site?",
             {{"Mostly content and forms (blog, shop, company site)", {{"TypeScript", 1}}},
              {"An interactive app (dashboards, editors, lots of clicks)", {{"TypeScript", 2}}},
              {"Small data dashboard for my own use", {{"Python", 6}}}}),
        make("How big will the load and the team get?",
             {{"Small: one person, few users", {{"Python", 3}, {"TypeScript", 2}, {"Go", 1}}},
              {"Many users, I want it cheap to run", {{"Go", 3}, {"C#", 2}, {"Rust", 2}, {"Java", 1}}},
              {"A company system with a team for years", {{"Java", 3}, {"C#", 3}, {"Kotlin", 2}, {"Go", 1}}}}),
        make("Which phones?",
             {{"Android only", {{"Kotlin", 4}, {"Java", 1}}},
              {"iPhone only", {{"Swift", 5}}},
              {"Both, with one code base", {{"Dart", 3}, {"TypeScript", 3}, {"C#", 1}}}}),
        make("Which systems?",
             {{"Windows only", {{"C#", 3}}},
              {"Mac only", {{"Swift", 5}}},
              {"Windows, Mac and Linux", {{"TypeScript", 2}, {"Dart", 2}, {"C++", 1}, {"Rust", 1}}}}),
        make("What kind of game?",
             {{"Small 2D game", {{"GDScript", 4}, {"C#", 1}}},
              {"Big 3D game", {{"C++", 4}, {"C#", 2}}},
              {"Game in the browser", {{"TypeScript", 12}, {"GDScript", 1}}}}),
        make("What exactly?",
             {{"Explore data, make charts, statistics", {{"R", 2}, {"Python", 1}}},
              {"Machine learning / AI models", {{"Python", 5}}},
              {"Process big data in pipelines", {{"Java", 3}, {"Rust", 1}, {"Go", 1}}}}),
        make("Who will run it?",
             {{"Only me", {{"Bash / PowerShell", 3}, {"Python", 1}}},
              {"Colleagues with the same tools as me", {{"Python", 2}, {"Bash / PowerShell", 1}}},
              {"Anyone, with nothing to install", {{"Go", 5}, {"Rust", 5}, {"C#", 1}}}}),
        make("What is it for?",
             {{"A microcontroller / device without an operating system", {{"C", 5}, {"Rust", 2}}},
              {"A fast program or library for normal computers", {{"Rust", 2}, {"C++", 2}}},
              {"A network service or tool", {{"Go", 5}}}}),
        make("What draws you in?",
             {{"Automating my own chores", {{"Python", 1}, {"Bash / PowerShell", 3}}},
              {"Building websites", {{"TypeScript", 4}}},
              {"Making games", {{"GDScript", 4}, {"C#", 1}}},
              {"Understanding how computers really work", {{"C", 4}, {"Rust", 1}}}}),
    };
    return q[static_cast<size_t>(std::clamp(purpose, 0, static_cast<int>(q.size()) - 1))];
}

const Question& priorities() {
    static const Question q = make("What matters most to you?",
        {{"Getting it working quickly", {}},
         {"Running fast / using little memory", {}},
         {"Staying maintainable (big project, team, many years)", {}},
         {"Many libraries, answers online and jobs", {}}});
    return q;
}

const Question& levels() {
    static const Question q = make("How much programming have you done?",
        {{"Next to none", {}}, {"Some projects", {}}, {"I am experienced", {}}});
    return q;
}

const Question& knownLanguages() {
    static const Question q = make("Is there a language you already know well? (it gets a bonus: using what you know beats a perfect pick)",
        {{"None", {}},
         {"Python", {{"Python", 5}}},
         {"JavaScript / TypeScript", {{"TypeScript", 5}, {"Dart", 1}}},
         {"C# or Java", {{"C#", 5}, {"Java", 5}, {"Kotlin", 3}}},
         {"C or C++", {{"C", 5}, {"C++", 5}, {"Rust", 2}, {"Go", 1}}},
         {"Swift or Kotlin", {{"Swift", 5}, {"Kotlin", 5}, {"Java", 2}}},
         {"Something else", {}}});
    return q;
}

std::vector<Pick> recommend(const Answers& a, size_t count) {
    const auto& table = fits();
    const size_t p = static_cast<size_t>(std::clamp(a.purpose, 0, static_cast<int>(table.size()) - 1));
    const Question& fq = followUp(static_cast<int>(p));
    const Option& follow = fq.options[static_cast<size_t>(std::clamp(a.follow, 0, static_cast<int>(fq.options.size()) - 1))];
    const Option& known = knownLanguages().options[static_cast<size_t>(std::clamp(a.known, 0, static_cast<int>(knownLanguages().options.size()) - 1))];
    const int prio = std::clamp(a.priority, 0, 3);
    const int level = std::clamp(a.level, 0, 2);
    static const char* prioName[4] = {"getting it working quickly", "runtime speed", "staying maintainable", "libraries, help and jobs"};

    auto bonusOf = [](const Option& o, const std::string& lang) {
        for (const auto& b : o.bonus) if (b.first == lang) return b.second;
        return 0;
    };

    std::vector<Pick> picks;
    for (const Fit& f : table[p]) {
        const Traits& t = traits().at(f.lang);
        const int attr = prio == 0 ? t.build : prio == 1 ? t.run : prio == 2 ? t.maint : t.jobs;
        const int fb = bonusOf(follow, f.lang);
        const int kb = bonusOf(known, f.lang);
        const double learnTerm = level == 0 ? t.learn * 2.0 : level == 1 ? t.learn * 0.5 : 0.0;

        Pick pick;
        pick.lang = f.lang;
        pick.framework = f.framework;
        pick.score = f.fit * 3.0 + attr * 2.0 + learnTerm + fb * 1.5 + kb * 1.5;

        pick.reasons.push_back(std::string("Fits your project: ") + f.why + ".");
        if (fb > 0) pick.reasons.push_back("Matches your answer \"" + follow.label + "\".");
        if (attr >= 4) pick.reasons.push_back(std::string("Strong at what you care about (") + prioName[prio] + ").");
        else if (attr <= 2) pick.reasons.push_back(std::string("Trade-off: weaker at ") + prioName[prio] + ".");
        if (level == 0 && t.learn >= 4) pick.reasons.push_back("Gentle to start with as a beginner.");
        else if (level == 0 && t.learn <= 2) pick.reasons.push_back("Steep start for a beginner - expect a harder first months.");
        if (kb > 0) pick.reasons.push_back("You already know it or a close relative, so you start faster.");
        picks.push_back(std::move(pick));
    }
    std::stable_sort(picks.begin(), picks.end(), [](const Pick& x, const Pick& y) { return x.score > y.score; });
    if (picks.size() > count) picks.resize(count);
    return picks;
}

void runGuide(const Ask& ask) {
    std::cout << "\n  " << bold("Which language for your project?") << "  "
              << paint(Role::Dim, "5 quick questions, a fixed score table, no AI. Number + Enter, 'q' to stop.") << "\n\n";

    // Returns the chosen index, or -1 if the user stopped.
    auto choose = [&](const Question& q) -> int {
        std::cout << "  " << bold(q.text) << "\n";
        for (size_t i = 0; i < q.options.size(); ++i)
            std::cout << "    " << paint(Role::Typed, std::to_string(i + 1)) << "  " << q.options[i].label << "\n";
        while (true) {
            auto in = ask("  your choice (1-" + std::to_string(q.options.size()) + "): ");
            if (!in) return -1;
            std::string s = *in;
            s.erase(0, s.find_first_not_of(" \t"));
            size_t last = s.find_last_not_of(" \t");
            s = last == std::string::npos ? std::string() : s.substr(0, last + 1);
            if (s == "q" || s == "quit" || s == "exit") return -1;
            if (!s.empty() && s.size() <= 2 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
                int n = std::stoi(s);
                if (n >= 1 && n <= static_cast<int>(q.options.size())) {
                    std::cout << "\n";
                    return n - 1;
                }
            }
            std::cout << paint(Role::Dim, "  please type one of the numbers") << "\n";
        }
    };

    Answers a;
    if ((a.purpose = choose(purposes())) < 0) return;
    if ((a.follow = choose(followUp(a.purpose))) < 0) return;
    if ((a.priority = choose(priorities())) < 0) return;
    if ((a.level = choose(levels())) < 0) return;
    if ((a.known = choose(knownLanguages())) < 0) return;

    std::vector<Pick> picks = recommend(a, 3);
    std::cout << "  " << bold("My recommendation") << "\n\n";
    for (size_t i = 0; i < picks.size(); ++i) {
        std::cout << "  " << paint(Role::Typed, std::to_string(i + 1) + ".") << " " << bold(picks[i].lang) << "  "
                  << paint(Role::Dim, "start with: " + picks[i].framework) << "\n";
        for (const auto& r : picks[i].reasons) std::cout << "       " << paint(Role::Dim, "- " + r) << "\n";
        std::cout << "\n";
    }
    if (picks.size() > 1 && picks[0].score - picks[1].score < 3.0)
        std::cout << "  " << paint(Role::Dim, "#1 and #2 are a close call: either is a good choice, pick the one you like more.") << "\n\n";
    std::cout << "  " << paint(Role::Dim, "A rule of thumb from your answers, not a verdict. A language you enjoy and a team that knows it often beat a 'better' one.") << "\n\n";
}

}  // namespace langguide
