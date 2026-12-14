#pragma once
#include <string>
#include <vector>

class InputHistory {
public:
    void add(const std::string& line) {
        if (!line.empty() && (items_.empty() || items_.back() != line)) items_.push_back(line);
        pos_ = items_.size();
    }
    std::string up(const std::string& current) {
        if (items_.empty()) return current;
        if (pos_ == items_.size()) draft_ = current;
        if (pos_ > 0) --pos_;
        return items_[pos_];
    }
    std::string down(const std::string& current) {
        if (pos_ >= items_.size()) return current;
        ++pos_;
        return pos_ == items_.size() ? draft_ : items_[pos_];
    }
    const std::vector<std::string>& items() const { return items_; }

private:
    std::vector<std::string> items_;
    size_t pos_ = 0;
    std::string draft_;
};
