#include "ShellBackend.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <mutex>
#include <sstream>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

std::atomic<bool> gInterruptRequested{false};

namespace {
// Printed after every command so the reader loop knows where output ends.
// Includes the process id to make accidental collisions with real output
// vanishingly unlikely. `echo` works as a sentinel-printing command in both
// PowerShell (it's a built-in alias for Write-Output) and Bash.
std::string sentinelFor(long pid) {
    std::ostringstream oss;
    oss << "__POLYSHELL_DONE_" << pid << "__";
    return oss.str();
}
// Hands over the part of `output` that is surely not the start of the sentinel
// (a piece of the marker may still be arriving), from `emitted` on.
void emitSafe(const std::string& output, const std::string& sentinel, size_t& emitted,
              const std::function<void(const std::string&)>& onData, bool final) {
    if (!onData) return;
    size_t limit = output.size();
    if (!final) {
        // Keep back only a tail that looks like the beginning of the sentinel.
        size_t hold = 0;
        for (size_t n = std::min(sentinel.size() - 1, output.size()); n > 0; --n) {
            if (output.compare(output.size() - n, n, sentinel, 0, n) == 0) { hold = n; break; }
        }
        limit = output.size() - hold;
    }
    if (limit > emitted) {
        onData(output.substr(emitted, limit - emitted));
        emitted = limit;
    }
}

bool isPowerShellExe(const std::string& exe) {
    return exe.find("pwsh") != std::string::npos || exe.find("powershell") != std::string::npos;
}

// Line before the command: a stale native exit code must not make a later cmdlet look failed.
std::string preludeFor(bool powershell, const char* eol) {
    return powershell ? std::string("$global:LASTEXITCODE = 0") + eol : std::string();
}

// Line after the command: prints the sentinel directly followed by the exit status of the command.
std::string statusLineFor(bool powershell, const std::string& sentinel, const char* eol) {
    if (powershell)
        return "$__psq = $?; echo (\"" + sentinel + "\" + $(if ($LASTEXITCODE) { $LASTEXITCODE } elseif ($__psq) { 0 } else { 1 }))" + eol;
    return "echo " + sentinel + "$?" + eol;
}

// Reads the digits after the sentinel at `pos`; the line must be complete (newline seen).
bool parseStatus(const std::string& output, size_t pos, size_t sentinelSize, int& code) {
    size_t start = pos + sentinelSize;
    size_t nl = output.find('\n', start);
    if (nl == std::string::npos) return false;
    code = 0;
    for (size_t i = start; i < nl; ++i) {
        if (output[i] >= '0' && output[i] <= '9') code = code * 10 + (output[i] - '0');
        if (code > 100000) break;
    }
    return true;
}
} // namespace

#if defined(_WIN32)

struct ShellBackend::Impl {
    std::string exe;
    std::vector<std::string> args;
    HANDLE stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr;
    PROCESS_INFORMATION procInfo{};
    std::string sentinel;
    bool running = false;
    bool interrupted = false;
    bool background = false;     // ignores Ctrl+C of the foreground
    std::atomic<bool> killed{false};
    int lastCode = 0;
};

ShellBackend::ShellBackend(std::string exe, std::vector<std::string> args) : impl_(new Impl()) {
    impl_->exe = std::move(exe);
    impl_->args = std::move(args);
}

ShellBackend::~ShellBackend() {
    if (impl_->running) {
        run("exit");
        WaitForSingleObject(impl_->procInfo.hProcess, 2000);
    }
    if (impl_->stdinWrite) CloseHandle(impl_->stdinWrite);
    if (impl_->stdoutRead) CloseHandle(impl_->stdoutRead);
    if (impl_->procInfo.hProcess) CloseHandle(impl_->procInfo.hProcess);
    if (impl_->procInfo.hThread) CloseHandle(impl_->procInfo.hThread);
    delete impl_;
}

bool ShellBackend::start() {
    // Parallel starts must not inherit each other's pipe ends (that keeps a pipe open for good).
    static std::mutex startMutex;
    std::lock_guard<std::mutex> startLock(startMutex);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdinRead = nullptr, stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr, stdoutWrite = nullptr;

    if (!CreatePipe(&stdinRead, &stdinWrite, &sa, 0)) return false;
    if (!SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0)) return false;

    if (!CreatePipe(&stdoutRead, &stdoutWrite, &sa, 0)) return false;
    if (!SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0)) return false;

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags |= STARTF_USESTDHANDLES;
    si.hStdInput = stdinRead;
    si.hStdOutput = stdoutWrite;
    si.hStdError = stdoutWrite;

    std::string cmdLine = impl_->exe;
    for (const auto& a : impl_->args) cmdLine += " " + a;

    std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back('\0');

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessA(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                              nullptr, nullptr, &si, &pi);

    CloseHandle(stdinRead);
    CloseHandle(stdoutWrite);

    if (!ok) {
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        return false;
    }

    impl_->stdinWrite = stdinWrite;
    impl_->stdoutRead = stdoutRead;
    impl_->procInfo = pi;
    impl_->sentinel = sentinelFor(static_cast<long>(pi.dwProcessId));
    impl_->running = true;
    return true;
}

void ShellBackend::setBackground(bool on) { impl_->background = on; }

void ShellBackend::terminate() {
    if (!impl_->running) return;
    impl_->killed = true;
    // taskkill /T ends the shell and every script it started.
    std::string kill = "taskkill /F /T /PID " + std::to_string(impl_->procInfo.dwProcessId);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> kb(kill.begin(), kill.end());
    kb.push_back('\0');
    if (CreateProcessA(nullptr, kb.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    TerminateProcess(impl_->procInfo.hProcess, 1);
}

bool ShellBackend::isRunning() const { return impl_->running; }
bool ShellBackend::interrupted() const { return impl_->interrupted; }
int ShellBackend::lastExitCode() const { return impl_->lastCode; }

bool ShellBackend::restart() {
    if (impl_->stdinWrite) CloseHandle(impl_->stdinWrite);
    if (impl_->stdoutRead) CloseHandle(impl_->stdoutRead);
    if (impl_->procInfo.hProcess) CloseHandle(impl_->procInfo.hProcess);
    if (impl_->procInfo.hThread) CloseHandle(impl_->procInfo.hThread);
    impl_->stdinWrite = impl_->stdoutRead = nullptr;
    impl_->procInfo = PROCESS_INFORMATION{};
    impl_->running = false;
    impl_->interrupted = false;
    impl_->killed = false;
    return start();
}

std::string ShellBackend::run(const std::string& command, const std::function<void(const std::string&)>& onData) {
    if (!impl_->running) return "";

    impl_->interrupted = false;
    if (!impl_->background) gInterruptRequested = false;
    bool ps = isPowerShellExe(impl_->exe);
    impl_->lastCode = 0;
    std::string toSend = preludeFor(ps, "\r\n") + command + "\r\n" + statusLineFor(ps, impl_->sentinel, "\r\n");
    DWORD written = 0;
    WriteFile(impl_->stdinWrite, toSend.data(), static_cast<DWORD>(toSend.size()), &written, nullptr);

    std::string output;
    size_t emitted = 0;
    char buf[4096];
    for (;;) {
        if (!impl_->background && gInterruptRequested.exchange(false)) {
            // taskkill /T ends the shell and every script it started.
            std::string kill = "taskkill /F /T /PID " + std::to_string(impl_->procInfo.dwProcessId);
            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            std::vector<char> kb(kill.begin(), kill.end());
            kb.push_back('\0');
            if (CreateProcessA(nullptr, kb.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                WaitForSingleObject(pi.hProcess, 5000);
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
            TerminateProcess(impl_->procInfo.hProcess, 1);
            impl_->interrupted = true;
            impl_->running = false;
            emitSafe(output, impl_->sentinel, emitted, onData, true);
            return output;
        }
        if (impl_->killed) break;
        DWORD available = 0;
        if (!PeekNamedPipe(impl_->stdoutRead, nullptr, 0, nullptr, &available, nullptr)) break;

        DWORD read = 0;
        if (available > 0) {
            if (!ReadFile(impl_->stdoutRead, buf, sizeof(buf), &read, nullptr) || read == 0) break;
            output.append(buf, read);
        } else {
            Sleep(5);
        }

        size_t pos = output.find(impl_->sentinel);
        if (pos != std::string::npos) {
            // The exit status follows the sentinel; wait until that line is complete.
            if (parseStatus(output, pos, impl_->sentinel.size(), impl_->lastCode)) {
                output.erase(pos);
                emitSafe(output, impl_->sentinel, emitted, onData, true);
                return output;
            }
            emitSafe(output.substr(0, pos), impl_->sentinel, emitted, onData, true);
            continue;
        }
        emitSafe(output, impl_->sentinel, emitted, onData, false);
    }
    if (impl_->killed) { impl_->interrupted = true; impl_->running = false; }
    emitSafe(output, impl_->sentinel, emitted, onData, true);
    return output;
}

#else // POSIX

struct ShellBackend::Impl {
    std::string exe;
    std::vector<std::string> args;
    int stdinWriteFd = -1;
    int stdoutReadFd = -1;
    pid_t pid = -1;
    std::string sentinel;
    bool running = false;
    bool interrupted = false;
    bool background = false;     // ignores Ctrl+C of the foreground
    std::atomic<bool> killed{false};
    int lastCode = 0;
};

ShellBackend::ShellBackend(std::string exe, std::vector<std::string> args) : impl_(new Impl()) {
    impl_->exe = std::move(exe);
    impl_->args = std::move(args);
}

ShellBackend::~ShellBackend() {
    if (impl_->running) {
        run("exit");
        int status = 0;
        waitpid(impl_->pid, &status, 0);
    }
    if (impl_->stdinWriteFd >= 0) close(impl_->stdinWriteFd);
    if (impl_->stdoutReadFd >= 0) close(impl_->stdoutReadFd);
    delete impl_;
}

bool ShellBackend::start() {
    int inPipe[2];  // parent writes -> child stdin
    int outPipe[2]; // child stdout -> parent reads
    if (pipe(inPipe) != 0) return false;
    if (pipe(outPipe) != 0) return false;

    pid_t pid = fork();
    if (pid < 0) return false;

    if (pid == 0) {
        setpgid(0, 0);  // own process group, so Ctrl+C can end the shell and its scripts
        dup2(inPipe[0], STDIN_FILENO);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(outPipe[1], STDERR_FILENO);
        close(inPipe[0]);
        close(inPipe[1]);
        close(outPipe[0]);
        close(outPipe[1]);

        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(impl_->exe.c_str()));
        for (auto& a : impl_->args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);

        execvp(impl_->exe.c_str(), argv.data());
        _exit(127); // exec failed
    }

    close(inPipe[0]);
    close(outPipe[1]);

    impl_->stdinWriteFd = inPipe[1];
    impl_->stdoutReadFd = outPipe[0];
    impl_->pid = pid;
    impl_->sentinel = sentinelFor(static_cast<long>(pid));
    impl_->running = true;
    return true;
}

void ShellBackend::setBackground(bool on) { impl_->background = on; }

void ShellBackend::terminate() {
    if (!impl_->running) return;
    impl_->killed = true;
    kill(-impl_->pid, SIGKILL);
}

bool ShellBackend::isRunning() const { return impl_->running; }
bool ShellBackend::interrupted() const { return impl_->interrupted; }
int ShellBackend::lastExitCode() const { return impl_->lastCode; }

bool ShellBackend::restart() {
    if (impl_->stdinWriteFd >= 0) close(impl_->stdinWriteFd);
    if (impl_->stdoutReadFd >= 0) close(impl_->stdoutReadFd);
    impl_->stdinWriteFd = impl_->stdoutReadFd = -1;
    impl_->running = false;
    impl_->interrupted = false;
    impl_->killed = false;
    return start();
}

std::string ShellBackend::run(const std::string& command, const std::function<void(const std::string&)>& onData) {
    if (!impl_->running) return "";

    impl_->interrupted = false;
    if (!impl_->background) gInterruptRequested = false;
    bool ps = isPowerShellExe(impl_->exe);
    impl_->lastCode = 0;
    std::string toSend = preludeFor(ps, "\n") + command + "\n" + statusLineFor(ps, impl_->sentinel, "\n");
    ssize_t written = write(impl_->stdinWriteFd, toSend.data(), toSend.size());
    (void)written;

    std::string output;
    size_t emitted = 0;
    char buf[4096];
    for (;;) {
        ssize_t n = read(impl_->stdoutReadFd, buf, sizeof(buf));
        if (!impl_->background && gInterruptRequested.exchange(false)) {  // SIGINT interrupts read() (no SA_RESTART)
            kill(-impl_->pid, SIGKILL);
            int status = 0;
            waitpid(impl_->pid, &status, 0);
            impl_->interrupted = true;
            impl_->running = false;
            emitSafe(output, impl_->sentinel, emitted, onData, true);
            return output;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        output.append(buf, n);

        size_t pos = output.find(impl_->sentinel);
        if (pos != std::string::npos) {
            // The exit status follows the sentinel; wait until that line is complete.
            if (parseStatus(output, pos, impl_->sentinel.size(), impl_->lastCode)) {
                output.erase(pos);
                emitSafe(output, impl_->sentinel, emitted, onData, true);
                return output;
            }
            emitSafe(output.substr(0, pos), impl_->sentinel, emitted, onData, true);
            continue;
        }
        emitSafe(output, impl_->sentinel, emitted, onData, false);
    }
    if (impl_->killed) {
        int status = 0;
        waitpid(impl_->pid, &status, 0);
        impl_->interrupted = true;
        impl_->running = false;
    }
    emitSafe(output, impl_->sentinel, emitted, onData, true);
    return output;
}

#endif

ShellBackend ShellBackend::forPowerShell() {
#if defined(_WIN32)
    // Prefer PowerShell 7: the translator emits && and || verbatim, which
    // Windows PowerShell 5.1 rejects. Fall back to 5.1 if pwsh isn't installed.
    char found[MAX_PATH];
    bool hasPwsh = SearchPathA(nullptr, "pwsh.exe", nullptr, MAX_PATH, found, nullptr) > 0;
    return ShellBackend(hasPwsh ? "pwsh.exe" : "powershell.exe",
                         {"-NoLogo", "-NoProfile", "-NonInteractive", "-Command", "-"});
#else
    return ShellBackend("pwsh", {"-NoLogo", "-NoProfile", "-NonInteractive", "-Command", "-"});
#endif
}

ShellBackend ShellBackend::forBash() {
#if defined(_WIN32)
    // Relies on Git-for-Windows/WSL bash being on PATH.
    return ShellBackend("bash.exe", {"--norc", "--noprofile", "-s"});
#else
    return ShellBackend("bash", {"--norc", "--noprofile", "-s"});
#endif
}

ShellBackend ShellBackend::forUnixShell(const std::string& shell) {
#if !defined(_WIN32)
    // -f: no rc files (zsh's analogue of bash --norc --noprofile).
    if (shell == "zsh") return ShellBackend("zsh", {"-f", "-s"});
#else
    (void)shell;
#endif
    return forBash();
}

std::string ShellBackend::unixShellInit(const std::string& shell) {
    // Make zsh behave like bash for what the translator emits: unquoted
    // $var is word-split, a glob without match passes through instead of
    // erroring, arrays are 0-based, and '#' comments work interactively.
    if (shell == "zsh")
        return "setopt SH_WORD_SPLIT; unsetopt NOMATCH; setopt KSH_ARRAYS; setopt INTERACTIVE_COMMENTS";
    return "";
}
