#pragma once
#include <string>
#include <vector>

struct Routed {
    enum class Action { Nothing, Run, Clear };
    Action action = Action::Nothing;
    std::string command;
    std::vector<std::string> notes;
};

Routed routeLine(const std::string& raw, bool hostIsWindows = true);
