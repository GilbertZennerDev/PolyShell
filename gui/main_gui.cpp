// PolyShell window: parallel terminals (tiled) + a permanent suggestion sidebar.
// Reuses the console shell's Translator, ShellBackend and Next; only the surface is new.
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Next.h"
#include "ShellBackend.h"
#include "Translator.h"
#include "Util.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

namespace {

constexpr size_t kMaxOutput = 200000;  // bytes kept per terminal

// Removes ANSI escape sequences; ImGui text shows plain characters only.
std::string stripAnsi(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && !(s[i] >= '@' && s[i] <= '~')) ++i;
        } else if (s[i] != '\r') {
            out += s[i];
        }
    }
    return out;
}

struct Terminal {
    explicit Terminal(int n) : id(n), backend(ShellBackend::forPowerShell()) { backend.start(); }
    ~Terminal() {
        if (worker.joinable()) worker.join();
    }

    int id;
    ShellBackend backend;
    std::mutex mu;
    std::string output;
    std::string cwd;
    std::vector<std::string> history;
    std::atomic<bool> busy{false};
    std::thread worker;
    char input[1024] = "";
    bool scrollDown = false, wantFocus = true;

    void append(const std::string& text) {
        std::lock_guard<std::mutex> lk(mu);
        output += stripAnsi(text);
        if (output.size() > kMaxOutput) output.erase(0, output.size() - kMaxOutput / 2);
        scrollDown = true;
    }

    void submit(const std::string& raw) {
        std::string line = util::trim(raw);
        if (line.empty() || busy) return;
        history.push_back(line);
        if (line == "clear" || line == "cls") {
            std::lock_guard<std::mutex> lk(mu);
            output.clear();
            return;
        }
        append("> " + line + "\n");
        if (worker.joinable()) worker.join();
        busy = true;
        worker = std::thread([this, line] {
            std::string cmd = translateLine(line, Direction::BashToPowerShell);
            std::string out = backend.run(cmd, [this](const std::string& chunk) { append(chunk); });
            (void)out;  // already streamed through the callback
            std::string where = util::trim(backend.run("(Get-Location).Path"));
            {
                std::lock_guard<std::mutex> lk(mu);
                cwd = where;
            }
            busy = false;
        });
    }
};

std::vector<nextcmd::Suggestion> suggestionsFor(Terminal& t) {
    std::string dir;
    {
        std::lock_guard<std::mutex> lk(t.mu);
        dir = t.cwd;
    }
    if (dir.empty()) dir = std::filesystem::current_path().string();
    nextcmd::Probe probe = nextcmd::probeDir(dir);
    auto list = t.history.empty() ? nextcmd::goals(probe) : nextcmd::suggest(t.history, probe, 6);
    return list;
}

}  // namespace

int main(int, char**) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    SDL_Window* win = SDL_CreateWindow("PolyShell", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
                                       SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!win || !ren) return 1;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);
    ImGui::GetIO().IniFilename = nullptr;

    std::vector<std::unique_ptr<Terminal>> terms;
    int nextId = 1;
    terms.push_back(std::make_unique<Terminal>(nextId++));
    int focused = 0;
    int closeIdx = -1;
    bool running = true;

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) running = false;
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
            terms.push_back(std::make_unique<Terminal>(nextId++));
            focused = static_cast<int>(terms.size()) - 1;
        }

        const ImVec2 size = io.DisplaySize;
        const float sideW = std::min(320.f, size.x * 0.3f);
        const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoSavedSettings;

        // ---- tiled terminals (grid, like Terminator) ----
        const int n = static_cast<int>(terms.size());
        const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n))));
        const int rows = (n + cols - 1) / cols;
        const float tw = (size.x - sideW) / static_cast<float>(cols);
        const float th = size.y / static_cast<float>(rows);
        for (int i = 0; i < n; ++i) {
            Terminal& t = *terms[i];
            ImGui::SetNextWindowPos(ImVec2(static_cast<float>(i % cols) * tw, static_cast<float>(i / cols) * th));
            ImGui::SetNextWindowSize(ImVec2(tw, th));
            std::string title = "Terminal " + std::to_string(t.id) + "##t" + std::to_string(t.id);
            ImGui::Begin(title.c_str(), nullptr, fixed & ~ImGuiWindowFlags_NoTitleBar);
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) focused = i;
            {
                std::lock_guard<std::mutex> lk(t.mu);
                ImGui::TextDisabled("%s", t.cwd.empty() ? "PowerShell" : t.cwd.c_str());
            }
            ImGui::SameLine(ImGui::GetWindowWidth() - 28);
            if (n > 1 && ImGui::SmallButton(("x##c" + std::to_string(t.id)).c_str())) closeIdx = i;
            const float inputH = ImGui::GetFrameHeightWithSpacing();
            ImGui::BeginChild("out", ImVec2(0, -inputH), true, ImGuiWindowFlags_HorizontalScrollbar);
            {
                std::lock_guard<std::mutex> lk(t.mu);
                ImGui::TextUnformatted(t.output.c_str(), t.output.c_str() + t.output.size());
                if (t.scrollDown) {
                    ImGui::SetScrollHereY(1.f);
                    t.scrollDown = false;
                }
            }
            ImGui::EndChild();
            ImGui::SetNextItemWidth(-1);
            if (t.wantFocus || (focused == i && !ImGui::IsAnyItemActive() && io.MouseClicked[0] == false &&
                                ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))) {
                ImGui::SetKeyboardFocusHere();
                t.wantFocus = false;
            }
            if (ImGui::InputText(("##in" + std::to_string(t.id)).c_str(), t.input, sizeof t.input,
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
                t.submit(t.input);
                t.input[0] = 0;
                t.wantFocus = true;
            }
            ImGui::End();
        }
        if (closeIdx >= 0) {
            terms.erase(terms.begin() + closeIdx);
            focused = std::min(focused, static_cast<int>(terms.size()) - 1);
            closeIdx = -1;
        }

        // ---- sidebar: suggested commands (the `next` feature, always visible) ----
        ImGui::SetNextWindowPos(ImVec2(size.x - sideW, 0));
        ImGui::SetNextWindowSize(ImVec2(sideW, size.y));
        ImGui::Begin("Vorschläge", nullptr, fixed);
        if (ImGui::Button("+ Terminal  (Ctrl+Shift+T)", ImVec2(-1, 0))) {
            terms.push_back(std::make_unique<Terminal>(nextId++));
            focused = static_cast<int>(terms.size()) - 1;
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Nächster Schritt");
        if (focused >= 0 && focused < static_cast<int>(terms.size())) {
            Terminal& t = *terms[focused];
            for (const auto& s : suggestionsFor(t)) {
                if (ImGui::Button((s.label + "##" + s.label).c_str(), ImVec2(-1, 0)) && !s.steps.empty()) {
                    std::string cmd;
                    for (size_t k = 0; k < s.steps.size(); ++k) cmd += (k ? " && " : "") + s.steps[k];
                    std::snprintf(t.input, sizeof t.input, "%s", cmd.c_str());
                    t.wantFocus = true;
                }
                if (!s.why.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", s.why.c_str());
            }
        }
        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColor(ren, 20, 20, 24, 255);
        SDL_RenderClear(ren);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
        SDL_RenderPresent(ren);
    }

    for (auto& t : terms) t->backend.terminate();
    terms.clear();
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
