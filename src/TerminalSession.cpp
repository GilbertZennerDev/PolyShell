#include "TerminalSession.h"

#include <chrono>
#include <filesystem>

#include "LineRouter.h"
#include "Util.h"

namespace {

std::string quoteForPowerShell(const std::string& s) {
    std::string out = "'";
    for (char c : s) out += c == '\'' ? std::string("''") : std::string(1, c);
    return out + "'";
}

}  // namespace

TerminalSession::TerminalSession(const std::string& startDir) : backend_(ShellBackend::forPowerShell()) {
    started_ = backend_.start();
    if (!started_) {
        emit("\x1b[91mPowerShell wurde nicht gefunden.\x1b[0m\n");
        return;
    }
    std::error_code ec;
    if (!startDir.empty() && std::filesystem::is_directory(startDir, ec))
        backend_.run("Set-Location -LiteralPath " + quoteForPowerShell(startDir));
    std::string where = util::trim(backend_.run("(Get-Location).Path"));
    std::lock_guard<std::mutex> lk(mu_);
    cwd_ = where;
}

TerminalSession::~TerminalSession() { shutdown(); }

void TerminalSession::emit(const std::string& text) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        output_.feed(text);
    }
    ++version_;
}

std::string TerminalSession::cwd() {
    std::lock_guard<std::mutex> lk(mu_);
    return cwd_;
}

std::string TerminalSession::plainOutput() {
    std::lock_guard<std::mutex> lk(mu_);
    return output_.plain();
}

void TerminalSession::submit(const std::string& rawLine) {
    std::string line = util::trim(rawLine);
    if (line.empty() || shuttingDown_ || !started_) return;
    std::lock_guard<std::mutex> lk(mu_);
    queue_.push_back(line);
    if (busy_) return;
    if (worker_.joinable()) worker_.join();  // previous loop has already ended
    busy_ = true;
    worker_ = std::thread([this] { workLoop(); });
}

void TerminalSession::workLoop() {
    for (;;) {
        std::string line;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (queue_.empty() || shuttingDown_) {
                busy_ = false;
                idleCv_.notify_all();
                return;
            }
            line = queue_.front();
            queue_.pop_front();
        }
        runOne(line);
    }
}

void TerminalSession::runOne(const std::string& line) {
    emit("\x1b[92m> " + line + "\x1b[0m\n");
    Routed routed = routeLine(line);
    for (const auto& note : routed.notes)
        emit((note.rfind("cleaned", 0) == 0 ? "\x1b[2m  " : "\x1b[93m  ") + note + "\x1b[0m\n");
    if (routed.action == Routed::Action::Clear) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            output_.clear();
        }
        ++version_;
        return;
    }
    if (routed.action != Routed::Action::Run) return;

    backend_.run(routed.command, [this](const std::string& chunk) { emit(chunk); });
    exitCode_ = backend_.lastExitCode();

    if (backend_.interrupted() || interruptRequested_.exchange(false)) {
        if (shuttingDown_) return;
        emit("\x1b[91m^C\x1b[0m\n");
        std::string keep = cwd();
        backend_.restart();
        if (!keep.empty()) backend_.run("Set-Location -LiteralPath " + quoteForPowerShell(keep));
        return;
    }
    if (exitCode_ != 0) emit("\x1b[2m\x1b[91m(exit " + std::to_string(exitCode_.load()) + ")\x1b[0m\n");
    std::string where = util::trim(backend_.run("(Get-Location).Path"));
    if (!where.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        cwd_ = where;
    }
}

void TerminalSession::interrupt() {
    if (!busy_) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
    }
    interruptRequested_ = true;
    backend_.terminate();
}

void TerminalSession::shutdown() {
    shuttingDown_ = true;
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
    }
    if (started_) backend_.terminate();
    if (worker_.joinable()) worker_.join();
}

bool TerminalSession::waitIdle(int timeoutMs) {
    std::unique_lock<std::mutex> lk(mu_);
    return idleCv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [this] { return !busy_ && queue_.empty(); });
}
