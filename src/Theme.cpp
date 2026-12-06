#include "Theme.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string>

#include "Config.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace {

struct Rgb {
    int r, g, b;
};

struct Palette {
    const char* name;
    Rgb rgb[11];     // indexed by Role
    int basic[11];   // 16-colour SGR code per Role
    Rgb grad[3];     // banner gradient stops
    bool mono;
};

// Order must match enum class Role:
// Typed, Translated, Dim, Error, Ok, Accent, Bash, Pwsh, Phrase, Flag, Str
const Palette kPalettes[] = {
    {"night",
     {{110, 231, 183}, {251, 191, 36}, {122, 129, 160}, {248, 113, 113}, {74, 222, 128}, {167, 139, 250},
      {96, 165, 250}, {192, 132, 252}, {45, 212, 191}, {125, 211, 252}, {253, 224, 71}},
     {92, 93, 90, 91, 92, 95, 94, 95, 96, 96, 93},
     {{96, 165, 250}, {167, 139, 250}, {244, 114, 182}},
     false},
    {"paper",
     {{5, 150, 105}, {180, 83, 9}, {107, 114, 128}, {185, 28, 28}, {21, 128, 61}, {109, 40, 217},
      {29, 78, 216}, {126, 34, 206}, {13, 148, 136}, {3, 105, 161}, {161, 98, 7}},
     {32, 33, 90, 31, 32, 35, 34, 35, 36, 36, 33},
     {{29, 78, 216}, {109, 40, 217}, {190, 24, 93}},
     false},
    {"mono", {}, {}, {}, true},
};

const Palette* gPalette = &kPalettes[0];
ColorLevel gLevel = ColorLevel::TrueColor;

std::string themeFile() {
    std::string home = homeDirectory();
    return home.empty() ? "" : home + "/.polyshell_theme";
}

const Palette* findPalette(const std::string& name) {
    for (const auto& p : kPalettes)
        if (name == p.name) return &p;
    return nullptr;
}

std::string sgr(const std::string& codes) { return "\x1b[" + codes + "m"; }

std::string rgbCode(const Rgb& c) {
    return "38;2;" + std::to_string(c.r) + ";" + std::to_string(c.g) + ";" + std::to_string(c.b);
}

// Escape prefix for a role at the current colour level ("" when plain).
std::string prefix(Role role) {
    if (gLevel == ColorLevel::Plain) return "";
    size_t i = static_cast<size_t>(role);
    if (gPalette->mono || gLevel == ColorLevel::Mono) {
        switch (role) {
        case Role::Dim: return sgr("2");
        case Role::Typed: case Role::Error: case Role::Accent: return sgr("1");
        default: return "";
        }
    }
    if (gLevel == ColorLevel::Basic16) return sgr(std::to_string(gPalette->basic[i]));
    return sgr(rgbCode(gPalette->rgb[i]));
}

ColorLevel detectLevel() {
    if (!envVar("POLYSHELL_COLOR").empty()) return ColorLevel::TrueColor;
    if (!envVar("NO_COLOR").empty()) return ColorLevel::Mono;
    if (!stdoutIsTerminal()) return ColorLevel::Plain;
    if (envVar("TERM") == "dumb") return ColorLevel::Mono;
#if defined(_WIN32)
    return ColorLevel::TrueColor; // Windows Terminal and Windows 10+ consoles
#else
    std::string ct = envVar("COLORTERM");
    if (ct.find("truecolor") != std::string::npos || ct.find("24bit") != std::string::npos)
        return ColorLevel::TrueColor;
    return ColorLevel::Basic16;
#endif
}

} // namespace

std::string envVar(const char* name) {
#if defined(_WIN32)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || !buf) return "";
    std::string v(buf);
    free(buf);
    return v;
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

bool stdoutIsTerminal() {
#if defined(_WIN32)
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(fileno(stdout)) != 0;
#endif
}

int terminalWidth() {
#if defined(_WIN32)
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info))
        return info.srWindow.Right - info.srWindow.Left + 1;
    return 0;
#else
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) return ws.ws_col;
    return 0;
#endif
}

void initTheme() {
    gLevel = detectLevel();
    std::string name = envVar("POLYSHELL_THEME");
    if (name.empty() && !themeFile().empty()) {
        std::ifstream f(themeFile());
        std::getline(f, name);
        while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
    }
    if (const Palette* p = findPalette(name)) gPalette = p;
}

bool setTheme(const std::string& name) {
    const Palette* p = findPalette(name);
    if (!p) return false;
    gPalette = p;
    if (!themeFile().empty()) {
        std::ofstream f(themeFile(), std::ios::trunc);
        f << name << "\n";
    }
    return true;
}

std::string themeName() { return gPalette->name; }

std::vector<std::string> themeNames() {
    std::vector<std::string> out;
    for (const auto& p : kPalettes) out.push_back(p.name);
    return out;
}

ColorLevel colorLevel() { return gLevel; }
void setColorLevelForTest(ColorLevel level) { gLevel = level; }

std::string paint(Role role, const std::string& text) {
    std::string p = prefix(role);
    return p.empty() ? text : p + text + "\x1b[0m";
}

std::string bold(const std::string& text) {
    return gLevel == ColorLevel::Plain ? text : "\x1b[1m" + text + "\x1b[0m";
}

std::string dimText(const std::string& text) { return paint(Role::Dim, text); }

std::string gradient(const std::string& text) {
    if (gLevel == ColorLevel::Plain) return text;
    if (gLevel != ColorLevel::TrueColor || gPalette->mono) return bold(text);
    std::vector<std::string> chars; // UTF-8 aware split
    for (size_t i = 0; i < text.size();) {
        size_t n = 1;
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= 0xF0) n = 4; else if (c >= 0xE0) n = 3; else if (c >= 0xC0) n = 2;
        chars.push_back(text.substr(i, n));
        i += n;
    }
    std::string out;
    size_t last = chars.size() > 1 ? chars.size() - 1 : 1;
    for (size_t i = 0; i < chars.size(); ++i) {
        double t = static_cast<double>(i) / static_cast<double>(last) * 2.0; // 0..2 across the two segments
        int seg = t >= 1.0 ? 1 : 0;
        double f = t - seg;
        const Rgb& a = gPalette->grad[seg];
        const Rgb& b = gPalette->grad[seg + 1];
        Rgb c{static_cast<int>(a.r + (b.r - a.r) * f), static_cast<int>(a.g + (b.g - a.g) * f),
              static_cast<int>(a.b + (b.b - a.b) * f)};
        out += "\x1b[1;" + rgbCode(c) + "m" + chars[i];
    }
    return out + "\x1b[0m";
}

size_t visibleWidth(const std::string& s) {
    size_t w = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0x1b) { // skip ESC [ ... letter
            ++i;
            if (i < s.size() && s[i] == '[') {
                ++i;
                while (i < s.size() && !std::isalpha(static_cast<unsigned char>(s[i]))) ++i;
            }
            continue;
        }
        if ((c & 0xC0) != 0x80) ++w; // count lead bytes only
    }
    return w;
}
