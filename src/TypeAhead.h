#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

class TypeAhead {
public:
    TypeAhead() = default;
    ~TypeAhead();

    TypeAhead(const TypeAhead&) = delete;
    TypeAhead& operator=(const TypeAhead&) = delete;

    using NowHandler = std::function<std::string(const std::string&)>;
    void setNowHandler(NowHandler handler) { now_ = std::move(handler); }

    void start();
    void stop();

    std::optional<std::string> pop();
    size_t clear();
    size_t queued() const;
    std::string takeBuffer();

    void write(const std::string& text);
    void drawSpinner(const std::string& frame);
    void eraseSpinner();

private:
    void loop();
    void handleChar(int c);
    void draw();
    void erase();
    void printLocked(const std::string& text);

    mutable std::mutex mu_;
    std::deque<std::string> queue_;
    std::string buffer_;
    std::string frame_;
    NowHandler now_;
    bool lineDrawn_ = false;
    bool atLineStart_ = true;
    bool active_ = false;

    std::atomic<bool> stop_{false};
    std::thread thread_;
    bool rawSet_ = false;
    struct SavedTerm;
    SavedTerm* saved_ = nullptr;
};
