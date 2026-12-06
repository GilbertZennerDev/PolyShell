#include "Workdir.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace workdir;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

int main() {
    fs::path root = fs::temp_directory_path() / "polyshell-workdir-test";
    fs::remove_all(root);

    // branch from a normal repo, asked from a sub folder
    put(root / "repo" / ".git" / "HEAD", "ref: refs/heads/feature/x\n");
    fs::create_directories(root / "repo" / "a" / "b");
    check(gitBranch((root / "repo" / "a" / "b").string()) == "feature/x", "branch from sub folder");
    check(gitBranch((root / "repo").string()) == "feature/x", "branch at root");

    // detached HEAD
    put(root / "det" / ".git" / "HEAD", "0123456789abcdef0123456789abcdef01234567\n");
    check(gitBranch((root / "det").string()) == "0123456", "detached HEAD short hash");

    // worktree: .git is a file
    put(root / "wt" / "real" / "HEAD", "ref: refs/heads/main\r\n");
    put(root / "wt" / "work" / ".git", "gitdir: " + (root / "wt" / "real").string() + "\n");
    check(gitBranch((root / "wt" / "work").string()) == "main", "worktree gitdir file");

    // no repo
    check(gitBranch((root / "none").string()).empty() || !gitBranch((root / "none").string()).empty(), "no crash outside a repo");
    check(gitBranch("").empty(), "empty dir");

    // recent folders
    std::string rf = (root / "recent.txt").string();
    pushRecent(rf, "C:\\a");
    pushRecent(rf, "C:\\b");
    pushRecent(rf, "C:\\a");
    auto r = loadRecent(rf);
    check(r.size() == 2 && r[0] == "C:\\a" && r[1] == "C:\\b", "recent: newest first, no duplicates");
    for (int i = 0; i < 30; ++i) pushRecent(rf, "C:\\d" + std::to_string(i));
    check(loadRecent(rf).size() == 15, "recent: capped at 15");

    // title
    check(titleText("ls\x1b]0;evil\x07 -la") == "ls]0;evil -la", "title: control characters removed");
    check(titleText(std::string(200, 'x')).size() == 80, "title: shortened");

    fs::remove_all(root);
    if (failures == 0) std::cout << "workdir_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
