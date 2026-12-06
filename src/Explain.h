#pragma once
#include <string>
#include <vector>

namespace explain {

struct Line {
    int indent;
    std::string token;
    std::string meaning;
};

std::vector<Line> explainCommand(const std::string& command);

}
