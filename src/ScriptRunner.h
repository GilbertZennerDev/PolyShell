#pragma once
#include <optional>
#include <string>
#include <vector>

struct ScriptCall {
    std::string command;
    std::string interpreter;
    bool missing = false;
};

std::optional<ScriptCall> scriptCall(const std::string& line, const std::string& dir, bool hostIsWindows);

std::optional<ScriptCall> scriptCallsIn(const std::string& line, const std::string& dir, bool hostIsWindows);

std::string interpreterFor(const std::string& ext, bool hostIsWindows);

std::optional<std::string> codeScriptLine(const std::string& line, const std::vector<std::string>& dirs,
                                          const std::string& cwd, bool hostIsWindows);
