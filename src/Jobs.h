#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ShellBackend.h"

class Jobs {
public:
    using Factory = std::function<std::unique_ptr<ShellBackend>()>;
    using Setup = std::function<void(ShellBackend&)>;

    Jobs(Factory make, Setup init);
    ~Jobs();

    Jobs(const Jobs&) = delete;
    Jobs& operator=(const Jobs&) = delete;

    using Live = std::function<void(const std::string&)>;
    int start(const std::string& command, const std::string& workDir, Live live = nullptr);
    std::string reap();
    std::string list();
    std::string show(int id);
    bool stop(int id);
    size_t running();

private:
    struct Job {
        int id = 0;
        std::string command;
        std::unique_ptr<ShellBackend> shell;
        std::thread thread;
        std::mutex mu;
        std::string output;
        bool stopRequested = false;
        bool failedToStart = false;
        Live live;
        std::atomic<bool> done{false};
        std::chrono::steady_clock::time_point began;
        std::chrono::steady_clock::time_point ended;
    };
    void work(Job& job, std::string command, std::string workDir);
    Job* find(int id);

    Factory make_;
    Setup init_;
    std::mutex mu_;
    std::vector<std::unique_ptr<Job>> jobs_;
    int nextId_ = 1;
};
