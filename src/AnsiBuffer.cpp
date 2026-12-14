#include "AnsiBuffer.h"

#include <cstdlib>

namespace {

const int kBasic[8] = {0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5};
const int kBright[8] = {0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff};

}  // namespace

void AnsiBuffer::clear() {
    lines_.assign(1, AnsiLine{});
    pending_.clear();
    fg_ = -1;
    dim_ = bold_ = false;
}

void AnsiBuffer::put(char c) {
    if (c == '\r') return;
    if (c == '\n') {
        lines_.emplace_back();
        if (lines_.size() > maxLines_) lines_.erase(lines_.begin(), lines_.begin() + static_cast<long>(lines_.size() - maxLines_));
        return;
    }
    AnsiLine& line = lines_.back();
    if (line.empty() || line.back().fg != fg_ || line.back().dim != dim_ || line.back().bold != bold_) {
        AnsiSpan s;
        s.fg = fg_;
        s.dim = dim_;
        s.bold = bold_;
        line.push_back(s);
    }
    line.back().text += c;
}

void AnsiBuffer::applySgr(const std::string& params) {
    std::vector<int> v;
    size_t i = 0;
    while (i <= params.size()) {
        size_t j = params.find(';', i);
        if (j == std::string::npos) j = params.size();
        v.push_back(j > i ? std::atoi(params.substr(i, j - i).c_str()) : 0);
        i = j + 1;
    }
    for (size_t k = 0; k < v.size(); ++k) {
        int n = v[k];
        if (n == 0) { fg_ = -1; dim_ = bold_ = false; }
        else if (n == 1) bold_ = true;
        else if (n == 2) dim_ = true;
        else if (n == 22) dim_ = bold_ = false;
        else if (n == 39) fg_ = -1;
        else if (n >= 30 && n <= 37) fg_ = kBasic[n - 30];
        else if (n >= 90 && n <= 97) fg_ = kBright[n - 90];
        else if (n == 38 && k + 4 < v.size() && v[k + 1] == 2) {
            fg_ = (v[k + 2] & 255) << 16 | (v[k + 3] & 255) << 8 | (v[k + 4] & 255);
            k += 4;
        }
    }
}

void AnsiBuffer::feed(const std::string& chunk) {
    std::string s = pending_ + chunk;
    pending_.clear();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\x1b') { put(s[i]); continue; }
        if (i + 1 >= s.size()) { pending_ = s.substr(i); break; }
        if (s[i + 1] != '[') continue;  // lone ESC: drop it
        size_t j = i + 2;
        while (j < s.size() && !(s[j] >= '@' && s[j] <= '~')) ++j;
        if (j >= s.size()) { pending_ = s.substr(i); break; }
        if (s[j] == 'm') applySgr(s.substr(i + 2, j - i - 2));
        i = j;
    }
}

std::string AnsiBuffer::plain() const {
    std::string out;
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i) out += '\n';
        for (const auto& sp : lines_[i]) out += sp.text;
    }
    return out;
}
