#pragma once
#include <string>
#include <vector>

namespace newwin {

struct Request {
    std::string exe;
    std::string dir;
    bool window = false;
    bool inWindowsTerminal = false;
    bool inVSCode = false;
    std::string vscodeScheme = "vscode";
};

std::string vscodeUri(const Request& req);

std::vector<std::string> buildArgv(const Request& req);

std::string commandLine(const std::vector<std::string>& argv);

bool launch(const Request& req, std::string& error);

bool launchDetached(const std::vector<std::string>& argv, const std::string& dir, std::string& error);

}
