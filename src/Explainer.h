#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace explainer {

struct Topic {
    std::string id;
    std::string title;
    std::string summary;
    std::vector<std::string> body;
    std::string wizard;
};

struct Context {
    std::vector<std::string> scriptDirs;
    std::string currentDir;
};

using Ask = std::function<std::optional<std::string>(const std::string&)>;

const std::vector<Topic>& topics();
const Topic* findTopic(const std::string& idOrNumber);
std::vector<std::string> wizardIds();

void showTopic(const Topic& t);

std::vector<std::string> runWizard(const std::string& id, const Ask& ask, const Context& ctx);

std::vector<std::string> runMenu(const Ask& ask, const Context& ctx);

}
