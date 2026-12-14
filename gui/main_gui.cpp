// PolyShell window: parallel terminals (tiled) + a permanent suggestion sidebar.
// The logic lives in SDL-free parts (TerminalSession, LineRouter, AnsiBuffer,
// InputHistory, TabComplete); this file only draws and routes keys.
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <cstring>
#include <fstream>
#include <algorithm>
#include <filesystem>

#include "Next.h"
#include "Util.h"
#include "imgui.h"
#include "MindMap.h"
#include "Workdir.h"
#include "MapCommands.h"
#include "TabComplete.h"
#include "InputHistory.h"
#include "TerminalSession.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

namespace {

// ---- palette (matches the console's "night" theme: blue -> violet -> pink) ----
const ImVec4 kBg(0.047f, 0.051f, 0.067f, 1);       // window background
const ImVec4 kPanel(0.078f, 0.086f, 0.110f, 1);    // terminal card
const ImVec4 kWell(0.043f, 0.047f, 0.063f, 1);     // output area
const ImVec4 kLine(0.150f, 0.165f, 0.215f, 1);     // hairlines
const ImVec4 kBlue(0.376f, 0.647f, 0.980f, 1);
const ImVec4 kViolet(0.655f, 0.545f, 0.980f, 1);
const ImVec4 kPink(0.957f, 0.447f, 0.714f, 1);
const ImVec4 kMint(0.290f, 0.870f, 0.500f, 1);
const ImVec4 kAmber(0.984f, 0.749f, 0.141f, 1);
const ImVec4 kMuted(0.480f, 0.510f, 0.630f, 1);
const ImU32 kTextDefault = IM_COL32(222, 225, 236, 255);

ImFont* gUi = nullptr;
ImFont* gBold = nullptr;
ImFont* gMono = nullptr;

ImU32 col(const ImVec4& c, float alpha = 1.f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }
ImVec4 mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1);
}
ImVec4 gradient(float t) { return t < 0.5f ? mix(kBlue, kViolet, t * 2.f) : mix(kViolet, kPink, (t - 0.5f) * 2.f); }

// Text whose letters run through the brand gradient.
void gradientText(const char* text, ImFont* font = nullptr) {
    if (font) ImGui::PushFont(font);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    size_t n = std::strlen(text);
    float x = 0;
    for (size_t i = 0; i < n;) {
        size_t len = 1;
        while (i + len < n && (static_cast<unsigned char>(text[i + len]) & 0xC0) == 0x80) ++len;
        float t = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.f;
        dl->AddText(ImVec2(p.x + x, p.y), col(gradient(t)), text + i, text + i + len);
        x += ImGui::CalcTextSize(text + i, text + i + len).x;
        i += len;
    }
    ImGui::Dummy(ImVec2(x, ImGui::GetTextLineHeight()));
    if (font) ImGui::PopFont();
}

// A small rounded label ("pill") that takes part in SameLine layout.
void chip(const char* text, const ImVec4& fg, const ImVec4& bg) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float padX = 9, padY = 2;
    ImVec2 size(ts.x + padX * 2, ts.y + padY * 2);
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), col(bg), size.y * 0.5f);
    dl->AddText(ImVec2(p.x + padX, p.y + padY), col(fg), text);
    ImGui::Dummy(size);
}

struct Pane {
    explicit Pane(int n, const std::string& dir) : id(n), session(std::make_unique<TerminalSession>(dir)) {}

    int id;
    std::unique_ptr<TerminalSession> session;
    InputHistory history;
    char input[1024] = "";
    bool wantFocus = true, follow = true;
    unsigned seenVersion = 0;
    std::string note;  // short hint under the input (Tab matches, copy done)
    // `next` suggestions are cached; probing the folder every frame is wasteful
    std::string sugCwd;
    size_t sugHistory = static_cast<size_t>(-1);
    std::string branch;
    std::vector<nextcmd::Suggestion> suggestions;
    std::vector<int> pending;  // map nodes of commands that were typed and have not finished yet
    bool wasBusy = false, resultOk = true;
    double startedAt = 0;
    std::string resultText;  // "fertig in 2,3 s" / "Fehler (Code 2)" for the last command
};

// The thought map of the window (one for all terminals) and its view state.
struct MapView {
    MindMap map;
    char input[512] = "";
    std::string reply;
    bool replyOk = true, wantFocus = false, dirty = false, panInit = false;
    ImVec2 pan{30, 0};
    int editId = 0;
    char editBuf[512] = "";
    std::string path;
};

void refreshSuggestions(Pane& p) {
    std::string dir = p.session->cwd();
    if (dir.empty()) dir = std::filesystem::current_path().string();
    if (dir == p.sugCwd && p.history.items().size() == p.sugHistory) return;
    p.sugCwd = dir;
    p.sugHistory = p.history.items().size();
    nextcmd::Probe probe = nextcmd::probeDir(dir);
    p.suggestions = p.history.items().empty() ? nextcmd::goals(probe) : nextcmd::suggest(p.history.items(), probe, 6);
    p.branch = workdir::gitBranch(dir);
}

struct InputCtx {
    Pane* pane;
};

int inputCallback(ImGuiInputTextCallbackData* d) {
    Pane& p = *static_cast<InputCtx*>(d->UserData)->pane;
    auto set = [&](const std::string& s) {
        d->DeleteChars(0, d->BufTextLen);
        d->InsertChars(0, s.c_str());
    };
    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        std::string cur(d->Buf, static_cast<size_t>(d->BufTextLen));
        set(d->EventKey == ImGuiKey_UpArrow ? p.history.up(cur) : p.history.down(cur));
    } else if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        std::string cur(d->Buf, static_cast<size_t>(d->BufTextLen));
        std::vector<std::string> matches;
        std::string done = completeWord(cur, p.session->cwd(), &matches);
        if (done != cur) set(done);
        p.note.clear();
        if (matches.size() > 1) {
            for (size_t i = 0; i < matches.size() && i < 12; ++i) p.note += (i ? "   " : "") + matches[i];
            if (matches.size() > 12) p.note += "   ...";
        }
    }
    return 0;
}

// Fonts: Segoe UI for the chrome, Consolas for the terminal text. Both get arrows
// and box glyphs (the translation line starts with an arrow).
ImFont* addFont(const char* const* files, size_t count, float size, const ImWchar* ranges) {
    ImGuiIO& io = ImGui::GetIO();
    ImFont* font = nullptr;
    for (size_t i = 0; i < count && !font; ++i)
        if (std::filesystem::exists(files[i])) font = io.Fonts->AddFontFromFileTTF(files[i], size, nullptr, ranges);
    if (!font) return nullptr;
    ImFontConfig merge;
    merge.MergeMode = true;
    static const ImWchar extra[] = {0x2190, 0x21FF, 0x2500, 0x257F, 0x25A0, 0x25FF, 0x2713, 0x2717, 0x276F, 0x276F, 0};
    const char* symbols = "C:/Windows/Fonts/seguisym.ttf";
    if (std::filesystem::exists(symbols)) io.Fonts->AddFontFromFileTTF(symbols, size, &merge, extra);
    return font;
}

void loadFonts() {
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0100, 0x017F, 0x2010, 0x203A, 0x2190, 0x21FF, 0};
    const char* ui[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf"};
    const char* bold[] = {"C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf"};
    const char* mono[] = {"C:/Windows/Fonts/consola.ttf", "C:/Windows/Fonts/cour.ttf"};
    gUi = addFont(ui, 2, 17.f, ranges);
    gBold = addFont(bold, 2, 17.f, ranges);
    gMono = addFont(mono, 2, 17.f, ranges);
    if (!gUi) gUi = ImGui::GetIO().Fonts->AddFontDefault();
    if (!gBold) gBold = gUi;
    if (!gMono) gMono = gUi;
    ImGui::GetIO().FontDefault = gUi;
}

void applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 12;
    s.ChildRounding = 8;
    s.FrameRounding = 8;
    s.PopupRounding = 8;
    s.GrabRounding = 6;
    s.ScrollbarRounding = 8;
    s.ScrollbarSize = 10;
    s.WindowBorderSize = 1;
    s.ChildBorderSize = 0;
    s.FrameBorderSize = 0;
    s.WindowPadding = ImVec2(14, 12);
    s.FramePadding = ImVec2(12, 8);
    s.ItemSpacing = ImVec2(8, 3);
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImVec4(0.87f, 0.88f, 0.93f, 1);
    c[ImGuiCol_TextDisabled] = kMuted;
    c[ImGuiCol_WindowBg] = kPanel;
    c[ImGuiCol_ChildBg] = kWell;
    c[ImGuiCol_Border] = kLine;
    c[ImGuiCol_FrameBg] = ImVec4(0.105f, 0.115f, 0.150f, 1);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.125f, 0.138f, 0.180f, 1);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.140f, 0.155f, 0.205f, 1);
    c[ImGuiCol_Button] = ImVec4(0.165f, 0.180f, 0.250f, 1);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.260f, 0.265f, 0.470f, 1);
    c[ImGuiCol_ButtonActive] = ImVec4(0.345f, 0.320f, 0.610f, 1);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.20f, 0.22f, 0.30f, 1);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.30f, 0.32f, 0.44f, 1);
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.40f, 0.35f, 0.80f, 0.40f);
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.10f, 0.13f, 0.98f);
}

ImU32 spanColor(const AnsiSpan& sp) {
    ImU32 c = kTextDefault;
    if (sp.fg >= 0) c = IM_COL32((sp.fg >> 16) & 255, (sp.fg >> 8) & 255, sp.fg & 255, 255);
    if (sp.dim) c = (c & 0x00FFFFFF) | (static_cast<ImU32>(140) << 24);
    return c;
}

bool isEchoLine(const AnsiLine& line) {
    return !line.empty() && line[0].text.rfind("> ", 0) == 0;
}

void drawOutput(Pane& p) {
    const float footer = ImGui::GetFrameHeight() + ImGui::GetTextLineHeightWithSpacing() + 14;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 8));
    ImGui::BeginChild("out", ImVec2(0, -footer), false, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PushFont(gMono);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.f;
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel > 0) p.follow = false;
    if (atBottom) p.follow = true;
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    const float rowW = std::max(ImGui::GetWindowWidth(), ImGui::GetContentRegionAvail().x);
    std::string reuse;
    bool emptyOut = false;
    p.session->withOutput([&](AnsiBuffer& buf) {
        const auto& lines = buf.lines();
        emptyOut = lines.empty() || (lines.size() == 1 && lines[0].empty());
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(lines.size()), lineH);
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const AnsiLine& line = lines[static_cast<size_t>(i)];
                if (line.empty()) {
                    ImGui::TextUnformatted(" ");
                    continue;
                }
                const bool echo = isEchoLine(line);
                if (echo) {  // typed lines get a tinted band and a violet accent bar
                    ImVec2 a = ImGui::GetCursorScreenPos();
                    ImVec2 wp = ImGui::GetWindowPos();
                    const bool hot = ImGui::IsWindowHovered() &&
                                     ImGui::IsMouseHoveringRect(ImVec2(wp.x, a.y - 1), ImVec2(wp.x + rowW, a.y + lineH - 1));
                    if (hot) {  // a click puts the typed line back into the input
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        if (ImGui::IsMouseClicked(0)) {
                            for (const auto& sp : line) reuse += sp.text;
                            reuse.erase(0, 2);
                        }
                    }
                    dl->AddRectFilled(ImVec2(wp.x, a.y - 1), ImVec2(wp.x + rowW, a.y + lineH - 1), col(kViolet, hot ? 0.22f : 0.10f));
                    dl->AddRectFilled(ImVec2(wp.x, a.y - 1), ImVec2(wp.x + 3, a.y + lineH - 1), col(kViolet));
                }
                for (size_t k = 0; k < line.size(); ++k) {
                    if (k) ImGui::SameLine(0, 0);
                    const std::string& t = line[k].text;
                    const char* b = t.c_str();
                    ImU32 c = spanColor(line[k]);
                    if (echo && k == 0) {  // swap "> " for a prompt arrow in the brand colour
                        ImGui::PushStyleColor(ImGuiCol_Text, col(kViolet));
                        ImGui::TextUnformatted("\xE2\x80\xBA ");
                        ImGui::PopStyleColor();
                        ImGui::SameLine(0, 0);
                        b += 2;
                        c = col(ImVec4(0.93f, 0.94f, 1.f, 1));
                    }
                    ImGui::PushStyleColor(ImGuiCol_Text, c);
                    ImGui::TextUnformatted(b, t.c_str() + t.size());
                    ImGui::PopStyleColor();
                }
            }
        }
        clip.End();
    });
    if (emptyOut) {
        ImGui::TextColored(kMuted, "Willkommen bei PolyShell.");
        ImGui::TextColored(kMuted, "Tippe zum Beispiel  list files  und dr\xC3\xBC" "cke Enter.");
        ImGui::TextColored(kMuted, "Tab vervollst\xC3\xA4ndigt, F1 zeigt alle Tastenk\xC3\xBCrzel.");
    }
    if (!reuse.empty()) {
        std::snprintf(p.input, sizeof p.input, "%s", reuse.c_str());
        p.wantFocus = true;
    }
    unsigned v = p.session->version();
    if (v != p.seenVersion && p.follow) ImGui::SetScrollHereY(1.f);
    p.seenVersion = v;
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// Header of one terminal: status dot, name, folder, git branch, buttons.
// Returns the buttons that were pressed.
struct HeaderResult {
    bool close = false, copy = false;
};
HeaderResult drawHeader(Pane& p, bool focused, bool canClose) {
    HeaderResult r;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    float w = ImGui::GetWindowWidth();
    // accent line along the top edge: gradient when focused, hairline otherwise
    if (focused) dl->AddRectFilledMultiColor(ImVec2(wp.x + 14, wp.y), ImVec2(wp.x + w - 14, wp.y + 3), col(kBlue), col(kPink), col(kPink), col(kBlue));
    else dl->AddRectFilled(ImVec2(wp.x + 14, wp.y), ImVec2(wp.x + w - 14, wp.y + 2), col(kLine));

    const bool busy = p.session->busy();
    float pulse = busy ? 0.55f + 0.45f * std::sin(static_cast<float>(ImGui::GetTime()) * 7.f) : 1.f;
    ImVec2 c = ImGui::GetCursorScreenPos();
    float h = ImGui::GetTextLineHeight();
    ImVec4 dot = busy ? kAmber : kMint;
    dl->AddCircleFilled(ImVec2(c.x + 6, c.y + h * 0.5f), 8, col(dot, 0.16f * pulse));
    dl->AddCircleFilled(ImVec2(c.x + 6, c.y + h * 0.5f), 4, col(dot, pulse));
    ImGui::Dummy(ImVec2(16, h));
    ImGui::SameLine();
    ImGui::PushFont(gBold);
    ImGui::Text("Terminal %d", p.id);
    ImGui::PopFont();
    std::string cwd = p.session->cwd();
    ImGui::SameLine();
    chip(cwd.empty() ? "PowerShell" : cwd.c_str(), kMuted, ImVec4(0.12f, 0.13f, 0.18f, 1));
    if (!p.branch.empty()) {
        ImGui::SameLine();
        chip(("\xE2\x8E\x87 " + p.branch).c_str(), kViolet, ImVec4(0.20f, 0.17f, 0.34f, 1));
    }
    if (busy) {
        ImGui::SameLine();
        chip("l\xC3\xA4ufte", kAmber, ImVec4(0.30f, 0.23f, 0.06f, 1));
    } else if (!p.resultText.empty()) {
        ImGui::SameLine();
        if (p.resultOk) chip(p.resultText.c_str(), kMint, ImVec4(0.07f, 0.24f, 0.14f, 1));
        else chip(p.resultText.c_str(), ImVec4(0.96f, 0.45f, 0.50f, 1), ImVec4(0.33f, 0.10f, 0.13f, 1));
    }

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 2));
    float x = ImGui::GetWindowWidth() - 14;
    if (canClose) {
        x -= ImGui::CalcTextSize("\xC3\x97").x + 16;
        ImGui::SameLine(x);
        if (ImGui::Button(("\xC3\x97##c" + std::to_string(p.id)).c_str())) r.close = true;
    }
    x -= ImGui::CalcTextSize("Kopieren").x + 20;
    ImGui::SameLine(x);
    if (ImGui::Button(("Kopieren##k" + std::to_string(p.id)).c_str())) r.copy = true;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Spacing();
    return r;
}

struct MapAction {
    bool toTerminals = false;
    std::string runCommand;  // "put this command back into the terminal"
};

// The thought map: header, plain-language input, toolbar for the active node, and the tree canvas.
MapAction drawMap(MapView& mv, bool focused) {
    MapAction act;
    MindMap& m = mv.map;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    const float w = ImGui::GetWindowWidth();
    dl->AddRectFilledMultiColor(ImVec2(wp.x + 14, wp.y), ImVec2(wp.x + w - 14, wp.y + 3), col(kPink), col(kBlue), col(kBlue), col(kPink));
    (void)focused;

    ImGui::PushFont(gBold);
    ImGui::TextUnformatted("Gedankenkarte");
    ImGui::PopFont();
    ImGui::SameLine();
    chip((std::to_string(m.openCount()) + " offen").c_str(), m.openCount() ? kAmber : kMint,
         m.openCount() ? ImVec4(0.30f, 0.23f, 0.06f, 1) : ImVec4(0.07f, 0.24f, 0.14f, 1));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 2));
    ImGui::SameLine(w - 14 - ImGui::CalcTextSize("Terminals").x - 20);
    if (ImGui::Button("Terminals##back")) act.toTerminals = true;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Spacing();

    // plain-language line (Potato style: fixed word order, no model)
    ImGui::PushFont(gBold);
    ImGui::PushStyleColor(ImGuiCol_Text, col(kPink));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("\xE2\x80\xBA");
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (mv.wantFocus || (!ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("rename") && !io.MouseClicked[0]))
        ImGui::SetKeyboardFocusHere(), mv.wantFocus = false;
    ImGui::PushFont(gMono);
    bool entered = ImGui::InputTextWithHint("##mapin", "Gedanke oder Befehl, z. B.  add Logs lesen   |   done logs   |   help", mv.input,
                                            sizeof mv.input, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    if (ImGui::IsItemActive())
        dl->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), col(kPink, 0.8f), 8, 0, 1.5f);
    if (entered) {
        mapcmd::Reply r = mapcmd::run(m, mv.input);
        if (!r.text.empty()) mv.reply = r.text, mv.replyOk = r.ok;
        mv.dirty = true;
        mv.input[0] = 0;
        mv.wantFocus = true;
    }
    if (mv.reply.empty()) ImGui::TextDisabled("Schreib, was du vorhast. Jeder Befehl aus den Terminals h\xC3\xA4ngt sich automatisch an.");
    else ImGui::TextColored(mv.replyOk ? kMint : ImVec4(0.96f, 0.45f, 0.50f, 1), "%s", mv.reply.c_str());

    // toolbar for the active node
    const MindMap::Node* an = m.find(m.active());
    if (an) {
        ImGui::Dummy(ImVec2(0, 2));
        std::string name = mapcmd::shortText(m, an->id);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Aktiv:");
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name.c_str());
        ImGui::SameLine();
        const int id = an->id;
        const bool isCmd = an->kind == MindMap::Kind::Command, isRoot = id == m.root(), hasKids = !m.children(id).empty();
        const bool done = an->done, collapsed = an->collapsed;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 3));
        if (!isRoot && ImGui::Button(done ? "Wieder offen" : "Erledigt")) m.toggleDone(id), mv.dirty = true;
        if (hasKids) {
            ImGui::SameLine();
            if (ImGui::Button(collapsed ? "Aufklappen" : "Zuklappen")) m.toggleCollapsed(id), mv.dirty = true;
        }
        if (isCmd) {
            ImGui::SameLine();
            if (ImGui::Button("In Terminal")) act.runCommand = an->text;
        }
        if (!isRoot) {
            ImGui::SameLine();
            if (ImGui::Button("L\xC3\xB6schen")) m.remove(id), mv.dirty = true;
        }
        ImGui::PopStyleVar();
    }
    ImGui::Dummy(ImVec2(0, 2));

    // canvas
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("canvas", ImVec2(0, 0), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImDrawList* cd = ImGui::GetWindowDrawList();
    const ImVec2 cp = ImGui::GetWindowPos(), cs = ImGui::GetWindowSize();
    for (float gy = std::fmod(mv.pan.y, 28.f); gy < cs.y; gy += 28.f)
        for (float gx = std::fmod(mv.pan.x, 28.f); gx < cs.x; gx += 28.f)
            cd->AddCircleFilled(ImVec2(cp.x + gx, cp.y + gy), 1.1f, col(kLine, 0.9f));

    const float nodeW = 232, nodeH = 52, colW = 280, rowH = 66;
    auto pos = m.layout(colW, rowH);
    if (!mv.panInit) {
        float maxY = 0;
        for (auto& kv : pos) maxY = std::max(maxY, kv.second.y);
        mv.pan = ImVec2(28, std::max(20.f, (cs.y - (maxY + nodeH)) * 0.5f));
        mv.panInit = true;
    }
    if (ImGui::IsWindowHovered()) {
        mv.pan.y += io.MouseWheel * 40.f;
        mv.pan.x += io.MouseWheelH * 40.f;
        if (!ImGui::IsAnyItemHovered() && ImGui::IsMouseDragging(0, 3.f)) mv.pan = ImVec2(mv.pan.x + io.MouseDelta.x, mv.pan.y + io.MouseDelta.y);
    }
    const ImVec2 origin(cp.x + mv.pan.x, cp.y + mv.pan.y);

    for (const auto& n : m.nodes()) {  // links under the cards
        auto a = pos.find(n.parent), b = pos.find(n.id);
        if (a == pos.end() || b == pos.end()) continue;
        ImVec2 p0(origin.x + a->second.x + nodeW, origin.y + a->second.y + nodeH * 0.5f);
        ImVec2 p1(origin.x + b->second.x, origin.y + b->second.y + nodeH * 0.5f);
        cd->AddBezierCubic(p0, ImVec2(p0.x + 50, p0.y), ImVec2(p1.x - 50, p1.y), p1,
                           col(gradient(std::min(1.f, static_cast<float>(a->second.depth) / 4.f)), n.done ? 0.25f : 0.65f), 2.f);
    }

    bool openRename = false;
    for (const auto& n : m.nodes()) {
        auto it = pos.find(n.id);
        if (it == pos.end()) continue;
        const ImVec2 a(origin.x + it->second.x, origin.y + it->second.y), b(a.x + nodeW, a.y + nodeH);
        if (b.x < cp.x || a.x > cp.x + cs.x || b.y < cp.y || a.y > cp.y + cs.y) continue;
        const bool isGoal = n.kind == MindMap::Kind::Goal, isCmd = n.kind == MindMap::Kind::Command;
        const bool active = n.id == m.active();
        ImGui::PushID(n.id);
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("node", ImVec2(nodeW, nodeH));
        const bool hot = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) m.setActive(n.id), mv.dirty = true;
        if (hot && ImGui::IsMouseDoubleClicked(0) && !isCmd) {
            mv.editId = n.id;
            std::snprintf(mv.editBuf, sizeof mv.editBuf, "%s", n.text.c_str());
            openRename = true;
        }
        if (ImGui::BeginDragDropSource()) {
            int id = n.id;
            ImGui::SetDragDropPayload("mapnode", &id, sizeof id);
            ImGui::TextUnformatted(mapcmd::shortText(m, n.id).c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("mapnode"))
                if (m.move(*static_cast<const int*>(pl->Data), n.id)) mv.dirty = true;
            ImGui::EndDragDropTarget();
        }
        const float fade = n.done ? 0.55f : 1.f;
        ImVec4 bg = isGoal ? ImVec4(0.17f, 0.14f, 0.30f, 1) : isCmd ? ImVec4(0.075f, 0.082f, 0.108f, 1) : ImVec4(0.125f, 0.135f, 0.200f, 1);
        if (hot) bg = mix(bg, kViolet, 0.10f);
        cd->AddRectFilled(a, b, col(bg, fade), 10);
        cd->AddRect(a, b, active ? col(kViolet, 0.95f) : col(kLine), 10, 0, active ? 2.f : 1.f);
        ImVec4 stripe = isGoal ? kPink : isCmd ? (n.exitCode == 0 ? kMint : n.exitCode > 0 ? ImVec4(0.96f, 0.40f, 0.45f, 1) : kAmber) : kViolet;
        cd->AddRectFilled(ImVec2(a.x, a.y + 9), ImVec2(a.x + 3.5f, b.y - 9), col(stripe, fade), 2);
        ImFont* f = isCmd ? gMono : isGoal ? gBold : gUi;
        std::string text = (isCmd ? "\xE2\x80\xBA " : "") + n.text;
        cd->PushClipRect(ImVec2(a.x + 8, a.y + 3), ImVec2(b.x - 24, b.y - 3), true);
        cd->AddText(f, f->FontSize, ImVec2(a.x + 14, a.y + 7), col(ImVec4(0.92f, 0.93f, 0.99f, 1), fade), text.c_str(), nullptr, nodeW - 14 - 28);
        cd->PopClipRect();
        if (n.done) {
            cd->AddText(gBold, gBold->FontSize, ImVec2(b.x - 22, a.y + 5), col(kMint), "\xE2\x9C\x93");
            cd->AddLine(ImVec2(a.x + 14, a.y + nodeH * 0.5f), ImVec2(b.x - 26, a.y + nodeH * 0.5f), col(kMuted, 0.6f), 1.2f);
        }
        if (isCmd) cd->AddText(gUi, gUi->FontSize * 0.75f, ImVec2(b.x - 24, b.y - 17), col(kMuted), ("T" + std::to_string(n.terminal)).c_str());
        if (n.collapsed && !m.children(n.id).empty()) {
            std::string more = "+" + std::to_string(m.children(n.id).size());
            cd->AddCircleFilled(ImVec2(b.x + 14, a.y + nodeH * 0.5f), 11, col(ImVec4(0.14f, 0.15f, 0.22f, 1)));
            cd->AddText(gUi, gUi->FontSize * 0.8f, ImVec2(b.x + 14 - ImGui::CalcTextSize(more.c_str()).x * 0.4f, a.y + nodeH * 0.5f - 7), col(kMuted), more.c_str());
        }
        if (hot && !ImGui::IsMouseDragging(0)) {
            std::string tip = n.text;
            if (isCmd) tip += n.exitCode < 0 ? "" : "\n(exit " + std::to_string(n.exitCode) + ")";
            ImGui::SetTooltip("%s", tip.c_str());
        }
        ImGui::PopID();
    }
    if (m.nodes().size() == 1) {
        cd->AddText(gUi, gUi->FontSize, ImVec2(origin.x + nodeW + 40, origin.y + 14), col(kMuted),
                    "<- Das ist deine Mitte. Tippe oben:  goal Build reparieren,  dann  add Logs lesen.");
        cd->AddText(gUi, gUi->FontSize, ImVec2(origin.x + nodeW + 40, origin.y + 36), col(kMuted),
                    "Befehle aus den Terminals h\xC3\xA4ngen sich von selbst an den aktiven Knoten.");
    }
    if (openRename) ImGui::OpenPopup("rename");
    if (ImGui::BeginPopup("rename")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(320);
        if (ImGui::InputText("##rn", mv.editBuf, sizeof mv.editBuf, ImGuiInputTextFlags_EnterReturnsTrue)) {
            m.setText(mv.editId, mv.editBuf);
            mv.dirty = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    return act;
}

void drawShortcut(const char* keys, const char* what) {
    chip(keys, ImVec4(0.80f, 0.82f, 0.92f, 1), ImVec4(0.14f, 0.15f, 0.21f, 1));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", what);
}

}  // namespace

int main(int argc, char** argv) {
    bool selftest = false, showMapShot = false, showHelpShot = false;
    std::string shotPath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--selftest") == 0) selftest = true;
        if (std::strncmp(argv[i], "--screenshot=", 13) == 0) shotPath = argv[i] + 13;
        if (std::strcmp(argv[i], "--map") == 0) showMapShot = true;
        if (std::strcmp(argv[i], "--help-window") == 0) showHelpShot = true;
    }
    const bool scripted = selftest || !shotPath.empty();

    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 2;
    SDL_Window* win = SDL_CreateWindow("PolyShell", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
                                       SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer* ren = win ? SDL_CreateRenderer(win, -1, scripted ? SDL_RENDERER_SOFTWARE : (SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED)) : nullptr;
    if (!win || !ren) return 2;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    loadFonts();
    applyStyle();

    std::string startDir;
    for (int i = 1; i < argc; ++i)
        if (std::strncmp(argv[i], "--dir=", 6) == 0) startDir = argv[i] + 6;
    std::vector<std::unique_ptr<Pane>> panes;
    int nextId = 1;
    panes.push_back(std::make_unique<Pane>(nextId++, startDir));
    int focused = 0, closeIdx = -1;
    bool running = true;
    int frame = 0;
    int result = -1;
    bool shotDone = false;

    // the thought map: one for all terminals, kept in %APPDATA%\PolyShell\mindmap.txt
    MapView gMap;
    bool showMap = false, lastShowMapDummy = false;
    double lastSave = 0, zoomUntil = 0;
    bool showHelp = showHelpShot, askQuit = false;
    int focusReq = -1;
    std::string settingsPath, lastTitle;
    (void)lastShowMapDummy;
    if (!scripted) {
        const char* appdata = std::getenv("APPDATA");
        std::filesystem::path dir = std::filesystem::path(appdata ? appdata : ".") / "PolyShell";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        gMap.path = (dir / "mindmap.txt").string();
        gMap.map.load(gMap.path);
        settingsPath = (dir / "gui.txt").string();  // remembers the text size
        std::ifstream in(settingsPath);
        std::string kv;
        while (std::getline(in, kv))
            if (kv.rfind("zoom=", 0) == 0) io.FontGlobalScale = std::clamp(static_cast<float>(std::atof(kv.c_str() + 5)), 0.7f, 2.f);
    }
    // every typed command hangs itself on the map; the result is added when the terminal is idle again
    auto submitLine = [&](Pane& p, const std::string& line) {
        p.session->submit(line);
        if (line == "clear" || line == "cls") return;
        p.pending.push_back(gMap.map.addCommand(line, p.id));
        gMap.dirty = true;
    };

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) {  // ask first when a command is still running
                bool anyBusy = false;
                for (auto& pp : panes) anyBusy = anyBusy || pp->session->busy();
                if (anyBusy && !scripted) askQuit = true;
                else running = false;
            }
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
            panes.push_back(std::make_unique<Pane>(nextId++, panes[static_cast<size_t>(focused)]->session->cwd()));
            focused = static_cast<int>(panes.size()) - 1;
        }
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_W, false) && panes.size() > 1) closeIdx = focused;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_M, false)) showMap = !showMap, gMap.wantFocus = true;
        {   // everyday shortcuts: zoom, clear, switch terminal, help, Esc
            const int cnt = static_cast<int>(panes.size());
            auto setZoom = [&](float z) {
                io.FontGlobalScale = std::clamp(std::round(z * 10.f) / 10.f, 0.7f, 2.f);
                zoomUntil = ImGui::GetTime() + 1.5;
            };
            if (io.KeyCtrl && io.MouseWheel != 0) {
                setZoom(io.FontGlobalScale + (io.MouseWheel > 0 ? 0.1f : -0.1f));
                io.MouseWheel = 0;
            }
            if (io.KeyCtrl && !io.KeyShift) {
                if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) setZoom(io.FontGlobalScale + 0.1f);
                if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) setZoom(io.FontGlobalScale - 0.1f);
                if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) setZoom(1.f);
                if (!showMap && ImGui::IsKeyPressed(ImGuiKey_L, false)) panes[static_cast<size_t>(focused)]->session->submit("clear");
                if (!showMap && cnt > 1 && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) focusReq = (focused + 1) % cnt;
            }
            if (io.KeyCtrl && io.KeyShift && !showMap && cnt > 1 && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) focusReq = (focused + cnt - 1) % cnt;
            if (io.KeyAlt)
                for (int k = 0; k < 9 && k < cnt; ++k)
                    if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + k), false)) focusReq = k, showMap = false;
            if (focusReq >= 0 && focusReq < cnt) panes[static_cast<size_t>(focusReq)]->wantFocus = true;
            if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) showHelp = !showHelp;
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                if (showHelp) showHelp = false;
                else if (askQuit) askQuit = false;
                else if (showMap && !ImGui::IsPopupOpen("rename")) showMap = false;
            }
        }
        if (!scripted && gMap.dirty && ImGui::GetTime() - lastSave > 2.0) {
            gMap.map.save(gMap.path);
            gMap.dirty = false;
            lastSave = ImGui::GetTime();
        }

        const ImVec2 size = io.DisplaySize;
        const float gap = 10;
        const float sideW = std::min(330.f, size.x * 0.3f);
        const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

        // ---- tiled terminals (grid, like Terminator) ----
        const int n = static_cast<int>(panes.size());
        const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n))));
        const int rows = (n + cols - 1) / cols;
        const float areaW = size.x - sideW - gap;
        const float tw = areaW / static_cast<float>(cols);
        const float th = size.y / static_cast<float>(rows);
        if (focusReq >= n) focusReq = -1;
        // how long the last command took, and whether it worked
        for (auto& pp : panes) {
            const bool b = pp->session->busy();
            if (b && !pp->wasBusy) pp->startedAt = ImGui::GetTime(), pp->resultText.clear();
            if (!b && pp->wasBusy) {
                const double secs = ImGui::GetTime() - pp->startedAt;
                const int code = pp->session->lastExitCode();
                char buf[64];
                pp->resultOk = code == 0;
                if (code != 0) std::snprintf(buf, sizeof buf, "Fehler (Code %d)", code);
                else if (secs >= 0.5) std::snprintf(buf, sizeof buf, "fertig in %.1f s", secs);
                else buf[0] = 0;
                for (char* c = buf; *c; ++c)
                    if (*c == '.') *c = ',';
                pp->resultText = buf;
            }
            pp->wasBusy = b;
        }
        // results of finished commands go to the map
        for (auto& pp : panes)
            if (!pp->pending.empty() && !pp->session->busy()) {
                gMap.map.setResult(pp->pending.back(), pp->session->lastExitCode());
                pp->pending.clear();
                gMap.dirty = true;
            }
        if (showMap) {
            ImGui::SetNextWindowPos(ImVec2(gap, gap));
            ImGui::SetNextWindowSize(ImVec2(areaW - gap, size.y - gap));
            ImGui::PushStyleColor(ImGuiCol_Border, col(kPink, 0.45f));
            ImGui::Begin("##map", nullptr, fixed);
            ImGui::PopStyleColor();
            MapAction act = drawMap(gMap, true);
            ImGui::End();
            if (!act.runCommand.empty()) {
                Pane& p = *panes[static_cast<size_t>(focused)];
                std::snprintf(p.input, sizeof p.input, "%s", act.runCommand.c_str());
                p.wantFocus = true;
                act.toTerminals = true;
            }
            if (act.toTerminals) showMap = false;
        }
        for (int i = 0; i < (showMap ? 0 : n); ++i) {
            Pane& p = *panes[static_cast<size_t>(i)];
            ImGui::SetNextWindowPos(ImVec2(static_cast<float>(i % cols) * tw + gap, static_cast<float>(i / cols) * th + gap));
            ImGui::SetNextWindowSize(ImVec2(tw - gap, th - gap));
            const bool isFocused = focused == i;
            ImGui::PushStyleColor(ImGuiCol_Border, isFocused ? col(kViolet, 0.55f) : col(kLine));
            ImGui::Begin(("##t" + std::to_string(p.id)).c_str(), nullptr, fixed);
            ImGui::PopStyleColor();
            if (focusReq == i) {
                if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) focusReq = -1;
                else ImGui::SetWindowFocus();
                focused = i;
            } else if (focusReq < 0 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                focused = i;
            }
            refreshSuggestions(p);

            HeaderResult hr = drawHeader(p, isFocused, n > 1);
            if (hr.close) closeIdx = i;
            if (hr.copy) {
                ImGui::SetClipboardText(p.session->plainOutput().c_str());
                p.note = "Ausgabe kopiert";
            }

            drawOutput(p);

            if (p.session->busy() && focused == i && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
                p.session->interrupt();
                p.note = "Abgebrochen";
            }

            // prompt row: arrow + rounded input that glows while active
            ImGui::Dummy(ImVec2(0, 2));
            ImGui::PushFont(gBold);
            ImGui::PushStyleColor(ImGuiCol_Text, col(kViolet));
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("\xE2\x80\xBA");
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            if (p.wantFocus || (isFocused && !ImGui::IsAnyItemActive() && !io.MouseClicked[0] &&
                                ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)))
                ImGui::SetKeyboardFocusHere(), p.wantFocus = false;
            InputCtx ctx{&p};
            const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                                              ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_EscapeClearsAll;
            ImGui::PushFont(gMono);
            bool entered = ImGui::InputTextWithHint(("##in" + std::to_string(p.id)).c_str(), "Befehl eingeben ...", p.input,
                                                    sizeof p.input, flags, inputCallback, &ctx);
            ImGui::PopFont();
            if (ImGui::IsItemActive())
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), col(kViolet, 0.8f), 8, 0, 1.5f);
            if (entered) {
                std::string line = util::trim(p.input);
                if (!line.empty()) {
                    p.history.add(line);
                    submitLine(p, line);
                    p.follow = true;
                    p.note.clear();
                }
                p.input[0] = 0;
                p.wantFocus = true;
            }
            if (p.note.empty()) {
                drawShortcut("Tab", "vervollständigen");
                ImGui::SameLine();
                drawShortcut("\xE2\x86\x91\xE2\x86\x93", "Verlauf");
                ImGui::SameLine();
                drawShortcut("Strg+C", "abbrechen");
            } else {
                ImGui::TextColored(kAmber, "%s", p.note.c_str());
            }
            ImGui::End();
        }
        if (closeIdx >= 0) {
            // killing a busy shell can take a moment; do it off the UI thread
            std::shared_ptr<Pane> dying(panes[static_cast<size_t>(closeIdx)].release());
            panes.erase(panes.begin() + closeIdx);
            std::thread([dying]() mutable { dying->session->shutdown(); dying.reset(); }).detach();
            focused = std::clamp(focused, 0, static_cast<int>(panes.size()) - 1);
            closeIdx = -1;
        }

        // ---- sidebar: brand, new terminal, suggested commands (the `next` feature) ----
        ImGui::SetNextWindowPos(ImVec2(size.x - sideW, 0));
        ImGui::SetNextWindowSize(ImVec2(sideW, size.y));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, kBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 18));
        ImGui::Begin("##side", nullptr, fixed);
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor();

        ImGui::SetWindowFontScale(1.7f);
        gradientText("PolyShell", gBold);
        ImGui::SetWindowFontScale(1.f);
        ImGui::TextDisabled("Bash und PowerShell, ein Fenster");
        ImGui::Dummy(ImVec2(0, 10));

        ImGui::PushStyleColor(ImGuiCol_Button, col(kViolet, 0.22f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col(kViolet, 0.40f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, col(kViolet, 0.55f));
        ImGui::PushFont(gBold);
        if (ImGui::Button("+  Neues Terminal", ImVec2(-1, 0))) {
            panes.push_back(std::make_unique<Pane>(nextId++, panes[static_cast<size_t>(focused)]->session->cwd()));
            focused = static_cast<int>(panes.size()) - 1;
        }
        ImGui::PopFont();
        ImGui::PopStyleColor(3);
        ImGui::Spacing();
        drawShortcut("Strg+Shift+T", "neu");
        ImGui::SameLine();
        drawShortcut("W", "zu");
        ImGui::SameLine();
        drawShortcut("F1", "Hilfe");
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::PushStyleColor(ImGuiCol_Button, col(kPink, 0.18f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col(kPink, 0.35f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, col(kPink, 0.50f));
        ImGui::PushFont(gBold);
        if (ImGui::Button(showMap ? "Terminals" : "Gedankenkarte", ImVec2(-1, 0))) showMap = !showMap, gMap.wantFocus = true;
        ImGui::PopFont();
        ImGui::PopStyleColor(3);
        ImGui::Spacing();
        drawShortcut("Strg+M", "Karte / Terminals");
        if (gMap.map.openCount() > 0) {
            ImGui::SameLine();
            chip((std::to_string(gMap.map.openCount()) + " offen").c_str(), kAmber, ImVec4(0.30f, 0.23f, 0.06f, 1));
        }

        ImGui::Dummy(ImVec2(0, 14));
        ImGui::PushFont(gBold);
        ImGui::TextColored(kMint, "N\xC3\xA4" "chster Schritt");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, 4));

        if (focused >= 0 && focused < static_cast<int>(panes.size())) {
            Pane& p = *panes[static_cast<size_t>(focused)];
            if (p.suggestions.empty()) ImGui::TextDisabled("Noch nichts vorzuschlagen.");
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float cardW = ImGui::GetContentRegionAvail().x;
            int idx = 0;
            for (const auto& s : p.suggestions) {
                ImGui::PushID(idx++);
                const float padX = 12, padY = 9;
                ImVec2 why = s.why.empty() ? ImVec2(0, 0) : ImGui::CalcTextSize(s.why.c_str(), nullptr, false, cardW - padX * 2);
                const float h = padY * 2 + ImGui::GetTextLineHeight() + (s.why.empty() ? 0 : why.y + 3);
                ImVec2 a = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("card", ImVec2(cardW, h));
                const bool hot = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked() && !s.steps.empty()) {
                    std::string cmd;
                    for (size_t k = 0; k < s.steps.size(); ++k) cmd += (k ? " && " : "") + s.steps[k];
                    std::snprintf(p.input, sizeof p.input, "%s", cmd.c_str());
                    p.wantFocus = true;
                }
                ImVec2 b(a.x + cardW, a.y + h);
                dl->AddRectFilled(a, b, hot ? ImGui::GetColorU32(ImVec4(0.14f, 0.15f, 0.22f, 1)) : ImGui::GetColorU32(kPanel), 10);
                dl->AddRect(a, b, hot ? col(kViolet, 0.7f) : col(kLine), 10);
                dl->AddRectFilled(ImVec2(a.x, a.y + 10), ImVec2(a.x + 3, b.y - 10), col(gradient(std::min(1.f, static_cast<float>(idx - 1) / 5.f))));
                dl->AddText(gBold, gBold->FontSize, ImVec2(a.x + padX, a.y + padY), col(ImVec4(0.93f, 0.94f, 1.f, 1)), s.label.c_str());
                if (!s.why.empty())
                    dl->AddText(gUi, gUi->FontSize, ImVec2(a.x + padX, a.y + padY + ImGui::GetTextLineHeight() + 3), col(kMuted),
                                s.why.c_str(), nullptr, cardW - padX * 2);
                if (hot && !s.steps.empty()) {
                    std::string cmd;
                    for (size_t k = 0; k < s.steps.size(); ++k) cmd += (k ? "  &&  " : "") + s.steps[k];
                    ImGui::SetTooltip("%s", cmd.c_str());
                }
                ImGui::Dummy(ImVec2(0, 4));
                ImGui::PopID();
            }
        }
        ImGui::End();

        // ---- help window (F1) ----
        if (showHelp) {
            ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22, 18));
            ImGui::Begin("Tastenk\xC3\xBCrzel##help", &showHelp, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
            ImGui::PopStyleVar();
            static const char* helpRows[][2] = {
                {"Enter", "Zeile ausf\xC3\xBChren (auch einfache W\xC3\xB6rter wie  list files)"},
                {"Tab", "Namen vervollst\xC3\xA4ndigen"},
                {"Hoch / Runter", "fr\xC3\xBChere Zeilen holen"},
                {"Esc", "Eingabe l\xC3\xB6schen (in der Karte: zur\xC3\xBC" "ck)"},
                {"Klick auf eine Zeile", "getippte Zeile wieder einsetzen"},
                {"Strg+C", "laufenden Befehl abbrechen"},
                {"Strg+L", "Terminal leeren"},
                {"Strg+Shift+T / W", "neues Terminal / schlie\xC3\x9F" "en"},
                {"Alt+1 ... 9, Strg+Tab", "Terminal wechseln"},
                {"Strg+M", "Gedankenkarte / Terminals"},
                {"Strg+Mausrad, Strg +/-", "Schrift gr\xC3\xB6\xC3\x9F" "er / kleiner (Strg+0 zur\xC3\xBC" "ck)"},
                {"F1", "dieses Fenster"},
            };
            for (const auto& r : helpRows) {
                ImGui::PushStyleColor(ImGuiCol_Text, col(kViolet));
                ImGui::TextUnformatted(r[0]);
                ImGui::PopStyleColor();
                ImGui::SameLine(230);
                ImGui::TextUnformatted(r[1]);
            }
            ImGui::End();
        }
        if (askQuit) {  // a command is still running
            ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22, 18));
            ImGui::Begin("Wirklich beenden?##quit", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
            ImGui::PopStyleVar();
            ImGui::TextUnformatted("In einem Terminal l\xC3\xA4uft noch ein Befehl.");
            ImGui::TextUnformatted("Beim Beenden wird er abgebrochen.");
            ImGui::Dummy(ImVec2(0, 6));
            if (ImGui::Button("Beenden")) running = false;
            ImGui::SameLine();
            if (ImGui::Button("Weiterarbeiten")) askQuit = false;
            ImGui::End();
        }
        if (ImGui::GetTime() < zoomUntil) {
            char zb[32];
            std::snprintf(zb, sizeof zb, "%d %%", static_cast<int>(std::lround(io.FontGlobalScale * 100.f)));
            ImGui::GetForegroundDrawList()->AddText(gBold, gBold->FontSize, ImVec2(size.x - sideW - 90, size.y - 40), col(kViolet), zb);
        }
        if (!scripted && !panes.empty()) {  // window title: folder of the focused terminal
            Pane& fp = *panes[static_cast<size_t>(std::clamp(focused, 0, static_cast<int>(panes.size()) - 1))];
            std::string t = "PolyShell";
            const std::string where = showMap ? "Gedankenkarte" : fp.session->cwd();
            if (!where.empty()) t += " - " + where;
            if (!showMap && fp.session->busy()) t += " (l\xC3\xA4uft)";
            if (t != lastTitle) SDL_SetWindowTitle(win, t.c_str()), lastTitle = t;
        }

        // ---- scripted modes: self test and screenshot (dummy video driver, see CMake test "gui_selftest") ----
        if (scripted) {
            ++frame;
            Pane& p = *panes[0];
            if (frame == 3) {
                if (selftest) {
                    p.history.add("echo selftest-\xC3\xA4\xC3\xB6\xC3\xBC");
                    submitLine(p, "echo selftest-\xC3\xA4\xC3\xB6\xC3\xBC");
                    submitLine(p, "ls");
                } else {
                    for (const char* line : {"echo Hallo von PolyShell", "list files", "Get-Process | Select-Object -First 3 Name, Id",
                                             "ls -la | head -n 4", "cmd /c exit 2"}) {
                        p.history.add(line);
                        submitLine(p, line);
                    }
                }
                if (showMapShot) {
                    for (const char* line : {"goal Build reparieren", "add Logs lesen", "add Cache leeren unter logs", "add Testfall isolieren unter goal",
                                             "done cache", "Vielleicht liegt es am Proxy"})
                        mapcmd::run(gMap.map, line);
                    mapcmd::run(gMap.map, "focus testfall");
                    showMap = true;
                }
            }
            if (selftest && frame > 3 && p.session->waitIdle(0) && p.pending.empty()) {
                std::string out = p.session->plainOutput();
                const MindMap& mm = gMap.map;
                bool mapOk = mm.nodes().size() == 3 && mm.nodes()[1].kind == MindMap::Kind::Command && mm.nodes()[2].exitCode == 0 && mm.nodes()[1].parent == mm.root();
                result = (out.find("selftest-\xC3\xA4\xC3\xB6\xC3\xBC") != std::string::npos && out.find("\xE2\x86\xB3") != std::string::npos &&
                          !p.history.items().empty() && mapOk)
                             ? 0 : 1;
                running = false;
            }
            if (!shotPath.empty() && frame == 4) {
                panes.push_back(std::make_unique<Pane>(nextId++, p.session->cwd()));
                panes[1]->session->submit("echo zweites Terminal");
            }
            if (!shotPath.empty() && frame > 12 && panes.size() > 1 && p.session->waitIdle(0) && panes[1]->session->waitIdle(0))
                shotDone = true;
            if (frame > 3000) { result = 1; running = false; }  // ~ 30+ s without finishing
            if (frame > 3) SDL_Delay(10);
        }

        ImGui::Render();
        SDL_SetRenderDrawColor(ren, 12, 13, 17, 255);
        SDL_RenderClear(ren);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
        if (shotDone) {
            int w = 0, h = 0;
            SDL_GetRendererOutputSize(ren, &w, &h);
            SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
            if (surf && SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, surf->pixels, surf->pitch) == 0 &&
                SDL_SaveBMP(surf, shotPath.c_str()) == 0)
                result = 0;
            else
                result = 1;
            if (surf) SDL_FreeSurface(surf);
            running = false;
        }
        SDL_RenderPresent(ren);
    }

    if (!scripted && gMap.dirty) gMap.map.save(gMap.path);
    if (!settingsPath.empty()) std::ofstream(settingsPath) << "zoom=" << io.FontGlobalScale << "\n";
    for (auto& p : panes) p->session->shutdown();
    panes.clear();
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return scripted ? result : 0;
}
