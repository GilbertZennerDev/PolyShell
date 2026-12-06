#include "DirIndex.h"

#include "Config.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_set>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

const char* kCacheHeader = "#polyshell-dirs v4";

// The cache only fits the roots it was built from; a changed list means a rescan.
std::string rootsLine(const std::vector<std::string>& roots) {
    std::string s = "#roots";
    for (const auto& r : roots) s += "|" + r;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string cachePath() {
    std::string home = homeDirectory();
    return home.empty() ? "" : home + "/.polyshell_dirs";
}

// Never useful jump targets and very expensive to walk into.
bool isSkipped(const std::string& lowerName) {
    static const std::unordered_set<std::string> names = {
        ".git", "node_modules", "__pycache__", "$recycle.bin", "system volume information",
        // Package/tool caches and Python environments: hundreds of thousands
        // of folders that nobody jumps into by name.
        "cache", "site-packages", "venv", "env", "conda-meta", "pkgs",
        // Build output (Gradle/Android, bundlers): generated copies of the source tree.
        "build", "intermediates", "dist", "obj",
    };
    return names.count(lowerName) != 0;
}

// OS internals directly below a root: pointless to index and slow to walk.
bool isSkippedTopLevel(const std::string& lowerName) {
#if defined(_WIN32)
    static const std::unordered_set<std::string> names = {"windows", "$windows.~bt", "$windows.~ws"};
#else
    static const std::unordered_set<std::string> names = {"proc", "sys", "dev", "run", "snap", "mnt", "lost+found"};
#endif
    return names.count(lowerName) != 0;
}

const int kMaxDepth = 40; // loop guard only; real trees are far shallower

std::atomic<size_t> g_scanned{0};

void walk(const fs::path& dir, int depthRemaining, bool topLevel, std::vector<std::string>& out) {
    if (depthRemaining <= 0) return;
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    fs::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        try {
            const auto& entry = *it;
            std::error_code dirEc;
            // Don't follow symlinks / junctions: they cause loops and duplicates.
            fs::file_status ls = entry.symlink_status(dirEc);
            if (dirEc || ls.type() != fs::file_type::directory) continue;

            std::string name = entry.path().filename().string();
            if (name.empty() || name[0] == '.') continue; // skip hidden dirs
            std::string lower = toLower(name);
            if (isSkipped(lower) || (topLevel && isSkippedTopLevel(lower))) continue;

            out.push_back(entry.path().string());
            ++g_scanned;
            walk(entry.path(), depthRemaining - 1, false, out);
        } catch (const std::exception&) {
            // unreadable / unconvertible name: skip this entry only
        }
    }
}

// Leaf name without building an fs::path (the index can hold millions of paths).
std::string leafOf(const std::string& p) {
    size_t end = p.find_last_not_of("/\\");
    if (end == std::string::npos) return "";
    size_t start = p.find_last_of("/\\", end);
    return p.substr(start == std::string::npos ? 0 : start + 1, end - (start == std::string::npos ? 0 : start + 1) + 1);
}

// Paths that are rarely what the user means: sorted after normal locations.
bool isSystemish(const std::string& lowerPath) {
    return lowerPath.find("\\appdata\\") != std::string::npos || lowerPath.find("\\programdata\\") != std::string::npos ||
           lowerPath.find("\\windows\\") != std::string::npos || lowerPath.find("\\program files") != std::string::npos ||
           lowerPath.find("/usr/") == 0 || lowerPath.find("/var/") == 0 || lowerPath.find("/opt/") == 0;
}

bool isUnder(const std::string& path, const std::string& dir) {
    if (dir.empty() || path.size() <= dir.size()) return false;
    if (toLower(path.substr(0, dir.size())) != toLower(dir)) return false;
    char c = path[dir.size()];
    return c == '\\' || c == '/' || dir.back() == '\\' || dir.back() == '/';
}

} // namespace

std::vector<std::string> defaultScanRoots() {
    std::vector<std::string> roots;
#if defined(_WIN32)
    // Gilbert's work lives below C:\Dev (WebApps, 42Projects, video_games, ...): indexing only it
    // is fast and gives no stray hits from other drives. Where it doesn't exist, fall back to all fixed drives.
    for (const char* dir : {"C:\\Dev"}) {
        std::error_code ec;
        if (fs::is_directory(dir, ec)) roots.push_back(dir);
    }
    if (!roots.empty()) return roots;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        std::string root = std::string(1, static_cast<char>('A' + i)) + ":\\";
        if (GetDriveTypeA(root.c_str()) == DRIVE_FIXED) roots.push_back(root);
    }
#else
    roots.push_back("/");
#endif
    return roots;
}

DirIndex loadDirIndex(const std::vector<std::string>& roots) {
    DirIndex index;
    std::string path = cachePath();
    if (path.empty()) return index;

    std::ifstream file(path);
    if (!file) return index;

    std::string line;
    if (!std::getline(file, line) || line != kCacheHeader) return index; // stale: old format
    if (!std::getline(file, line) || line != rootsLine(roots)) return index; // built for other roots
    while (std::getline(file, line)) {
        if (!line.empty()) index.paths.push_back(line);
    }
    return index;
}

DirIndex rebuildDirIndex(const std::vector<std::string>& roots) {
    DirIndex index;
    g_scanned = 0;
    // One thread per root: separate drives are scanned in parallel, which
    // matters a lot when one of them is a slow disk. The main thread only
    // reports progress.
    std::vector<std::vector<std::string>> perRoot(roots.size());
    std::vector<std::future<void>> jobs;
    for (size_t i = 0; i < roots.size(); ++i) {
        const std::string& root = roots[i];
        std::error_code ec;
        if (root.empty() || !fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
        perRoot[i].push_back(fs::path(root).string());
        jobs.push_back(std::async(std::launch::async, [&perRoot, i, root] { walk(root, kMaxDepth, true, perRoot[i]); }));
    }
    for (auto& job : jobs) {
        while (job.wait_for(std::chrono::milliseconds(250)) != std::future_status::ready)
            std::cout << "\r  scanning... " << g_scanned << " folders" << std::flush;
        job.get();
    }
    for (auto& v : perRoot) index.paths.insert(index.paths.end(), v.begin(), v.end());
    // Overlapping roots (a config root inside a drive root) would list folders twice.
    std::sort(index.paths.begin(), index.paths.end());
    index.paths.erase(std::unique(index.paths.begin(), index.paths.end()), index.paths.end());
    std::cout << "\r  scanned " << index.paths.size() << " folders.            \n";

    std::string path = cachePath();
    if (!path.empty()) {
        std::ofstream file(path, std::ios::trunc);
        file << kCacheHeader << "\n" << rootsLine(roots) << "\n";
        for (const auto& p : index.paths) file << p << "\n";
    }
    return index;
}

// Case-insensitive wildcard match of a whole folder name: '*' = any run of
// characters, '?' = exactly one. Both arguments are expected lower-case.
static bool globMatch(const std::string& pat, const std::string& str) {
    size_t p = 0, s = 0, star = std::string::npos, mark = 0;
    while (s < str.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == str[s])) { ++p; ++s; }
        else if (p < pat.size() && pat[p] == '*') { star = p++; mark = s; }
        else if (star != std::string::npos) { p = star + 1; s = ++mark; }
        else return false;
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

std::vector<std::string> findDirMatches(const DirIndex& index, const std::string& name,
                                        const std::string& cwd, bool& exact) {
    const std::string lname = toLower(name);
    const bool wildcard = lname.find_first_of("*?") != std::string::npos;
    std::vector<std::string> hits, partial;

    for (const auto& p : index.paths) {
        std::string lleaf = toLower(leafOf(p));
        if (wildcard) { if (globMatch(lname, lleaf)) hits.push_back(p); }
        else if (lleaf == lname) hits.push_back(p);
        else if (hits.empty() && lleaf.find(lname) != std::string::npos) partial.push_back(p);
    }

    exact = !hits.empty();
    std::vector<std::string>& result = exact ? hits : partial;

    auto rank = [&](const std::string& p) {
        int r = 0;
        if (!exact && toLower(leafOf(p)).rfind(lname, 0) != 0) r += 8; // prefix matches before "contains"
        if (!wildcard && leafOf(p) != name) r += 4; // exact-case first
        if (!isUnder(p, cwd)) r += 2;             // near the current directory next
        if (isSystemish(toLower(p))) r += 1;      // system locations last
        return r;
    };
    std::stable_sort(result.begin(), result.end(), [&](const std::string& a, const std::string& b) {
        int ra = rank(a), rb = rank(b);
        if (ra != rb) return ra < rb;
        if (a.size() != b.size()) return a.size() < b.size();
        return a < b;
    });
    // A same-named folder nested inside another hit (Java package dirs, copies in sub-projects)
    // is rarely the target: keep only the outermost ones.
    if (exact && result.size() > 1) {
        std::vector<std::string> outer;
        for (const auto& p : result) {
            bool nested = false;
            for (const auto& o : outer)
                if (isUnder(p, o)) { nested = true; break; }
            if (!nested) outer.push_back(p);
        }
        result = outer;
    }
    return result;
}
