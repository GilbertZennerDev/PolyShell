#pragma once
#include <string>
#include <vector>

struct Routed {
    enum class Action { Nothing, Run, Clear, Own };
    Action action = Action::Nothing;
    std::string command;
    std::vector<std::string> notes;
};

bool isOwnCommand(const std::string& line);

Routed routeLine(const std::string& raw, bool hostIsWindows = true);
