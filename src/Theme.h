#pragma once
#include <string>
#include <vector>

enum class Role { Typed, Translated, Dim, Error, Ok, Accent, Bash, Pwsh, Phrase, Flag, Str };

enum class ColorLevel { Plain, Mono, Basic16, TrueColor };

std::string envVar(const char* name);

void initTheme();
bool setTheme(const std::string& name);
std::string themeName();
std::vector<std::string> themeNames();
ColorLevel colorLevel();
void setColorLevelForTest(ColorLevel level);

std::string paint(Role role, const std::string& text);
std::string bold(const std::string& text);
std::string dimText(const std::string& text);
std::string gradient(const std::string& text);

size_t visibleWidth(const std::string& s);
int terminalWidth();
bool stdoutIsTerminal();
