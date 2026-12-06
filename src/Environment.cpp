#include "Environment.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

// Strips surrounding quotes some /etc/os-release values wrap their content in.
std::string stripQuotes(std::string value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

// True if `name` resolves to an executable on PATH, without printing anything.
bool commandExists(const std::string& name) {
#if defined(_WIN32)
    std::string cmd = "where " + name + " >nul 2>nul";
#else
    std::string cmd = "command -v " + name + " >/dev/null 2>&1";
#endif
    return std::system(cmd.c_str()) == 0;
}

void detectLinuxDistro(EnvironmentInfo& env) {
    std::ifstream osRelease("/etc/os-release");
    if (!osRelease) return;

    std::string line;
    while (std::getline(osRelease, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = stripQuotes(line.substr(eq + 1));
        if (key == "ID") env.distroId = value;
        else if (key == "PRETTY_NAME") env.distroName = value;
    }
}

void detectWSL(EnvironmentInfo& env) {
    std::ifstream procVersion("/proc/version");
    if (!procVersion) return;
    std::ostringstream oss;
    oss << procVersion.rdbuf();
    env.isWSL = toLower(oss.str()).find("microsoft") != std::string::npos;
}

void detectPackageManager(EnvironmentInfo& env) {
#if defined(_WIN32)
    for (const char* pm : {"winget", "choco", "scoop"}) {
        if (commandExists(pm)) {
            env.packageManager = pm;
            return;
        }
    }
#else
    // Order reflects which manager "owns" the system on distros where more
    // than one happens to be installed (e.g. snap alongside apt).
    for (const char* pm : {"brew", "apt-get", "dnf", "yum", "pacman", "zypper", "apk"}) {
        if (commandExists(pm)) {
            env.packageManager = pm;
            return;
        }
    }
#endif
}

void detectShells(EnvironmentInfo& env) {
    const char* candidates[] = {
#if defined(_WIN32)
        "powershell.exe", "pwsh", "bash", "wsl",
#elif defined(__APPLE__)
        "pwsh", "zsh", "bash",
#else
        "pwsh", "bash",
#endif
    };
    for (const char* shell : candidates) {
        if (commandExists(shell)) env.availableShells.emplace_back(shell);
    }
}

} // namespace

EnvironmentInfo detectEnvironment() {
    EnvironmentInfo env;

#if defined(_WIN32)
    env.osName = "Windows";
#elif defined(__APPLE__)
    env.osName = "macOS";
#else
    env.osName = "Linux";
    detectLinuxDistro(env);
    detectWSL(env);
#endif

    detectPackageManager(env);
    detectShells(env);
    env.unixShell = chooseUnixShell(env.osName, env.availableShells);

    // Windows hosts translate the user's Bash muscle-memory into PowerShell.
    // Linux/macOS hosts do the opposite: PowerShell (pwsh) is the "foreign"
    // shell here, so input is assumed to be PowerShell-flavored and gets
    // translated into the native Bash the user's distro actually runs.
    env.defaultDirection =
        env.osName == "Windows" ? Direction::BashToPowerShell : Direction::PowerShellToBash;

    return env;
}

std::string describeEnvironment(const EnvironmentInfo& env) {
    std::ostringstream oss;
    oss << "OS: " << env.osName;
    if (!env.distroName.empty()) oss << " (" << env.distroName << ")";
    if (env.isWSL) oss << " [WSL]";
    oss << "\n";

    if (!env.packageManager.empty()) oss << "Package manager: " << env.packageManager << "\n";

    oss << "Available shells: ";
    if (env.availableShells.empty()) {
        oss << "none detected";
    } else {
        for (size_t i = 0; i < env.availableShells.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << env.availableShells[i];
        }
    }
    oss << "\n";

    oss << "Default translation direction: " << directionName(env.defaultDirection);
    return oss.str();
}
