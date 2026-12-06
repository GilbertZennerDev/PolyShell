#pragma once
#include <string>
#include <vector>

namespace nextcmd {

struct Probe {
    bool git = false;
    bool node = false;
    bool cmake = false;
    bool docker = false;
    bool python = false;
    bool makefile = false;
};

struct Suggestion {
    std::string label;
    std::vector<std::string> steps;
    std::string why;
    bool confirm = false;
    double score = 0;
};

Probe probeDir(const std::string& dir);

std::string signature(const std::string& line);

bool isDestructive(const std::string& line);

std::vector<Suggestion> suggest(const std::vector<std::string>& recent, const Probe& probe, size_t max = 5);

std::vector<Suggestion> goals(const Probe& probe);

}
