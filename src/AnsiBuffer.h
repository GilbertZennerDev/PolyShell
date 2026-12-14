#pragma once
#include <string>
#include <vector>

struct AnsiSpan {
    std::string text;
    int fg = -1;
    bool dim = false;
    bool bold = false;
};
using AnsiLine = std::vector<AnsiSpan>;

class AnsiBuffer {
public:
    explicit AnsiBuffer(size_t maxLines = 5000) : maxLines_(maxLines) { lines_.emplace_back(); }
    void feed(const std::string& chunk);
    void clear();
    const std::vector<AnsiLine>& lines() const { return lines_; }
    std::string plain() const;

private:
    void put(char c);
    void applySgr(const std::string& params);
    std::vector<AnsiLine> lines_;
    size_t maxLines_;
    std::string pending_;
    int fg_ = -1;
    bool dim_ = false, bold_ = false;
};
