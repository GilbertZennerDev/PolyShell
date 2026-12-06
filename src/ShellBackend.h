#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>

extern std::atomic<bool> gInterruptRequested;

class ShellBackend {
public:
    ShellBackend(std::string exe, std::vector<std::string> args);
    ~ShellBackend();

    ShellBackend(const ShellBackend&) = delete;
    ShellBackend& operator=(const ShellBackend&) = delete;

    bool start();

    std::string run(const std::string& command, const std::function<void(const std::string&)>& onData = nullptr);

    bool isRunning() const;

    bool interrupted() const;
    int lastExitCode() const;
    void setBackground(bool on);
    void terminate();
    bool restart();

    static ShellBackend forPowerShell();
    static ShellBackend forBash();
    static ShellBackend forUnixShell(const std::string& shell);
    static std::string unixShellInit(const std::string& shell);

private:
    struct Impl;
    Impl* impl_;
};
