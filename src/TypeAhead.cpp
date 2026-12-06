#include "TypeAhead.h"

#include <chrono>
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

struct TypeAhead::SavedTerm {
#if !defined(_WIN32)
    termios original{};
#endif
};

namespace {
bool stdinIsTerminal() {
#if defined(_WIN32)
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}
} // namespace

TypeAhead::~TypeAhead() { stop(); }

void TypeAhead::start() {
    if (active_ || !stdinIsTerminal() || !stdoutIsTerminal()) return;
#if !defined(_WIN32)
    saved_ = new SavedTerm();
    if (tcgetattr(STDIN_FILENO, &saved_->original) == 0) {
        termios raw = saved_->original;
        raw.c_lflag &= ~(ICANON | ECHO); // ISIG stays on: Ctrl+C still ends the command
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        rawSet_ = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
    }
    if (!rawSet_) {
        delete saved_;
        saved_ = nullptr;
        return;
    }
#endif
    stop_ = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        active_ = true;
        atLineStart_ = true;
    }
    thread_ = std::thread([this] { loop(); });
}

void TypeAhead::stop() {
    if (!active_) return;
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard<std::mutex> lock(mu_);
        erase();
        frame_.clear();
        active_ = false;
    }
#if !defined(_WIN32)
    if (rawSet_ && saved_) tcsetattr(STDIN_FILENO, TCSANOW, &saved_->original);
    rawSet_ = false;
    delete saved_;
    saved_ = nullptr;
#endif
}

std::optional<std::string> TypeAhead::pop() {
    std::lock_guard<std::mutex> lock(mu_);
    if (queue_.empty()) return std::nullopt;
    std::string next = std::move(queue_.front());
    queue_.pop_front();
    return next;
}

size_t TypeAhead::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    size_t n = queue_.size();
    queue_.clear();
    buffer_.clear();
    return n;
}

size_t TypeAhead::queued() const {
    std::lock_guard<std::mutex> lock(mu_);
    return queue_.size();
}

std::string TypeAhead::takeBuffer() {
    std::lock_guard<std::mutex> lock(mu_);
    std::string b;
    b.swap(buffer_);
    return b;
}

void TypeAhead::write(const std::string& text) {
    std::lock_guard<std::mutex> lock(mu_);
    printLocked(text);
}

void TypeAhead::drawSpinner(const std::string& frame) {
    std::lock_guard<std::mutex> lock(mu_);
    frame_ = frame;
    draw();
}

void TypeAhead::eraseSpinner() {
    std::lock_guard<std::mutex> lock(mu_);
    frame_.clear();
    erase();
}

void TypeAhead::loop() {
    while (!stop_) {
#if defined(_WIN32)
        if (_kbhit()) {
            int c = _getch();
            if (c == 0 || c == 224) _getch(); // arrow / function key: second code is ignored
            else handleChar(c);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
#else
        pollfd pfd{STDIN_FILENO, POLLIN, 0};
        if (poll(&pfd, 1, 20) > 0 && (pfd.revents & POLLIN)) {
            unsigned char ch = 0;
            ssize_t n = read(STDIN_FILENO, &ch, 1);
            if (n == 1) {
                if (ch == 0x1b) { // arrow keys etc.: drop the whole escape sequence
                    unsigned char skip;
                    while (poll(&pfd, 1, 5) > 0 && read(STDIN_FILENO, &skip, 1) == 1 &&
                           !((skip >= 'A' && skip <= 'Z') || skip == '~' || (skip >= 'a' && skip <= 'z'))) {}
                } else {
                    handleChar(ch);
                }
            }
        }
#endif
    }
}

void TypeAhead::handleChar(int c) {
    std::lock_guard<std::mutex> lock(mu_);
    if (c == '\r' || c == '\n') {
        size_t b = buffer_.find_first_not_of(' ');
        if (b == std::string::npos) {
            buffer_.clear();
            draw();
            return;
        }
        std::string cmd = buffer_.substr(b, buffer_.find_last_not_of(' ') - b + 1);
        buffer_.clear();
        if (now_ && cmd.size() > 4 && cmd.compare(0, 4, "now ") == 0) {
            size_t rest = cmd.find_first_not_of(' ', 4);
            if (rest != std::string::npos) {
                printLocked(now_(cmd.substr(rest)) + "\n");
                return;
            }
        }
        queue_.push_back(cmd);
        printLocked("  " + paint(Role::Dim, "+ queued (" + std::to_string(queue_.size()) + ")") + " " + cmd + "\n");
    } else if (c == 8 || c == 127) {
        if (!buffer_.empty()) buffer_.pop_back();
        draw();
    } else if (c == 21 || c == 23) { // Ctrl+U / Ctrl+W
        buffer_.clear();
        draw();
    } else if (c >= 32 && c < 127) {
        buffer_.push_back(static_cast<char>(c));
        draw();
    }
}

// All of the following run with mu_ held.

void TypeAhead::erase() {
    if (!lineDrawn_) return;
    std::cout << "\r\x1b[K" << std::flush;
    lineDrawn_ = false;
}

void TypeAhead::printLocked(const std::string& text) {
    erase();
    std::cout << text;
    if (!text.empty()) atLineStart_ = text.back() == '\n';
    std::cout << std::flush;
    draw();
}

void TypeAhead::draw() {
    // Mid-line (streamed output without a newline yet) nothing is drawn: it would land in that line.
    if (!atLineStart_ && frame_.empty()) return;
    if (frame_.empty() && buffer_.empty() && queue_.empty()) {
        erase();
        return;
    }
    int w = terminalWidth();
    size_t width = w > 20 ? static_cast<size_t>(w) : 80;

    std::string head = frame_.empty() ? "  " : paint(Role::Accent, frame_) + paint(Role::Dim, " running...");
    size_t used = frame_.empty() ? 2 : 1 + 11;
    std::string tail;
    if (buffer_.empty() && queue_.empty()) {
        tail = paint(Role::Dim, " \xC2\xB7 type to queue \xC2\xB7 now CMD = run at once");
        used += 43;
    } else {
        std::string count = queue_.empty() ? std::string() : std::to_string(queue_.size()) + " queued \xC2\xB7 ";
        std::string label = (frame_.empty() ? std::string() : " \xC2\xB7 ") + count + "next> ";
        size_t labelCols = 0;
        for (unsigned char ch : label) if ((ch & 0xC0) != 0x80) ++labelCols; // columns, not bytes
        std::string shown = buffer_;
        size_t avail = width > used + labelCols + 2 ? width - used - labelCols - 2 : 1;
        if (shown.size() > avail) shown = "\xE2\x80\xA6" + shown.substr(shown.size() - (avail - 1));
        tail = paint(Role::Dim, label) + paint(Role::Typed, shown);
    }
    std::cout << "\r\x1b[K" << head << tail << std::flush;
    lineDrawn_ = true;
}
