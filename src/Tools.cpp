#include "Tools.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace tools {

// ---- lorem -----------------------------------------------------------------

namespace {

const std::string kVowels = "iueoa";
const std::string kConsonants = "qwrtypsdfghjklzxcvbnm";

char pick(const std::string& s, std::mt19937& rng) {
    return s[std::uniform_int_distribution<size_t>(0, s.size() - 1)(rng)];
}

}  // namespace

std::string lorem(int words, const std::string& firstLetters, std::mt19937& rng) {
    std::string out;
    for (int i = 0; i < words; ++i) {
        std::string w;
        w += firstLetters.empty() ? pick(kConsonants, rng) : pick(firstLetters, rng);
        w += pick(kVowels, rng);
        int extra = 4 + std::uniform_int_distribution<int>(0, 2)(rng);  // 4-6 more letters
        bool vowel = false;
        for (int k = 0; k < extra; ++k, vowel = !vowel) w += vowel ? pick(kVowels, rng) : pick(kConsonants, rng);
        if (i) out += ' ';
        out += w;
    }
    return out;
}

// ---- pw --------------------------------------------------------------------

std::string charset(const std::string& name) {
    static const std::map<std::string, std::string> sets = {
        {"stable", "0123456789+-*/bcdefghijklnoprstuvxBCDEFGHIJKLNOPRSTUVX"},
        {"lower", "0123456789+-*/bcdefghijklnoprstuvx"},
        {"mixed", "bcdefghijklnoprstuvxBCDEFGHIJKLNOPRSTUVX"},
        {"numpad", "0123456789+-*/"},
        {"digits", "0123456789"},
        {"ascii", "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"},
    };
    auto it = sets.find(name.empty() ? "stable" : name);
    return it == sets.end() ? std::string() : it->second;
}

double entropyBits(size_t charsetSize, int length) {
    if (charsetSize <= 1 || length <= 0) return 0;
    return length * std::log2(static_cast<double>(charsetSize));
}

std::string password(const std::string& chars, int length) {
    if (chars.empty() || length <= 0) return "";
    std::random_device rd;  // OS source: BCrypt on Windows, /dev/urandom or getrandom elsewhere
    const uint32_t n = static_cast<uint32_t>(chars.size());
    const uint32_t limit = 0xFFFFFFFFu - (0xFFFFFFFFu % n);  // reject the uneven tail
    std::string out;
    while (static_cast<int>(out.size()) < length) {
        uint32_t v = rd();
        if (v >= limit) continue;
        out += chars[v % n];
    }
    return out;
}

// ---- compare ---------------------------------------------------------------

Verdict CompareResult::verdict() const {
    for (const auto& i : items)
        if (i.isDifference()) return Verdict::Different;
    return items.empty() ? Verdict::Identical : Verdict::Inconclusive;
}

std::string formatSize(uint64_t n) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double d = static_cast<double>(n);
    int i = 0;
    while (d >= 1024 && i < 4) { d /= 1024; ++i; }
    char buf[32];
    if (i == 0) std::snprintf(buf, sizeof buf, "%.0f %s", d, units[i]);
    else std::snprintf(buf, sizeof buf, "%.2f %s", d, units[i]);
    std::string s = buf;
    // "1.50 KB" -> "1.5 KB", "2.00 MB" -> "2 MB" (same look as the C# original)
    size_t dot = s.find('.');
    if (dot != std::string::npos) {
        size_t sp = s.find(' ');
        size_t end = sp;
        while (end > dot + 1 && s[end - 1] == '0') --end;
        if (end == dot + 1) --end;
        s.erase(end, sp - end);
    }
    return s;
}

namespace {

struct Entry {
    std::string name;  // as on disk
    fs::path full;
    bool isDir = false, isLink = false;
    uint64_t size = 0;
    fs::file_time_type written{};
};

// Windows paths longer than MAX_PATH need the \\?\ prefix; elsewhere the path is used as it is.
fs::path longPath(const std::string& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(fs::u8path(p), ec).lexically_normal();
#ifdef _WIN32
    std::wstring w = abs.wstring();
    if (w.rfind(L"\\\\?\\", 0) == 0) return abs;
    if (w.rfind(L"\\\\", 0) == 0) return fs::path(L"\\\\?\\UNC\\" + w.substr(2));
    return fs::path(L"\\\\?\\" + w);
#else
    return abs;
#endif
}

std::string lowerKey(const std::string& s) {
#ifdef _WIN32
    std::string k = s;
    for (auto& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return k;
#else
    return s;
#endif
}

std::string join(const std::string& rel, const std::string& name) { return rel.empty() ? name : rel + "/" + name; }

struct Pair {
    std::string rel;
    fs::path a, b;
    uint64_t size;
    fs::file_time_type wa, wb;
};

bool listDir(const fs::path& dir, const std::string& rel, const char* side, CompareResult& r,
             std::map<std::string, Entry>& out) {
    std::error_code ec;
    fs::directory_iterator it(dir, ec), end;
    if (ec) {
        r.items.push_back({Kind::Unreadable, rel.empty() ? "/" : rel, std::string(side) + ": " + ec.message()});
        return false;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        Entry e;
        e.name = it->path().filename().u8string();
        e.full = it->path();
        std::error_code se;
        auto st = fs::symlink_status(e.full, se);
        e.isLink = st.type() == fs::file_type::symlink;
#ifdef _WIN32
        e.isLink = e.isLink || st.type() == fs::file_type::junction;
#endif
        e.isDir = st.type() == fs::file_type::directory;
        if (!e.isDir && !e.isLink) {
            e.size = fs::file_size(e.full, se);
            if (!se) e.written = fs::last_write_time(e.full, se);
            if (se) {
                r.items.push_back({Kind::Unreadable, join(rel, e.name), std::string(side) + ": " + se.message()});
                continue;
            }
        }
        std::string key = lowerKey(e.name);
        auto dup = out.find(key);
        if (dup != out.end()) {
            r.items.push_back({Kind::CaseCollision, join(rel, e.name),
                               std::string("in ") + side + ": '" + dup->second.name + "' and '" + e.name + "' differ only by case"});
            continue;
        }
        out.emplace(key, std::move(e));
    }
    if (ec) {
        r.items.push_back({Kind::Unreadable, rel.empty() ? "/" : rel, std::string(side) + ": " + ec.message()});
        return false;
    }
    return true;
}

void walk(const fs::path& a, const fs::path& b, const std::string& rel, CompareResult& r, std::vector<Pair>& pairs) {
    ++r.foldersCompared;
    std::map<std::string, Entry> la, lb;
    bool okA = listDir(a, rel, "A", r, la);
    bool okB = listDir(b, rel, "B", r, lb);
    if (!okA || !okB) return;

    std::map<std::string, bool> names;  // sorted union of the keys
    for (const auto& kv : la) names[kv.first] = true;
    for (const auto& kv : lb) names[kv.first] = true;

    for (const auto& kv : names) {
        auto ia = la.find(kv.first);
        auto ib = lb.find(kv.first);
        const Entry* ea = ia == la.end() ? nullptr : &ia->second;
        const Entry* eb = ib == lb.end() ? nullptr : &ib->second;
        std::string path = join(rel, (ea ? ea : eb)->name);

        if (!ea || !eb) {
            const Entry* e = ea ? ea : eb;
            r.items.push_back({ea ? Kind::OnlyInA : Kind::OnlyInB, path,
                               e->isLink ? "link" : e->isDir ? "folder" : formatSize(e->size)});
            continue;
        }
        if (ea->isLink || eb->isLink) {
            r.items.push_back({Kind::LinkNotFollowed, path, "symlink/junction not followed; contents not compared"});
            continue;
        }
        if (ea->isDir != eb->isDir) {
            r.items.push_back({Kind::TypeDiffers, path, ea->isDir ? "folder in A, file in B" : "file in A, folder in B"});
            continue;
        }
        if (ea->isDir) { walk(ea->full, eb->full, path, r, pairs); continue; }
        if (ea->size != eb->size)
            r.items.push_back({Kind::SizeDiffers, path, formatSize(ea->size) + " vs " + formatSize(eb->size)});
        else
            pairs.push_back({path, ea->full, eb->full, ea->size, ea->written, eb->written});
    }
}

// Byte offset of the first difference, -1 when identical, -2 when a file cannot be read.
long long firstDifference(const fs::path& a, const fs::path& b) {
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return -2;
    std::vector<char> ba(512 * 1024), bb(512 * 1024);
    long long pos = 0;
    while (true) {
        fa.read(ba.data(), static_cast<std::streamsize>(ba.size()));
        fb.read(bb.data(), static_cast<std::streamsize>(bb.size()));
        auto na = fa.gcount(), nb = fb.gcount();
        auto n = std::min(na, nb);
        for (std::streamsize i = 0; i < n; ++i)
            if (ba[static_cast<size_t>(i)] != bb[static_cast<size_t>(i)]) return pos + i;
        if (na != nb) return pos + n;
        if (na == 0) return fa.bad() || fb.bad() ? -2 : -1;
        pos += n;
    }
}

// File names may hold control characters; never print them raw.
std::string clean(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += static_cast<char>(c);
    }
    return o;
}

}  // namespace

CompareResult compareFolders(const std::string& a, const std::string& b) {
    CompareResult r;
    std::vector<Pair> pairs;
    walk(longPath(a), longPath(b), "", r, pairs);
    for (const auto& p : pairs) {
        ++r.filesCompared;
        long long diff = firstDifference(p.a, p.b);
        std::error_code e1, e2;
        auto sa = fs::file_size(p.a, e1), sb = fs::file_size(p.b, e2);
        auto wa = fs::last_write_time(p.a, e1), wb = fs::last_write_time(p.b, e2);
        if (diff == -2 || e1 || e2) {
            r.items.push_back({Kind::Unreadable, p.rel, "cannot read file"});
        } else if (sa != p.size || sb != p.size || wa != p.wa || wb != p.wb) {
            // a file that changed while we read it proves nothing
            r.items.push_back({Kind::ChangedDuringScan, p.rel, "size or modified time changed while reading"});
        } else if (diff >= 0) {
            r.items.push_back({Kind::ContentDiffers, p.rel, "first difference at byte " + std::to_string(diff)});
        } else {
            ++r.filesIdentical;
        }
    }
    std::sort(r.items.begin(), r.items.end(), [](const Item& x, const Item& y) {
        return lowerKey(x.path) != lowerKey(y.path) ? lowerKey(x.path) < lowerKey(y.path) : x.kind < y.kind;
    });
    return r;
}

std::string compareReport(const std::string& a, const std::string& b, const CompareResult& r) {
    static const char* labels[] = {"Only in A", "Only in B", "Size differs", "Content differs", "Type differs",
                                   "Unreadable", "Changed during scan", "Case collision", "Link not followed"};
    std::ostringstream o;
    o << "A: " << clean(a) << "\nB: " << clean(b) << "\nVerdict: ";
    switch (r.verdict()) {
        case Verdict::Identical: o << "IDENTICAL"; break;
        case Verdict::Different: o << "DIFFERENT"; break;
        default: o << "INCONCLUSIVE (some items could not be verified)"; break;
    }
    o << "\nFiles compared: " << r.filesCompared << ", identical: " << r.filesIdentical
      << ", folders: " << r.foldersCompared << "\nNot compared: attributes, link targets.\n";
    if (!r.items.empty()) o << "\n";
    for (const auto& i : r.items)
        o << labels[static_cast<int>(i.kind)] << "\t" << clean(i.path) << "\t" << clean(i.detail) << "\n";
    return o.str();
}

// ---- rmnm ------------------------------------------------------------------

std::vector<std::string> findNodeModules(const std::string& root) {
    std::vector<std::string> found;
    std::error_code ec;
    fs::path base = fs::u8path(root.empty() ? "." : root);
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code se;
        auto st = fs::symlink_status(it->path(), se);
        if (se || st.type() != fs::file_type::directory) continue;
        fs::path nm = it->path() / "node_modules";
        auto nst = fs::symlink_status(nm, se);
        if (!se && nst.type() == fs::file_type::directory) found.push_back(nm.u8string());
    }
    std::sort(found.begin(), found.end());
    return found;
}

size_t removeFolders(const std::vector<std::string>& dirs, std::vector<std::string>& failed) {
    size_t removed = 0;
    for (const auto& d : dirs) {
        std::error_code ec;
        fs::remove_all(longPath(d), ec);
        if (ec || fs::exists(fs::u8path(d))) failed.push_back(d);
        else ++removed;
    }
    return removed;
}

}  // namespace tools
