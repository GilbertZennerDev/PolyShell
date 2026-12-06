#include "Tools.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>

namespace fs = std::filesystem;
using namespace tools;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static bool has(const CompareResult& r, Kind k, const std::string& path) {
    for (const auto& i : r.items)
        if (i.kind == k && i.path == path) return true;
    return false;
}

int main() {
    // ---- lorem ----
    {
        std::mt19937 r1(42), r2(42);
        std::string a = lorem(5, "", r1), b = lorem(5, "", r2);
        check(a == b, "lorem: same seed gives same text");
        check(std::count(a.begin(), a.end(), ' ') == 4, "lorem: 5 words = 4 spaces");
        std::mt19937 r3(7);
        std::string c = lorem(30, "ab", r3);
        bool ok = true;
        size_t pos = 0;
        while (pos < c.size()) {
            ok = ok && (c[pos] == 'a' || c[pos] == 'b');
            pos = c.find(' ', pos);
            if (pos == std::string::npos) break;
            ++pos;
        }
        check(ok, "lorem: first letters limited to 'ab'");
        check(lorem(0, "", r3).empty(), "lorem: 0 words = empty");
    }

    // ---- pw ----
    {
        check(charset("") == charset("stable") && !charset("").empty(), "pw: default set exists");
        check(charset("digits") == "0123456789", "pw: digits set");
        check(charset("nope").empty(), "pw: unknown set is empty");
        check(charset("stable").find('a') == std::string::npos, "pw: stable set has no 'a' (layout-dependent key)");
        check(entropyBits(10, 4) > 13.2 && entropyBits(10, 4) < 13.4, "pw: 4 digits = about 13.3 bits");
        check(entropyBits(1, 10) == 0, "pw: one symbol = 0 bits");
        std::string p = password("01", 200);
        check(p.size() == 200, "pw: length");
        check(p.find_first_not_of("01") == std::string::npos, "pw: only chars from the set");
        check(p.find('0') != std::string::npos && p.find('1') != std::string::npos, "pw: both symbols appear in 200 draws");
        check(password("abc", 0).empty() && password("", 5).empty(), "pw: empty on bad input");
        check(password("abcdefgh", 16) != password("abcdefgh", 16), "pw: two passwords differ");
    }

    // ---- formatSize ----
    check(formatSize(0) == "0 B", "size: 0");
    check(formatSize(1536) == "1.5 KB", "size: 1.5 KB");
    check(formatSize(2 * 1024 * 1024) == "2 MB", "size: 2 MB");

    // ---- compare ----
    fs::path base = fs::temp_directory_path() / "polyshell_tools_test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::path A = base / "a", B = base / "b";
    put(A / "same.txt", "hello");
    put(B / "same.txt", "hello");
    put(A / "sub" / "deep.bin", "0123456789");
    put(B / "sub" / "deep.bin", "0123456789");
    {
        auto r = compareFolders(A.string(), B.string());
        check(r.verdict() == Verdict::Identical, "compare: identical folders");
        check(r.filesCompared == 2 && r.filesIdentical == 2, "compare: counts");
        check(compareReport("A", "B", r).find("IDENTICAL") != std::string::npos, "compare: report says IDENTICAL");
    }
    put(A / "onlya.txt", "x");
    put(B / "onlyb.txt", "y");
    put(A / "size.txt", "short");
    put(B / "size.txt", "longer text");
    put(A / "sub" / "content.txt", "abcdef");
    put(B / "sub" / "content.txt", "abcXef");
    fs::create_directories(A / "mix");
    put(B / "mix", "file");
    {
        auto r = compareFolders(A.string(), B.string());
        check(r.verdict() == Verdict::Different, "compare: differences found");
        check(has(r, Kind::OnlyInA, "onlya.txt"), "compare: only in A");
        check(has(r, Kind::OnlyInB, "onlyb.txt"), "compare: only in B");
        check(has(r, Kind::SizeDiffers, "size.txt"), "compare: size differs");
        check(has(r, Kind::ContentDiffers, "sub/content.txt"), "compare: content differs (same size)");
        check(has(r, Kind::TypeDiffers, "mix"), "compare: folder vs file");
        bool at3 = false;
        for (const auto& i : r.items)
            if (i.kind == Kind::ContentDiffers && i.detail.find("byte 3") != std::string::npos) at3 = true;
        check(at3, "compare: first difference at byte 3");
        check(compareReport("A", "B", r).find("DIFFERENT") != std::string::npos, "compare: report says DIFFERENT");
    }
    {
        auto r = compareFolders(A.string(), (base / "missing").string());
        check(r.verdict() == Verdict::Inconclusive, "compare: unreadable folder is inconclusive, not identical");
    }

    // ---- rmnm ----
    fs::path W = base / "work";
    put(W / "p1" / "node_modules" / "x" / "i.js", "1");
    put(W / "p2" / "src" / "a.js", "2");
    put(W / "p3" / "node_modules" / "y.js", "3");
    put(W / "p2" / "src" / "node_modules" / "z.js", "4");  // too deep: must stay
    {
        auto found = findNodeModules(W.string());
        check(found.size() == 2, "rmnm: finds the 2 top-level node_modules");
        std::vector<std::string> failed;
        check(removeFolders(found, failed) == 2 && failed.empty(), "rmnm: removes them");
        check(!fs::exists(W / "p1" / "node_modules") && !fs::exists(W / "p3" / "node_modules"), "rmnm: gone");
        check(fs::exists(W / "p2" / "src" / "node_modules" / "z.js"), "rmnm: deeper folder untouched");
        check(fs::exists(W / "p1"), "rmnm: project folder stays");
        check(findNodeModules((base / "nothing").string()).empty(), "rmnm: missing root = nothing");
    }

    fs::remove_all(base, ec);
    if (failures) { std::cout << failures << " check(s) failed\n"; return 1; }
    std::cout << "tools_test: all checks passed\n";
    return 0;
}
