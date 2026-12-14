#pragma once
#include <string>
#include <vector>

struct CompileOptions {
    std::string source;
    std::string output;
    std::vector<std::string> flags;
    std::string standard = "c++17";
    bool verbose = false;
};

CompileOptions parseCompileCommand(const std::vector<std::string>& args);

int executeCompile(const CompileOptions& opts);

bool ensureCompilerAvailable();

std::string getCompilerPath();

int setupCompiler();

int runMake(const std::vector<std::string>& args, const std::string& dir = "");

std::string getMakePath();
