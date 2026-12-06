#pragma once
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace lineedit {

enum class Key { Char, Enter, CtrlC, CtrlD, Backspace, Delete, Tab, BackTab, Up, Down, Left, Right, Home, End,
               WordLeft, WordRight, DelWord, DelWordRight, DelToStart, DelToEnd, ClearScreen, Search,
               Undo, Redo, Yank, YankPop, LastArg, CtrlX,
               SelLeft, SelRight, SelHome, SelEnd, Other, Eof };

struct KeyPress {
    Key key;
    int ch = 0;
};

}

size_t historySearch(const std::vector<std::string>& history, const std::string& query, size_t before);

class LineEditor {
public:
    LineEditor(std::string historyPath, std::vector<std::string> completionWords);
    ~LineEditor();

    void setHighlighter(std::function<std::string(const std::string&)> fn) { highlighter_ = std::move(fn); }
    void setPlaceholder(std::string text) { placeholder_ = std::move(text); }
    void setRightInfo(std::function<std::string()> fn) { rightInfo_ = std::move(fn); }

    void setKeySource(std::function<lineedit::KeyPress()> fn) { keySource_ = std::move(fn); }
    void setPendingProbe(std::function<bool()> fn) { pendingProbe_ = std::move(fn); }
    void setClipboard(std::function<void(const std::string&)> fn) { clipboard_ = std::move(fn); }
    void setExternalEditor(std::function<std::optional<std::string>(const std::string&)> fn) { externalEditor_ = std::move(fn); }
    void setAutoPair(bool on) { autoPair_ = on; }

    static bool needsMore(const std::string& line);
    static std::string joinContinued(const std::string& head, const std::string& next);

    std::optional<std::string> readLine(const std::string& prompt, const std::string& initial = "");
    std::optional<std::string> readCommand(const std::string& prompt, const std::string& initial = "");
    void clearPending() { pending_.clear(); }
    size_t pendingCount() const { return pending_.size(); }
    void remember(const std::string& line) { addHistory(line); }
    void forgetLast(const std::string& line) { if (!history_.empty() && history_.back() == line) history_.pop_back(); }
    const std::vector<std::string>& history() const { return history_; }
    std::vector<std::string> completions(const std::string& buffer) const;

    void setBaseDir(std::function<std::string()> fn) { baseDir_ = std::move(fn); }
    void setScriptDirs(std::vector<std::string> dirs) { scriptDirs_ = std::move(dirs); }

private:
    std::function<std::string()> baseDir_;
    std::vector<std::string> scriptDirs_;
    std::string historyPath_;
    std::vector<std::string> completionWords_;
    std::vector<std::string> history_;
    std::function<std::string(const std::string&)> highlighter_;
    std::string placeholder_;
    std::function<std::string()> rightInfo_;

    std::function<lineedit::KeyPress()> keySource_;
    std::function<bool()> pendingProbe_;
    std::function<void(const std::string&)> clipboard_;
    std::function<std::optional<std::string>(const std::string&)> externalEditor_;
    bool autoPair_ = true;
    bool interactive_ = false;
    bool continuing_ = false;
    bool cancelled_ = false;
    std::deque<std::string> pending_;
    std::vector<std::string> kill_;
    mutable size_t selAnchor_ = static_cast<size_t>(-1);

    std::optional<std::string> readOne(const std::string& prompt, const std::string& initial);
    lineedit::KeyPress nextKey() const;
    bool inputPending(int waitMs) const;
    std::optional<std::string> readImpl(const std::string& prompt, const std::string& initial, bool takePending);
    void loadHistory();
    void saveHistory() const;
    void addHistory(const std::string& line);

    std::string completeLastToken(const std::string& buffer) const;
    std::string historyGhost(const std::string& buffer) const;
    std::string suggestion(const std::string& buffer) const;
    void render(const std::string& prompt, const std::string& buffer, size_t cursor) const;
    std::string clearBlock() const;
    mutable size_t cursorRows_ = 0;
};
