#include <algorithm>
#include "LineEditor.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "Theme.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <conio.h>
#include <windows.h>
#else
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {
constexpr size_t kMaxHistory = 500;
}

LineEditor::LineEditor(std::string historyPath, std::vector<std::string> completionWords)
    : historyPath_(std::move(historyPath)), completionWords_(std::move(completionWords)) {
    loadHistory();
}

LineEditor::~LineEditor() { saveHistory(); }

void LineEditor::loadHistory() {
    if (historyPath_.empty()) return;
    std::ifstream file(historyPath_);
    if (!file) return;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty()) history_.push_back(line);
    }
}

void LineEditor::saveHistory() const {
    if (historyPath_.empty()) return;
    std::ofstream file(historyPath_, std::ios::trunc);
    if (!file) return;
    size_t start = history_.size() > kMaxHistory ? history_.size() - kMaxHistory : 0;
    for (size_t i = start; i < history_.size(); ++i) file << history_[i] << "\n";
}

void LineEditor::addHistory(const std::string& line) {
    if (line.empty() || line == "!!" || line == "sudo !!") return; // "!!" repeats the last line, it is not worth remembering
    if (line[0] == ' ') return; // a leading space keeps the line out of the history (passwords in commands)
    std::string stored = line;
    std::replace(stored.begin(), stored.end(), '\n', ' '); // the history file holds one line per entry
    history_.erase(std::remove(history_.begin(), history_.end(), stored), history_.end()); // newest copy only
    history_.push_back(stored);
}

namespace {
// Windows file names ignore case, so completion does too there.
char foldCase(char c) {
#if defined(_WIN32)
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#else
    return c;
#endif
}

bool hasPrefix(const std::string& word, const std::string& prefix) {
    if (word.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (foldCase(word[i]) != foldCase(prefix[i])) return false;
    }
    return true;
}

// Something you can type as a command: a script by extension, a Windows program,
// or (elsewhere) a file with the executable bit.
bool looksRunnable(const fs::directory_entry& entry) {
    std::string ext = entry.path().extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* known : {".ps1", ".sh", ".bash", ".py", ".bat", ".cmd", ".exe", ".com"}) {
        if (ext == known) return true;
    }
#if !defined(_WIN32)
    std::error_code ec;
    auto perms = entry.status(ec).permissions();
    return !ec && entry.is_regular_file(ec) && (perms & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) != fs::perms::none;
#else
    return false;
#endif
}
} // namespace

std::vector<std::string> LineEditor::completions(const std::string& buffer) const {
    size_t spacePos = buffer.find_last_of(' ');
    std::string prefix = spacePos == std::string::npos ? buffer : buffer.substr(spacePos + 1);
    std::string before = spacePos == std::string::npos ? "" : buffer.substr(0, spacePos);
    size_t lastNonSpace = before.find_last_not_of(' ');
    before = lastNonSpace == std::string::npos ? "" : before.substr(0, lastNonSpace + 1);
    // A command starts the line or follows && || | ;
    const bool firstWord = before.empty() || before.back() == '|' || before.back() == ';' || before.back() == '&';

    std::vector<std::string> candidates;
    size_t slash = prefix.find_last_of("/\\");

    const std::string base = baseDir_ ? baseDir_() : std::string();
    auto resolve = [&](const std::string& d) {
        fs::path p(d);
        if (base.empty() || p.is_absolute() || d.empty() || d[0] == '/' || d[0] == '\\') return p;
        return fs::path(base) / p;
    };

    // "exec <name>": the script names (without extension) of the script folders and the current folder.
    if (before == "exec" && slash == std::string::npos) {
        std::vector<std::string> dirs = scriptDirs_;
        if (!base.empty()) dirs.push_back(base);
        for (const auto& d : dirs) {
            std::error_code sec;
            for (const auto& entry : fs::directory_iterator(d, sec)) {
                if (!entry.is_regular_file(sec)) continue;
                std::string ext = entry.path().extension().string();
                for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                bool known = false;
                for (const char* k : {".ps1", ".sh", ".bash", ".zsh", ".py", ".js", ".mjs", ".cjs", ".rb", ".php", ".pl", ".alb", ".bat", ".cmd"})
                    if (ext == k) known = true;
                std::string stem = entry.path().stem().string();
                if (known && hasPrefix(stem, prefix)) candidates.push_back(stem);
            }
        }
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        return candidates;
    }

    // First word without a path: PolyShell's known commands.
    if (firstWord && slash == std::string::npos) {
        for (const auto& word : completionWords_) {
            if (hasPrefix(word, prefix)) candidates.push_back(word);
        }
    }

    // Files: after a space always; for the first word scripts in the current
    // folder (deploy -> deploy.ps1) and anything path-like (./dep, tools/gen).
    std::string dirPart = ".";
    std::string filePart = prefix;
    if (slash != std::string::npos) {
        dirPart = prefix.substr(0, slash);
        if (dirPart.empty()) dirPart = "/";
        filePart = prefix.substr(slash + 1);
    }
    std::error_code ec;
    fs::directory_iterator it(resolve(dirPart), ec);
    if (!ec) {
        for (const auto& entry : it) {
            std::string name = entry.path().filename().string();
            if (!hasPrefix(name, filePart)) continue;
            if (!name.empty() && name[0] == '.' && filePart.empty()) continue; // hidden only when asked for
            std::error_code dec;
            bool isDir = entry.is_directory(dec);
            if (firstWord && !isDir && !looksRunnable(entry)) continue;
            if (firstWord && slash == std::string::npos && isDir) continue; // bash does not offer folders as commands
            std::string full = slash == std::string::npos ? name : prefix.substr(0, slash + 1) + name;
            if (isDir) full += "/";
            candidates.push_back(full);
        }
    }

    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    return candidates;
}

std::string LineEditor::completeLastToken(const std::string& buffer) const {
    size_t spacePos = buffer.find_last_of(' ');
    std::string prefix = spacePos == std::string::npos ? buffer : buffer.substr(spacePos + 1);
    std::vector<std::string> candidates = completions(buffer);
    if (candidates.empty()) return "";

    std::string common = candidates[0];
    for (size_t i = 1; i < candidates.size(); ++i) {
        size_t j = 0;
        while (j < common.size() && j < candidates[i].size() && foldCase(common[j]) == foldCase(candidates[i][j])) ++j;
        common.resize(j);
    }

    if (common.size() <= prefix.size()) return "";
    return common.substr(prefix.size());
}

std::string LineEditor::historyGhost(const std::string& buffer) const {
    if (buffer.empty()) return "";
    for (size_t i = history_.size(); i-- > 0;) {
        const std::string& h = history_[i];
        if (h.size() > buffer.size() && h.compare(0, buffer.size(), buffer) == 0) return h.substr(buffer.size());
    }
    return "";
}

std::string LineEditor::suggestion(const std::string& buffer) const {
    if (buffer.empty()) return "";
    std::string h = historyGhost(buffer);
    if (!h.empty()) return h;
    if (buffer.back() == ' ') return ""; // no word started yet: do not list the whole folder
    return completeLastToken(buffer);
}

std::string LineEditor::clearBlock() const {
    std::string out;
    if (cursorRows_ > 0) out += "\x1b[" + std::to_string(cursorRows_) + "A";
    out += "\r\x1b[J";
    return out;
}

// Clears the previous drawing and draws prompt + coloured buffer + dim
// ghost/placeholder + right-aligned info, then parks the cursor right after the
// typed text. Relies on ANSI escapes, which main() enables on Windows.
// Once the line would reach the terminal width it wraps: then ghost and info are
// left out and the number of wrapped rows is remembered, so the next redraw
// clears the whole block instead of only the last row.
void LineEditor::render(const std::string& prompt, const std::string& buffer, size_t cursor) const {
    std::string out = clearBlock();
    out += prompt;
    bool selecting = selAnchor_ != static_cast<size_t>(-1) && selAnchor_ != cursor &&
                     selAnchor_ <= buffer.size() && cursor <= buffer.size();
    if (selecting) {
        size_t lo = std::min(selAnchor_, cursor), hi = std::max(selAnchor_, cursor);
        out += buffer.substr(0, lo) + "\x1b[7m" + buffer.substr(lo, hi - lo) + "\x1b[27m" + buffer.substr(hi);
    } else {
        out += highlighter_ ? highlighter_(buffer) : buffer;
    }

    size_t width = static_cast<size_t>(std::max(0, terminalWidth()));
    size_t typed = visibleWidth(prompt) + buffer.size();
    size_t pos = visibleWidth(prompt) + std::min(cursor, buffer.size());
    bool atEnd = cursor >= buffer.size();
    std::string ghost = selecting ? std::string() : buffer.empty() ? placeholder_ : atEnd ? suggestion(buffer) : std::string();
    bool fits = width == 0 || typed + ghost.size() + 1 < width;

    if (!fits) {
        // Long line: plain text only. The cursor already sits after the text
        // (terminals wrap lazily, so an exactly full row stays on that row).
        size_t endRow = typed > 0 ? (typed - 1) / width : 0;
        cursorRows_ = endRow;
        if (!atEnd) {
            // Cursor sits in the middle of a wrapped line: walk back up to its row and column.
            size_t curRow = pos / width;
            size_t col = pos % width + 1;
            if (endRow > curRow) out += "\x1b[" + std::to_string(endRow - curRow) + "A";
            out += "\x1b[" + std::to_string(col) + "G";
            cursorRows_ = curRow;
        }
        std::cout << out << std::flush;
        return;
    }
    cursorRows_ = 0;
    if (!ghost.empty()) out += paint(Role::Dim, ghost);

    size_t cursorCol = pos + 1; // 1-based column
    size_t usedCol = typed + 1 + ghost.size();

    if (rightInfo_ && width > 0) {
        std::string info = rightInfo_();
        if (!info.empty()) {
            size_t need = visibleWidth(info);
            size_t col = width > need + 1 ? width - need : 0;
            if (col > usedCol + 2) out += "\x1b[" + std::to_string(col) + "G" + paint(Role::Dim, info);
        }
    }
    // Cursor back to the end of what was typed (not the ghost).
    out += "\x1b[" + std::to_string(cursorCol) + "G";
    std::cout << out << std::flush;
}

namespace {

using namespace lineedit;

} // namespace

#if defined(_WIN32)

namespace {
// _getch() reads directly from the console (CONIN$) and ignores redirected
// or piped stdin entirely, which would otherwise hang forever waiting for
// real keyboard input. Detect that case up front and fall back to plain
// line reading instead.
bool stdinIsConsole() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    return GetFileType(in) == FILE_TYPE_CHAR;
}

struct RawModeGuard {
    bool ok = false;
    RawModeGuard() : ok(stdinIsConsole()) {}
};

KeyPress readKey() {
    int c = _getch();
    if (c == '\r' || c == '\n') return {Key::Enter};
    if (c == 3) return {Key::CtrlC};
    if (c == 4) return {Key::CtrlD};
    if (c == 11) return {Key::DelToEnd};
    if (c == 12) return {Key::ClearScreen};
    if (c == 21) return {Key::DelToStart};
    if (c == 23) return {Key::DelWord};
    if (c == 1) return {Key::Home};
    if (c == 5) return {Key::End};
    if (c == 18) return {Key::Search};
    if (c == 26) return {Key::Undo};   // Ctrl+Z
    if (c == 25) return {Key::Yank};   // Ctrl+Y
    if (c == 24) return {Key::CtrlX};
    if (c == 127) return {Key::DelWord};  // Ctrl+Backspace (plain Backspace is 8 here)
    if (c == 8) return {Key::Backspace};
    if (c == 9) return {Key::Tab};
    if (c == 0 || c == 224) { // arrow / function key prefix
        int code = _getch();
        bool shift = GetKeyState(VK_SHIFT) < 0; // _getch does not say whether Shift was held
        if (code == 72) return {Key::Up};
        if (code == 80) return {Key::Down};
        if (code == 77) return {shift ? Key::SelRight : Key::Right};
        if (code == 75) return {shift ? Key::SelLeft : Key::Left};
        if (code == 71) return {shift ? Key::SelHome : Key::Home};
        if (code == 79) return {shift ? Key::SelEnd : Key::End};
        if (c == 0 && code == 15) return {Key::BackTab}; // Shift+Tab
        if (c == 0 && code == 52) return {Key::LastArg}; // Alt+.
        if (c == 0 && code == 21) return {Key::YankPop}; // Alt+Y
        if (c == 0 && code == 44) return {Key::Redo};    // Alt+Z
        if (code == 83) return {Key::Delete};
        if (code == 115) return {Key::WordLeft};  // Ctrl+Left
        if (code == 116) return {Key::WordRight}; // Ctrl+Right
        if (code == 147) return {Key::DelWordRight}; // Ctrl+Delete
        return {Key::Other};
    }
    if (c >= 32 && c < 127) return {Key::Char, c};
    return {Key::Other};
}

// Is more input already waiting? (A paste arrives all at once, typing does not.)
bool platformPending(int waitMs) {
    if (_kbhit()) return true;
    if (waitMs <= 0) return false;
    Sleep(static_cast<DWORD>(waitMs));
    return _kbhit() != 0;
}

void copyToClipboard(const std::string& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    int n = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
    HGLOBAL h = n > 0 ? GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(n) * sizeof(wchar_t)) : nullptr;
    if (h) {
        auto* dst = static_cast<wchar_t*>(GlobalLock(h));
        MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, dst, n);
        GlobalUnlock(h);
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
    }
    CloseClipboard();
}
} // namespace

#else // POSIX

namespace {

struct RawModeGuard {
    termios original{};
    bool ok = false;

    RawModeGuard() {
        if (tcgetattr(STDIN_FILENO, &original) != 0) return;
        termios raw = original;
        raw.c_lflag &= ~(ICANON | ECHO);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        ok = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
    }
    ~RawModeGuard() {
        if (ok) tcsetattr(STDIN_FILENO, TCSANOW, &original);
    }
};

int readByte() {
    char c;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    return n <= 0 ? -1 : static_cast<unsigned char>(c);
}

bool platformPending(int waitMs) {
    pollfd pfd{STDIN_FILENO, POLLIN, 0};
    return poll(&pfd, 1, waitMs) > 0;
}

void copyToClipboard(const std::string& text) {
    FILE* f = popen("(pbcopy || xclip -selection clipboard || wl-copy) 2>/dev/null", "w");
    if (!f) return;
    fwrite(text.data(), 1, text.size(), f);
    pclose(f);
}

KeyPress readKey() {
    int c = readByte();
    if (c < 0) return {Key::Eof};
    if (c == '\r' || c == '\n') return {Key::Enter};
    if (c == 3) return {Key::CtrlC};
    if (c == 4) return {Key::CtrlD};
    if (c == 11) return {Key::DelToEnd};
    if (c == 12) return {Key::ClearScreen};
    if (c == 21) return {Key::DelToStart};
    if (c == 23) return {Key::DelWord};
    if (c == 1) return {Key::Home};
    if (c == 5) return {Key::End};
    if (c == 18) return {Key::Search};
    if (c == 26) return {Key::Undo};
    if (c == 25) return {Key::Yank};
    if (c == 24) return {Key::CtrlX};
    if (c == 127 || c == 8) return {Key::Backspace};
    if (c == '\t') return {Key::Tab};
    if (c == 0x1b) { // ESC [ A/B/C/D/H/F, ESC [ n ~, ESC O H/F
        int b1 = readByte();
        int b2 = (b1 == '[' || b1 == 'O') ? readByte() : -1;
        if (b2 == 'A') return {Key::Up};
        if (b2 == 'B') return {Key::Down};
        if (b2 == 'C') return {Key::Right};
        if (b2 == 'D') return {Key::Left};
        if (b2 == 'H') return {Key::Home};
        if (b2 == 'F') return {Key::End};
        if (b1 == '[' && b2 == 'Z') return {Key::BackTab};
        if (b1 == '.') return {Key::LastArg};
        if (b1 == 'y') return {Key::YankPop};
        if (b1 == 'z') return {Key::Redo};
        if (b1 == 'b') return {Key::WordLeft};  // Alt+b
        if (b1 == 'f') return {Key::WordRight}; // Alt+f
        if (b1 == 127 || b1 == 8) return {Key::DelWord};  // Alt+Backspace
        if (b1 == 'd') return {Key::DelWordRight};        // Alt+d
        if (b1 == '[' && b2 >= '1' && b2 <= '8') {
            int b3 = readByte();
            if (b3 == ';') { // ESC [ 1 ; 5 C  = Ctrl+Right
                int mod = readByte();
                int b5 = readByte();
                if (mod == '2') {
                    if (b5 == 'D') return {Key::SelLeft};
                    if (b5 == 'C') return {Key::SelRight};
                    if (b5 == 'H') return {Key::SelHome};
                    if (b5 == 'F') return {Key::SelEnd};
                }
                if (b5 == 'D') return {Key::WordLeft};
                if (b5 == 'C') return {Key::WordRight};
                if (b5 == '~' && b2 == '3') return {Key::DelWordRight};  // Ctrl+Delete
            } else if (b3 == '~') {
                if (b2 == '1' || b2 == '7') return {Key::Home};
                if (b2 == '4' || b2 == '8') return {Key::End};
                if (b2 == '3') return {Key::Delete};
            }
        }
        return {Key::Other};
    }
    if (c >= 32 && c < 127) return {Key::Char, c};
    return {Key::Other};
}

} // namespace

#endif

size_t historySearch(const std::vector<std::string>& history, const std::string& query, size_t before) {
    if (query.empty()) return history.size();
    for (size_t i = std::min(before, history.size()); i > 0; --i)
        if (history[i - 1].find(query) != std::string::npos) return i - 1;
    return history.size();
}


namespace {

constexpr size_t kNone = static_cast<size_t>(-1);

// True while a quote opened in `line` has not been closed. An apostrophe inside a word
// ("Tom's folder") is no quote, and a backslash before a quote is no escape (Windows paths).
bool openQuote(const std::string& line) {
    char q = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (q) {
            if (c == q) q = 0;
        } else if (c == '"') {
            q = c;
        } else if (c == '\'') {
            bool inWord = i > 0 && std::isalpha(static_cast<unsigned char>(line[i - 1])) &&
                          i + 1 < line.size() && std::isalpha(static_cast<unsigned char>(line[i + 1]));
            if (!inWord) q = c;
        }
    }
    return q != 0;
}

std::string rtrim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    return s;
}

// A trailing " \" or " `" (also a bare one) continues the line; "C:\Dev\" does not.
bool endsWithContinuation(const std::string& line) {
    std::string t = rtrim(line);
    if (t.empty()) return false;
    char last = t.back();
    if (last != '\\' && last != '`') return false;
    return t.size() == 1 || t[t.size() - 2] == ' ' || t[t.size() - 2] == '\t';
}

// Lines of a paste / of the external editor -> commands (continued lines are joined, blanks dropped).
std::vector<std::string> mergeCommands(const std::vector<std::string>& lines) {
    std::vector<std::string> cmds;
    std::string acc;
    bool open = false;
    for (const std::string& l : lines) {
        acc = open ? LineEditor::joinContinued(acc, l) : l;
        if (LineEditor::needsMore(acc)) { open = true; continue; }
        open = false;
        if (!rtrim(acc).empty()) cmds.push_back(acc);
        acc.clear();
    }
    if (open && !rtrim(acc).empty()) cmds.push_back(acc);
    return cmds;
}

std::string joinWith(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) out += (i ? sep : "") + v[i];
    return out;
}

std::optional<std::string> defaultExternalEditor(const std::string& text) {
    std::error_code ec;
    fs::path path = fs::temp_directory_path(ec) / "polyshell-edit.txt";
    {
        std::ofstream f(path, std::ios::trunc);
        if (!f) return std::nullopt;
        f << text << "\n";
    }
    const char* ed = std::getenv("VISUAL");
    if (!ed || !*ed) ed = std::getenv("EDITOR");
    std::string cmd;
#if defined(_WIN32)
    cmd = (ed && *ed) ? std::string(ed) + " \"" + path.string() + "\""
                      : "start /wait notepad \"" + path.string() + "\"";
    cmd = "\"" + cmd + "\"";
#else
    cmd = std::string(ed && *ed ? ed : "nano") + " '" + path.string() + "'";
#endif
    int rc = std::system(cmd.c_str());
    std::ifstream in(path);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    fs::remove(path, ec);
    if (rc != 0 && content.empty()) return std::nullopt;
    return rtrim(content);
}

struct Snap {
    std::string text;
    size_t cursor;
};

} // namespace

bool LineEditor::needsMore(const std::string& line) {
    std::string t = rtrim(line);
    if (t.empty()) return false;
    if (openQuote(t)) return true;
    if (endsWithContinuation(t)) return true;
    if (t.back() == '|') return true;
    return t.size() >= 2 && t.compare(t.size() - 2, 2, "&&") == 0;
}

std::string LineEditor::joinContinued(const std::string& head, const std::string& next) {
    if (openQuote(head)) return head + "\n" + next;
    std::string t = rtrim(head);
    if (endsWithContinuation(t)) t.pop_back();
    return rtrim(t) + " " + next;
}

KeyPress LineEditor::nextKey() const { return keySource_ ? keySource_() : readKey(); }

bool LineEditor::inputPending(int waitMs) const {
    if (pendingProbe_) return pendingProbe_();
    if (keySource_) return false;
    return platformPending(waitMs);
}

std::optional<std::string> LineEditor::readLine(const std::string& prompt, const std::string& initial) {
    return readImpl(prompt, initial, false);
}

std::optional<std::string> LineEditor::readCommand(const std::string& prompt, const std::string& initial) {
    return readImpl(prompt, initial, true);
}

std::optional<std::string> LineEditor::readImpl(const std::string& prompt, const std::string& initial, bool takePending) {
    if (takePending && !pending_.empty()) {
        std::string line = pending_.front();
        pending_.pop_front();
        std::cout << prompt << (highlighter_ ? highlighter_(line) : line) << "\n" << std::flush;
        addHistory(line);
        return line;
    }
    interactive_ = continuing_ = cancelled_ = false;
    std::optional<std::string> first = readOne(prompt, initial);
    if (!first) return std::nullopt;
    std::string acc = *first;
    if (interactive_) {
        // An unfinished line (trailing "\", "|", "&&" or an open quote) asks for the rest instead of running.
        continuing_ = true;
        while (needsMore(acc)) {
            std::optional<std::string> more = readOne(paint(Role::Dim, "> "), "");
            if (!more || cancelled_) { continuing_ = false; return cancelled_ ? std::optional<std::string>("") : std::nullopt; }
            acc = joinContinued(acc, *more);
        }
        continuing_ = false;
    }
    addHistory(acc);
    return acc;
}

std::optional<std::string> LineEditor::readOne(const std::string& prompt, const std::string& initial) {
    RawModeGuard rawMode;
    if (!rawMode.ok && !keySource_) {
        // Not an interactive terminal (e.g. piped input in tests); fall back
        // to plain line reading.
        std::cout << prompt << std::flush;
        std::string line;
        if (!std::getline(std::cin, line)) return std::nullopt;
        return line;
    }
    interactive_ = true;

    std::string buffer = initial;
    size_t cursor = buffer.size();
    size_t historyIndex = history_.size();
    cursorRows_ = 0;
    selAnchor_ = kNone;
    render(prompt, buffer, cursor);

    std::string searchPrefix; // Up/Down only visit history lines that start with what was typed
    bool searching = false;
    // Repeated Tab walks through the choices: head + options[index] is what the line holds right now.
    std::vector<std::string> tabOptions;
    std::string tabHead, tabExpected;
    size_t tabIndex = 0;
    // Undo / redo, Ctrl+Y / Alt+Y (yank) and Alt+. (last argument) remember what the key before did.
    std::vector<Snap> undo, redo;
    bool wasType = false, yankActive = false, argActive = false;
    size_t yankStart = 0, yankLen = 0, yankIdx = 0, argStart = 0, argLen = 0, argIdx = 0;

    auto isWordChar = [](char ch) { return ch != ' '; };
    auto wordStart = [&](size_t from) { // start of the word left of `from`
        while (from > 0 && !isWordChar(buffer[from - 1])) --from;
        while (from > 0 && isWordChar(buffer[from - 1])) --from;
        return from;
    };
    auto wordEnd = [&](size_t from) { // end of the word right of `from`
        while (from < buffer.size() && !isWordChar(buffer[from])) ++from;
        while (from < buffer.size() && isWordChar(buffer[from])) ++from;
        return from;
    };
    auto killText = [&](const std::string& t) {
        if (t.empty()) return;
        kill_.push_back(t);
        if (kill_.size() > 30) kill_.erase(kill_.begin());
    };
    auto pushUndo = [&](const Snap& s) {
        undo.push_back(s);
        if (undo.size() > 200) undo.erase(undo.begin());
        redo.clear();
    };
    auto menuActive = [&]() { return !tabOptions.empty() && buffer == tabExpected && cursor == buffer.size(); };
    auto cycleMenu = [&](bool forward) {
        tabIndex = (tabIndex + (forward ? 1 : tabOptions.size() - 1)) % tabOptions.size();
        buffer = tabHead + tabOptions[tabIndex];
        tabExpected = buffer;
        cursor = buffer.size();
        render(prompt, buffer, cursor);
    };
    auto closerOf = [](char c) -> char {
        switch (c) {
        case '(': return ')';
        case '[': return ']';
        case '{': return '}';
        case '"': return '"';
        case '\'': return '\'';
        default: return 0;
        }
    };

    for (;;) {
        KeyPress kp = nextKey();
        bool typedPrev = wasType, yankPrev = yankActive, argPrev = argActive;
        wasType = yankActive = argActive = false;
        Snap before{buffer, cursor};
        bool noUndo = false;
        if (kp.key != Key::Up && kp.key != Key::Down) {
            if (searching) historyIndex = history_.size(); // editing a recalled line ends the browse
            searching = false;
        }

        // Selection with Shift+arrows: Ctrl+C copies, typing or Delete replaces/removes it.
        if (kp.key == Key::SelLeft || kp.key == Key::SelRight || kp.key == Key::SelHome || kp.key == Key::SelEnd) {
            if (selAnchor_ == kNone) selAnchor_ = cursor;
            if (kp.key == Key::SelLeft && cursor > 0) --cursor;
            if (kp.key == Key::SelRight && cursor < buffer.size()) ++cursor;
            if (kp.key == Key::SelHome) cursor = 0;
            if (kp.key == Key::SelEnd) cursor = buffer.size();
            render(prompt, buffer, cursor);
            continue;
        }
        if (selAnchor_ != kNone && selAnchor_ != cursor) {
            size_t lo = std::min(selAnchor_, cursor), hi = std::max(selAnchor_, cursor);
            if (kp.key == Key::CtrlC) {
                if (clipboard_) clipboard_(buffer.substr(lo, hi - lo)); else copyToClipboard(buffer.substr(lo, hi - lo));
                selAnchor_ = kNone;
                render(prompt, buffer, cursor);
                continue;
            }
            if (kp.key == Key::Left || kp.key == Key::Right) {
                cursor = kp.key == Key::Left ? lo : hi;
                selAnchor_ = kNone;
                render(prompt, buffer, cursor);
                continue;
            }
            if (kp.key == Key::Backspace || kp.key == Key::Delete || kp.key == Key::Char) {
                buffer.erase(lo, hi - lo);
                cursor = lo;
                selAnchor_ = kNone;
                if (kp.key != Key::Char) {
                    pushUndo(before);
                    render(prompt, buffer, cursor);
                    continue;
                }
                typedPrev = false; // typing over a selection starts a new undo step
            }
        }
        selAnchor_ = kNone;

        switch (kp.key) {
        case Key::SelLeft: case Key::SelRight: case Key::SelHome: case Key::SelEnd:
            break; // handled above
        case Key::WordLeft:
            cursor = wordStart(cursor);
            render(prompt, buffer, cursor);
            break;
        case Key::WordRight:
            cursor = wordEnd(cursor);
            render(prompt, buffer, cursor);
            break;
        case Key::DelWord: {
            size_t s = wordStart(cursor);
            killText(buffer.substr(s, cursor - s));
            buffer.erase(s, cursor - s);
            cursor = s;
            render(prompt, buffer, cursor);
            break;
        }
        case Key::DelWordRight: {
            size_t e = wordEnd(cursor);
            killText(buffer.substr(cursor, e - cursor));
            buffer.erase(cursor, e - cursor);
            render(prompt, buffer, cursor);
            break;
        }
        case Key::Undo:
            noUndo = true;
            if (!undo.empty()) {
                redo.push_back({buffer, cursor});
                buffer = undo.back().text;
                cursor = std::min(undo.back().cursor, buffer.size());
                undo.pop_back();
            }
            render(prompt, buffer, cursor);
            break;
        case Key::Redo:
            noUndo = true;
            if (!redo.empty()) {
                undo.push_back({buffer, cursor});
                buffer = redo.back().text;
                cursor = std::min(redo.back().cursor, buffer.size());
                redo.pop_back();
            }
            render(prompt, buffer, cursor);
            break;
        case Key::Yank:
            if (!kill_.empty()) {
                yankIdx = kill_.size() - 1;
                yankStart = cursor;
                yankLen = kill_[yankIdx].size();
                buffer.insert(cursor, kill_[yankIdx]);
                cursor += yankLen;
                yankActive = true;
            }
            render(prompt, buffer, cursor);
            break;
        case Key::YankPop:
            if (yankPrev && kill_.size() > 1) {
                buffer.erase(yankStart, yankLen);
                yankIdx = (yankIdx + kill_.size() - 1) % kill_.size();
                buffer.insert(yankStart, kill_[yankIdx]);
                yankLen = kill_[yankIdx].size();
                cursor = yankStart + yankLen;
                yankActive = true;
            }
            render(prompt, buffer, cursor);
            break;
        case Key::LastArg: {
            // Alt+. puts the last word of the previous line here; pressing it again goes further back.
            size_t idx = argPrev ? argIdx : history_.size();
            if (!argPrev) { argStart = cursor; argLen = 0; }
            std::string word;
            while (idx > 0) {
                --idx;
                const std::string& h = history_[idx];
                size_t e = h.find_last_not_of(' ');
                if (e == std::string::npos) continue;
                size_t sp = h.find_last_of(' ', e);
                size_t s = sp == std::string::npos ? 0 : sp + 1;
                word = h.substr(s, e - s + 1);
                break;
            }
            if (!word.empty()) {
                buffer.replace(argStart, argLen, word);
                argLen = word.size();
                cursor = argStart + argLen;
                argIdx = idx;
                argActive = true;
            }
            render(prompt, buffer, cursor);
            break;
        }
        case Key::CtrlX: {
            // Ctrl+X Ctrl+E: edit the line in $EDITOR (Notepad if none is set).
            KeyPress k2 = nextKey();
            if (k2.key == Key::End) {
                std::cout << clearBlock() << std::flush;
                cursorRows_ = 0;
                std::optional<std::string> edited = externalEditor_ ? externalEditor_(buffer) : defaultExternalEditor(buffer);
                if (edited) {
                    std::vector<std::string> lines;
                    std::string cur;
                    for (char ch : *edited) {
                        if (ch == '\n') { lines.push_back(cur); cur.clear(); }
                        else if (ch != '\r') cur += ch;
                    }
                    lines.push_back(cur);
                    buffer = joinWith(mergeCommands(lines), " ; ");
                    cursor = buffer.size();
                }
            }
            render(prompt, buffer, cursor);
            break;
        }
        case Key::Search: {
            // Ctrl+R: type to find the newest history line containing the text, Ctrl+R again for older ones.
            std::string query, found;
            size_t from = history_.size();
            bool leave = false, accept = false;
            auto matchCount = [&]() {
                size_t n = 0;
                if (!query.empty())
                    for (const auto& h : history_) if (h.find(query) != std::string::npos) ++n;
                return n;
            };
            while (!leave) {
                render(paint(Role::Dim, "search (" + std::to_string(matchCount()) + " found): ") + query + paint(Role::Dim, " > "),
                       found, found.size());
                KeyPress sk = nextKey();
                switch (sk.key) {
                case Key::Char:
                    query += static_cast<char>(sk.ch);
                    from = history_.size();
                    { size_t i = historySearch(history_, query, from); if (i < history_.size()) { found = history_[i]; from = i; } else found.clear(); }
                    break;
                case Key::Backspace:
                    if (!query.empty()) query.pop_back();
                    from = history_.size();
                    { size_t i = historySearch(history_, query, from); if (i < history_.size()) { found = history_[i]; from = i; } else found.clear(); }
                    break;
                case Key::Search: {
                    size_t i = historySearch(history_, query, from);
                    if (i < history_.size()) { found = history_[i]; from = i; }
                    break;
                }
                case Key::CtrlC:
                case Key::Other:
                    leave = true;  // Esc / Ctrl+C: back to what was typed before
                    break;
                case Key::Eof:
                    return std::nullopt;
                default:
                    leave = accept = true;  // any other key takes the found line over for editing
                    break;
                }
            }
            if (accept && !found.empty()) buffer = found;
            cursor = buffer.size();
            historyIndex = history_.size();
            render(prompt, buffer, cursor);
            break;
        }
        case Key::DelToStart:
            killText(buffer.substr(0, cursor));
            buffer.erase(0, cursor);
            cursor = 0;
            render(prompt, buffer, cursor);
            break;
        case Key::DelToEnd:
            killText(buffer.substr(cursor));
            buffer.erase(cursor);
            render(prompt, buffer, cursor);
            break;
        case Key::ClearScreen:
            std::cout << "\x1b[2J\x1b[H" << std::flush;
            cursorRows_ = 0;
            render(prompt, buffer, cursor);
            break;
        case Key::Eof:
            return std::nullopt;
        case Key::Enter: {
            // More input already waiting means this Enter belongs to a paste: show what was pasted first.
            if (inputPending(25)) {
                std::vector<std::string> lines{buffer};
                std::string cur;
                while (inputPending(25)) {
                    KeyPress pk = nextKey();
                    if (pk.key == Key::Char) cur += static_cast<char>(pk.ch);
                    else if (pk.key == Key::Tab) cur += ' ';
                    else if (pk.key == Key::Enter) { lines.push_back(cur); cur.clear(); }
                    else if (pk.key == Key::Eof) break;
                }
                if (!cur.empty()) lines.push_back(cur);
                std::vector<std::string> cmds = mergeCommands(lines);
                if (cmds.size() > 1) {
                    std::cout << clearBlock() << prompt << (highlighter_ ? highlighter_(buffer) : buffer) << "\n";
                    size_t width = static_cast<size_t>(std::max(0, terminalWidth()));
                    std::cout << paint(Role::Accent, "  pasted " + std::to_string(cmds.size()) + " commands:") << "\n";
                    for (size_t i = 0; i < cmds.size(); ++i) {
                        std::string shown = cmds[i];
                        std::replace(shown.begin(), shown.end(), '\n', ' ');
                        size_t room = width > 12 ? width - 8 : 70;
                        if (shown.size() > room) shown = shown.substr(0, room - 3) + "...";
                        std::cout << paint(Role::Dim, "    " + std::to_string(i + 1) + "  ") << shown << "\n";
                    }
                    std::cout << paint(Role::Dim, "  Enter = run all   e = edit as one line   Esc = cancel") << std::flush;
                    KeyPress ans = nextKey();
                    std::cout << "\n";
                    cursorRows_ = 0;
                    if (ans.key == Key::Enter) {
                        for (size_t i = 1; i < cmds.size(); ++i) pending_.push_back(cmds[i]);
                        return cmds[0]; // the rest runs through readCommand, one line after the other
                    }
                    if (ans.key == Key::Char && (ans.ch == 'e' || ans.ch == 'E')) {
                        buffer = joinWith(cmds, " ; ");
                        cursor = buffer.size();
                    } else {
                        buffer.clear();
                        cursor = 0;
                    }
                    render(prompt, buffer, cursor);
                    break;
                }
                if (cmds.size() == 1) buffer = cmds[0];
            }
            // Redraw without ghost/info so the finished line stays clean.
            std::cout << clearBlock() << prompt << (highlighter_ ? highlighter_(buffer) : buffer) << "\n" << std::flush;
            return buffer;
        }
        case Key::CtrlC:
            buffer.clear();
            cursor = 0;
            historyIndex = history_.size();
            std::cout << "^C\n" << std::flush;
            cursorRows_ = 0;
            if (continuing_) { cancelled_ = true; return std::string(); }
            render(prompt, buffer, cursor);
            break;
        case Key::CtrlD:
            if (buffer.empty()) {
                std::cout << "\n";
                return std::nullopt;
            }
            break;
        case Key::Backspace:
            if (cursor > 0) {
                char open = buffer[cursor - 1];
                if (autoPair_ && cursor < buffer.size() && closerOf(open) && buffer[cursor] == closerOf(open)) {
                    buffer.erase(cursor - 1, 2); // an empty pair "()" goes away as one
                } else {
                    buffer.erase(cursor - 1, 1);
                }
                --cursor;
                render(prompt, buffer, cursor);
            }
            break;
        case Key::Delete:
            if (cursor < buffer.size()) {
                buffer.erase(cursor, 1);
                render(prompt, buffer, cursor);
            }
            break;
        case Key::BackTab:
            if (menuActive()) cycleMenu(false);
            break;
        case Key::Tab: {
            if (cursor != buffer.size()) break;
            if (menuActive()) { cycleMenu(true); break; }
            tabOptions.clear();
            std::string suffix = completeLastToken(buffer);
            if (!suffix.empty()) {
                buffer += suffix;
                cursor = buffer.size();
                render(prompt, buffer, cursor);
            } else {
                std::vector<std::string> options = completions(buffer);
                if (options.size() > 1) {
                    size_t sp = buffer.find_last_of(' ');
                    tabHead = sp == std::string::npos ? "" : buffer.substr(0, sp + 1);
                    tabOptions = options;
                    tabIndex = options.size() - 1;  // the next Tab picks the first one
                    tabExpected = buffer;
                    // Leave the line as it is, show the choices below it, draw the prompt again.
                    std::cout << clearBlock() << prompt << (highlighter_ ? highlighter_(buffer) : buffer) << "\n";
                    size_t width = static_cast<size_t>(std::max(0, terminalWidth()));
                    size_t col = 0;
                    for (const auto& o : options) {
                        size_t w = o.size() + 2;
                        if (width > 0 && col + w > width) { std::cout << "\n"; col = 0; }
                        std::cout << paint(Role::Dim, o) << "  ";
                        col += w;
                    }
                    std::cout << paint(Role::Dim, "\n(Tab / Down = next, Shift+Tab / Up = back)") << "\n";
                    cursorRows_ = 0;
                    render(prompt, buffer, cursor);
                }
            }
            break;
        }
        case Key::Up:
            if (menuActive()) { cycleMenu(false); break; }
            if (!searching) { searchPrefix = buffer; searching = true; }
            for (size_t i = historyIndex; i > 0; --i) {
                if (history_[i - 1].compare(0, searchPrefix.size(), searchPrefix) == 0) {
                    historyIndex = i - 1;
                    buffer = history_[historyIndex];
                    cursor = buffer.size();
                    render(prompt, buffer, cursor);
                    break;
                }
            }
            break;
        case Key::Down: {
            if (menuActive()) { cycleMenu(true); break; }
            if (historyIndex >= history_.size()) break;
            size_t j = historyIndex + 1;
            while (j < history_.size() && history_[j].compare(0, searchPrefix.size(), searchPrefix) != 0) ++j;
            historyIndex = j;
            buffer = j < history_.size() ? history_[j] : (searching ? searchPrefix : std::string());
            cursor = buffer.size();
            render(prompt, buffer, cursor);
            break;
        }
        case Key::Left:
            if (cursor > 0) {
                --cursor;
                render(prompt, buffer, cursor);
            }
            break;
        case Key::Right:
        case Key::End: {
            if (cursor < buffer.size()) {
                cursor = kp.key == Key::End ? buffer.size() : cursor + 1;
                render(prompt, buffer, cursor);
                break;
            }
            std::string ghost = suggestion(buffer); // at the end: accept the grey suggestion
            if (!ghost.empty()) {
                buffer += ghost;
                cursor = buffer.size();
                render(prompt, buffer, cursor);
            }
            break;
        }
        case Key::Home:
            if (cursor != 0) {
                cursor = 0;
                render(prompt, buffer, cursor);
            }
            break;
        case Key::Char: {
            char ch = static_cast<char>(kp.ch);
            // Brackets and quotes close themselves, but never while a paste streams in.
            if (autoPair_ && !inputPending(0)) {
                char next = cursor < buffer.size() ? buffer[cursor] : 0;
                char prev = cursor > 0 ? buffer[cursor - 1] : 0;
                bool isCloser = ch == ')' || ch == ']' || ch == '}' || ch == '"' || ch == '\'';
                if (isCloser && next == ch) { // typing the closer again steps over it
                    ++cursor;
                    render(prompt, buffer, cursor);
                    break;
                }
                char close = closerOf(ch);
                bool quote = ch == '"' || ch == '\'';
                bool roomFor = next == 0 || next == ' ' || next == ')' || next == ']' || next == '}';
                if (close && roomFor && !(quote && std::isalnum(static_cast<unsigned char>(prev)))) {
                    buffer.insert(cursor, std::string{ch, close});
                    ++cursor;
                    render(prompt, buffer, cursor);
                    break;
                }
            }
            buffer.insert(cursor, 1, ch);
            ++cursor;
            render(prompt, buffer, cursor);
            break;
        }
        case Key::Other:
            break;
        }

        // One undo step per edit; a run of typed letters counts as one step.
        if (!noUndo && buffer != before.text) {
            bool merge = (kp.key == Key::Char && typedPrev) || (kp.key == Key::YankPop && yankPrev) ||
                         (kp.key == Key::LastArg && argPrev);
            if (!merge) pushUndo(before);
            else redo.clear();
            if (kp.key == Key::Char) wasType = true;
        }
    }
}

