// Drives the line editor with scripted keys (no console needed).
#include <deque>
#include <iostream>
#include <string>

#include "LineEditor.h"

using namespace lineedit;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
    if (!ok) ++failures;
}

struct Keys {
    std::deque<KeyPress> q;
    size_t fast = 0; // the next `fast` keys arrive as a paste (already waiting)
    Keys& text(const std::string& s) { for (char c : s) q.push_back({Key::Char, c}); return *this; }
    Keys& key(Key k) { q.push_back({k}); return *this; }
    Keys& enter() { return key(Key::Enter); }
    Keys& line(const std::string& s) { return text(s).enter(); }
};

static LineEditor make(Keys& k, bool pair = false) {
    LineEditor ed("", {"ls"});
    ed.setKeySource([&k]() { if (k.q.empty()) return KeyPress{Key::Eof}; KeyPress p = k.q.front(); k.q.pop_front(); if (k.fast) --k.fast; return p; });
    ed.setPendingProbe([&k]() { return k.fast > 0; });
    ed.setAutoPair(pair);
    return ed;
}

int main() {
    // 2: continuation detection
    check(LineEditor::needsMore("echo a \\"), "trailing backslash continues");
    check(!LineEditor::needsMore("cd C:\Dev\\"), "path backslash does not");
    check(LineEditor::needsMore("a |"), "pipe continues");
    check(LineEditor::needsMore("a &&"), "&& continues");
    check(LineEditor::needsMore("echo \"hi"), "open quote continues");
    check(!LineEditor::needsMore("echo Tom's"), "apostrophe in word is no quote");
    check(LineEditor::joinContinued("echo a \\", "b") == "echo a b", "join drops backslash");

    { // continuation prompt
        Keys k; k.line("echo a \\").line("b");
        auto ed = make(k);
        auto r = ed.readLine("> ");
        check(r && *r == "echo a b", "continued line is joined");
    }
    { // 3: undo / redo
        Keys k; k.text("abc").key(Key::Undo).enter();
        auto ed = make(k); auto r = ed.readLine("");
        check(r && r->empty(), "undo removes typed run");
        Keys k2; k2.text("abc").key(Key::Undo).key(Key::Redo).enter();
        auto ed2 = make(k2); auto r2 = ed2.readLine("");
        check(r2 && *r2 == "abc", "redo brings it back");
    }
    { // 4: kill ring
        Keys k; k.text("one two").key(Key::DelWord).text("X ").key(Key::Yank).enter();
        auto ed = make(k); auto r = ed.readLine("");
        check(r && *r == "one X two", "Ctrl+W then Ctrl+Y");
    }
    { // 5: last argument
        Keys k; k.line("cp a.txt b.txt").text("cat ").key(Key::LastArg).enter();
        auto ed = make(k); ed.readLine(""); auto r = ed.readLine("");
        check(r && *r == "cat b.txt", "Alt+. inserts last argument");
    }
    { // 7: auto pair
        Keys k; k.text("echo (").text("x").text(")").enter();
        auto ed = make(k, true); auto r = ed.readLine("");
        check(r && *r == "echo (x)", "bracket closes and is stepped over");
        Keys k2; k2.text("(").key(Key::Backspace).enter();
        auto ed2 = make(k2, true); auto r2 = ed2.readLine("");
        check(r2 && r2->empty(), "backspace removes empty pair");
    }
    { // 8: selection + copy
        std::string clip;
        Keys k; k.text("hello").key(Key::SelLeft).key(Key::SelLeft).key(Key::CtrlC).enter();
        auto ed = make(k); ed.setClipboard([&](const std::string& t) { clip = t; });
        auto r = ed.readLine("");
        check(clip == "lo" && r && *r == "hello", "Shift+Left selects, Ctrl+C copies");
        Keys k2; k2.text("hello").key(Key::SelLeft).text("X").enter();
        auto ed2 = make(k2); auto r2 = ed2.readLine("");
        check(r2 && *r2 == "hellX", "typing replaces selection");
    }
    { // 9: external editor
        Keys k; k.text("old").key(Key::CtrlX).key(Key::End).enter();
        auto ed = make(k); ed.setExternalEditor([](const std::string&) { return std::optional<std::string>("new text"); });
        auto r = ed.readLine("");
        check(r && *r == "new text", "Ctrl+X Ctrl+E takes editor result");
    }
    { // 10: history
        Keys k; k.line("a").line("b").line("a").line(" secret");
        auto ed = make(k);
        for (int i = 0; i < 4; ++i) ed.readLine("");
        auto& h = ed.history();
        check(h.size() == 2 && h[0] == "b" && h[1] == "a", "dedup whole history, leading space not saved");
    }
    { // 1: paste
        Keys k; k.text("echo 1").enter().text("echo 2").enter().text("echo 3").enter().enter();
        auto ed = make(k);
        k.fast = 21; // 3 x (6 chars + Enter); the answer Enter comes after the paste
        // first key line: Enter with more pending -> block shown, final Enter confirms
        auto r = ed.readCommand("");
        check(r && *r == "echo 1" && ed.pendingCount() == 2, "paste runs first, queues rest");
        auto r2 = ed.readCommand("");
        auto r3 = ed.readCommand("");
        check(r2 && *r2 == "echo 2" && r3 && *r3 == "echo 3" && ed.pendingCount() == 0, "queued lines come from readCommand");
    }
    { // paste cancel
        Keys k; k.text("echo 1").enter().text("echo 2").enter().key(Key::Other);
        k.fast = 14;
        auto ed = make(k);
        k.q.push_back({Key::Eof});
        ed.readCommand("");
        check(ed.pendingCount() == 0, "cancel queues nothing");
    }
    std::cout << (failures ? "FAILED\n" : "all passed\n");
    return failures ? 1 : 0;
}
