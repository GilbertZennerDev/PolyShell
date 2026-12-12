#include "UpdateCheck.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

#include "Config.h"
#include "Theme.h"

namespace {

std::string runGit(const std::string& args) {
#if defined(_WIN32)
    FILE* pipe = _popen(("git " + args + " 2>nul").c_str(), "r");
#else
    FILE* pipe = popen(("git " + args + " 2>/dev/null").c_str(), "r");
#endif
    if (!pipe) return "";
    std::string out;
    char buf[256];
    while (fgets(buf, sizeof buf, pipe)) out += buf;
#if defined(_WIN32)
    _pclose(pipe);
#else
    pclose(pipe);
#endif
    size_t end = out.find_first_of(" \t\r\n");
    return end == std::string::npos ? out : out.substr(0, end);
}

std::string cachePath() {
    std::string home = homeDirectory();
    return home.empty() ? "" : home + "/.polyshell_update";
}

// Cache file: first line = unix time of the last look, second line = origin HEAD.
void readCache(long long& when, std::string& remote) {
    when = 0;
    remote.clear();
    std::string path = cachePath();
    if (path.empty()) return;
    std::ifstream in(path);
    in >> when >> remote;
}

void refreshCache(const std::string& sourceDir) {
    std::string remote = runGit("-C \"" + sourceDir + "\" ls-remote origin HEAD");
    if (remote.empty()) return;  // offline: try again at the next start
    std::string path = cachePath();
    if (path.empty()) return;
    long long now = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
    std::ofstream(path, std::ios::trunc) << now << "\n" << remote << "\n";
}

} // namespace

UpdateState decideUpdate(const std::string& built, const std::string& local, const std::string& remote) {
    if (built.empty() || built == "unknown" || local.empty()) return UpdateState::Unknown;
    if (!remote.empty() && remote != local && remote != built) return UpdateState::NeedsPull;
    if (local != built) return UpdateState::NeedsBuild;
    return UpdateState::UpToDate;
}

std::string updateMessage(UpdateState state) {
    const std::string mark = paint(Role::Accent, "\xE2\x86\x91 Update available");
    if (state == UpdateState::NeedsBuild)
        return "  " + mark + paint(Role::Dim, " \xC2\xB7 the source folder is newer than this build \xC2\xB7 type ")
               + paint(Role::Typed, "update");
    if (state == UpdateState::NeedsPull)
        return "  " + mark + paint(Role::Dim, " \xC2\xB7 newer version on origin \xC2\xB7 run ")
               + paint(Role::Typed, "git pull") + paint(Role::Dim, " in the source folder, then type ")
               + paint(Role::Typed, "update");
    return "";
}

UpdateState checkForUpdate(const std::string& sourceDir, const std::string& builtCommit) {
    if (envVar("POLYSHELL_UPDATE_CHECK") == "0" || sourceDir.empty()) return UpdateState::Unknown;
    long long when;
    std::string remote;
    readCache(when, remote);
    long long now = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
    if (now - when > 24 * 3600) std::thread(refreshCache, sourceDir).detach();
    std::string local = runGit("-C \"" + sourceDir + "\" rev-parse HEAD");
    return decideUpdate(builtCommit, local, remote);
}
