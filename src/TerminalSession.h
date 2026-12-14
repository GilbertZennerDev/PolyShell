#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "AnsiBuffer.h"
#include "ShellBackend.h"

class TerminalSession {
public:
    explicit TerminalSession(const std::string& startDir = "");
    ~TerminalSession();
    TerminalSession(const TerminalSession&) = delete;
    TerminalSession& operator=(const TerminalSession&) = delete;

    void submit(const std::string& rawLine);
    void interrupt();
    void shutdown();
    bool busy() const { return busy_; }
    bool waitIdle(int timeoutMs);
    std::string cwd();
    int lastExitCode() const { return exitCode_; }
    unsigned version() const { return version_; }

    template <class F>
    void withOutput(F&& f) {
        std::lock_guard<std::mutex> lk(mu_);
        f(output_);
    }
    std::string plainOutput();

private:
    void workLoop();
    void runOne(const std::string& typed);
    void emit(const std::string& text);
    std::string runOwn(const std::string& line, const std::string& answer);
    void refreshCwd();

    std::string prevDir_, lastLine_, pendingOwn_;

    ShellBackend backend_;
    std::mutex mu_;
    std::condition_variable idleCv_;
    AnsiBuffer output_;
    std::string cwd_;
    std::deque<std::string> queue_;
    std::thread worker_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> interruptRequested_{false};
    std::atomic<int> exitCode_{0};
    std::atomic<unsigned> version_{0};
    bool started_ = false;
};
