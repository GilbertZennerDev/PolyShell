#include <filesystem>
#include <iostream>

#include "MindMap.h"

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

int main() {
    using K = MindMap::Kind;
    MindMap m;
    check(m.nodes().size() == 1 && m.find(m.root())->kind == K::Goal, "starts with one goal in the middle");

    int c1 = m.addCommand("git status", 1);
    check(m.find(c1)->parent == m.root(), "command hangs under the active node");
    m.setActive(c1);
    int c2 = m.addCommand("git diff", 1);
    check(m.find(c2)->parent == m.root(), "after a command, the next one is its sibling");

    int note = m.add(m.root(), K::Note, "Build kaputt?");
    m.setActive(note);
    int c3 = m.addCommand("cmake --build .", 2);
    check(m.find(c3)->parent == note && m.find(c3)->terminal == 2, "commands go under the selected note, with their terminal");
    m.setResult(c3, 1);
    check(m.find(c3)->exitCode == 1, "exit code is kept");

    m.toggleDone(note);
    check(m.find(note)->done && m.openCount() == 0, "ticking a note off");
    m.toggleDone(note);
    check(m.openCount() == 1, "unticking it again");

    check(!m.move(note, c3), "cannot move a branch into itself");
    check(!m.move(m.root(), note), "cannot move the root");
    check(m.move(c3, m.root()) && m.find(c3)->parent == m.root(), "move to another parent");
    check(m.move(c3, note), "move back");

    // layout: leaves in their own rows, parents centred, deeper = further right
    auto pos = m.layout(250, 70);
    check(pos.size() == m.nodes().size(), "every node gets a place");
    check(pos[c1].y != pos[c2].y && pos[c2].y != pos[c3].y, "leaves do not share a row");
    check(pos[c3].x > pos[note].x && pos[note].x > pos[m.root()].x, "children sit to the right");
    m.toggleCollapsed(note);
    check(m.layout(250, 70).count(c3) == 0, "collapsed branch hides its children");
    m.toggleCollapsed(note);

    // save / load, incl. tabs and newlines in text
    m.setText(note, "Zeile\tmit Tab\nund Umbruch \\ ok");
    m.toggleDone(note);
    auto file = (std::filesystem::temp_directory_path() / "polyshell_map_test.txt").string();
    check(m.save(file), "save works");
    MindMap n;
    check(n.load(file), "load works");
    check(n.nodes().size() == m.nodes().size(), "same number of nodes");
    check(n.find(note) && n.find(note)->text == "Zeile\tmit Tab\nund Umbruch \\ ok" && n.find(note)->done, "text and tick survive");
    check(n.find(c3) && n.find(c3)->parent == note && n.find(c3)->exitCode == 1, "tree and exit code survive");
    int fresh = n.add(n.root(), K::Note, "neu");
    check(m.find(fresh) == nullptr && fresh > c3, "new ids do not clash after loading");
    check(!n.load("does-not-exist.txt"), "missing file fails cleanly");
    std::filesystem::remove(file);

    // remove takes the branch with it
    size_t before = m.nodes().size();
    check(m.remove(note) && m.nodes().size() == before - 2, "removing a note removes its commands");
    check(!m.remove(m.root()), "root cannot be removed");
    check(m.find(m.active()) != nullptr, "active node is still valid");

    if (failures == 0) std::cout << "mindmap_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
