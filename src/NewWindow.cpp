#include "NewWindow.h"

#include <cctype>
#include <cstdlib>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace newwin {

namespace {

std::string quoteWin(const std::string& a) {
    if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : a) {
        if (c == '\\') { ++backslashes; continue; }
        if (c == '"') out.append(backslashes * 2 + 1, '\\');
        else out.append(backslashes, '\\');
        backslashes = 0;
        out += c;
    }
    out.append(backslashes * 2, '\\');  // backslashes before the closing quote
    return out + "\"";
}

std::string percentEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

}  // namespace

std::string vscodeUri(const Request& req) {
    return req.vscodeScheme + "://gilbertzenner.polyshell-terminal/new?exe=" + percentEncode(req.exe) +
           "&cwd=" + percentEncode(req.dir);
}

std::vector<std::string> buildArgv(const Request& req) {
    const std::string cwdArg = "--cwd=" + req.dir;
    if (req.inVSCode) {
#if defined(_WIN32)
        return {"explorer.exe", vscodeUri(req)};
#elif defined(__APPLE__)
        return {"open", vscodeUri(req)};
#else
        return {"xdg-open", vscodeUri(req)};
#endif
    }
#if defined(_WIN32)
    if (req.inWindowsTerminal)
        return {"wt.exe", "-w", req.window ? "new" : "0", "new-tab", "-d", req.dir, req.exe, cwdArg};
    return {req.exe, cwdArg};
#elif defined(__APPLE__)
    auto sh = [](const std::string& s) {
        std::string o = "'";
        for (char c : s) o += c == '\'' ? std::string("'\\''") : std::string(1, c);
        return o + "'";
    };
    std::string script = "cd " + sh(req.dir) + "; " + sh(req.exe) + " " + sh(cwdArg);
    std::string esc;
    for (char c : script) { if (c == '\\' || c == '"') esc += '\\'; esc += c; }
    return {"osascript", "-e", "tell application \"Terminal\" to do script \"" + esc + "\"",
            "-e", "tell application \"Terminal\" to activate"};
#else
    return {"x-terminal-emulator", "-e", req.exe, cwdArg};
#endif
}

std::string commandLine(const std::vector<std::string>& argv) {
    std::string out;
    for (const auto& a : argv) out += (out.empty() ? "" : " ") + quoteWin(a);
    return out;
}

bool launch(const Request& req, std::string& error) {
    std::vector<std::string> argv = buildArgv(req);
#if defined(_WIN32)
    std::string cmd = commandLine(argv);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    DWORD flags = (req.inWindowsTerminal || req.inVSCode) ? CREATE_NO_WINDOW : CREATE_NEW_CONSOLE;
    std::string buf = cmd;
    if (!CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE, flags, nullptr,
                        req.dir.empty() ? nullptr : req.dir.c_str(), &si, &pi)) {
        if (req.inWindowsTerminal) {  // wt.exe not found: fall back to a plain new console
            Request plain = req;
            plain.inWindowsTerminal = false;
            return launch(plain, error);
        }
        error = "could not start a new PolyShell (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) { error = "fork failed"; return false; }
    if (pid == 0) {
        setsid();
        std::vector<char*> args;
        for (auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        _exit(127);
    }
    return true;
#endif
}

bool launchDetached(const std::vector<std::string>& argv, const std::string& dir, std::string& error) {
#if defined(_WIN32)
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::string buf = commandLine(argv);
    if (!CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr,
                        dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
        error = "could not start (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) { error = "fork failed"; return false; }
    if (pid == 0) {
        setsid();
        std::vector<char*> args;
        for (auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        _exit(127);
    }
    return true;
#endif
}

}  // namespace newwin
