#include "TerminalSession.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#include "Util.h"
#include "LineRouter.h"

namespace {

bool allDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

// The console exe that runs PolyShell's own commands (cd --reindex, lorem, ...).
std::string findConsoleExe() {
    namespace fs = std::filesystem;
    std::error_code ec;
#ifdef _WIN32
    const char* name = "polyshell.exe";
#else
    const char* name = "polyshell";
#endif
    if (const char* env = std::getenv("POLYSHELL_EXE"))
        if (fs::exists(env, ec)) return env;
    std::vector<fs::path> dirs;
#ifdef _WIN32
    char buf[MAX_PATH] = {0};
    if (GetModuleFileNameA(nullptr, buf, MAX_PATH)) dirs.push_back(fs::path(buf).parent_path());
#endif
#ifdef POLYSHELL_SOURCE_DIR
    fs::path src = POLYSHELL_SOURCE_DIR;
    for (const char* d : {"build-gui/Release", "build-gui", "build/Release", "build"}) dirs.push_back(src / d);
#endif
    for (const auto& d : dirs)
        if (fs::exists(d / name, ec)) return (d / name).string();
    return "";
}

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

std::string TerminalSession::runOwn(const std::string& line, const std::string& answer) {
    std::string exe = findConsoleExe();
    if (exe.empty()) {
        emit("\x1b[91mpolyshell.exe nicht gefunden (Umgebungsvariable POLYSHELL_EXE setzen).\x1b[0m\n");
        exitCode_ = 1;
        return "";
    }
    std::error_code ec;
    std::string cwdFile =
        (std::filesystem::temp_directory_path(ec) / ("polyshell_cwd_" + std::to_string(reinterpret_cast<uintptr_t>(this)) + ".txt")).string();
    std::filesystem::remove(cwdFile, ec);
    std::string cmd = quoteForPowerShell(answer) + " | & " + quoteForPowerShell(exe) + " " + quoteForPowerShell("--once=" + line) + " " +
                      quoteForPowerShell("--once-cwd=" + cwdFile);
    std::string collected;
    backend_.run(cmd, [this, &collected](const std::string& chunk) {
        collected += chunk;
        emit(chunk);
    });
    exitCode_ = backend_.lastExitCode();
    std::ifstream in(cwdFile, std::ios::binary);
    std::string target;
    std::getline(in, target);
    in.close();
    std::filesystem::remove(cwdFile, ec);
    target = util::trim(target);
    if (!target.empty() && target != cwd() && std::filesystem::is_directory(target, ec))
        backend_.run("Set-Location -LiteralPath " + quoteForPowerShell(target));
    return collected;
}

void TerminalSession::refreshCwd() {
    std::string where = util::trim(backend_.run("(Get-Location).Path"));
    if (where.empty()) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (where != cwd_) prevDir_ = cwd_;
    cwd_ = where;
}

void TerminalSession::runOne(const std::string& typed) {
    std::string line = typed;
    if (line == "!!" && !lastLine_.empty()) line = lastLine_;
    emit("\x1b[92m> " + line + "\x1b[0m\n");

    if (!pendingOwn_.empty()) {
        std::string again = pendingOwn_;
        pendingOwn_.clear();
        if (allDigits(line)) {
            runOwn(again, line);
            refreshCwd();
            return;
        }
    }
    if (line == "cd -" && !prevDir_.empty()) line = "cd " + quoteForPowerShell(prevDir_);
    if (line != "!!") lastLine_ = line;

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
    if (routed.action == Routed::Action::Own) {
        std::string rest = util::trim(routed.command);
        std::error_code ec;
        bool localCd = rest.rfind("cd ", 0) == 0 && std::filesystem::is_directory(std::filesystem::path(cwd()) / util::trim(rest.substr(3)), ec);
        if (!localCd) {
            std::string out = runOwn(routed.command, "");
            if (out.find("(Enter = cancel)>") != std::string::npos) {
                pendingOwn_ = routed.command;
                emit("\x1b[2m  Zahl eingeben, um zu wählen.\x1b[0m\n");
            }
            refreshCwd();
            return;
        }
        routed.command = "Set-Location -LiteralPath " + quoteForPowerShell(util::trim(rest.substr(3)));
    } else if (routed.action != Routed::Action::Run) {
        return;
    }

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
    refreshCwd();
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
