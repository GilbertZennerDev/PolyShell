#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace langguide {

struct Option {
    std::string label;
    std::vector<std::pair<std::string, int>> bonus;
};

struct Question {
    std::string text;
    std::vector<Option> options;
};

struct Answers {
    int purpose = 0;
    int follow = 0;
    int priority = 0;
    int level = 0;
    int known = 0;
};

struct Pick {
    std::string lang;
    std::string framework;
    double score = 0;
    std::vector<std::string> reasons;
};

const Question& purposes();
const Question& followUp(int purpose);
const Question& priorities();
const Question& levels();
const Question& knownLanguages();

std::vector<Pick> recommend(const Answers& a, size_t count = 3);

using Ask = std::function<std::optional<std::string>(const std::string&)>;
void runGuide(const Ask& ask);

}
