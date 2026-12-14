#include <iostream>

#include "MapCommands.h"

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

int main() {
    using namespace mapcmd;
    MindMap m;

    check(run(m, "goal Build reparieren").ok && m.find(m.root())->text == "Build reparieren", "goal sets the middle");
    Reply a = run(m, "add Logs lesen");
    check(a.ok && m.find(a.node)->parent == m.root() && m.find(a.node)->kind == MindMap::Kind::Note, "add puts a note under the active node");
    Reply b = run(m, "add Testfall isolieren under goal");
    check(b.ok && m.find(b.node)->parent == m.root(), "add ... under goal");
    Reply c = run(m, "idee Cache leeren unter logs");
    check(c.ok && m.find(c.node)->parent == a.node, "German word + partial name as parent: " + c.text);

    check(run(m, "done logs").ok && m.find(a.node)->done, "done by part of the text");
    check(run(m, "undone logs").ok && !m.find(a.node)->done, "undone");
    check(run(m, "erledigt cache").ok && m.find(c.node)->done, "German done");

    check(run(m, "rename Testfall to Test isolieren").ok && m.find(b.node)->text == "Test isolieren", "rename ... to ...");
    check(run(m, "move cache under test").ok && m.find(c.node)->parent == b.node, "move ... under ...");
    check(!run(m, "move test under cache").ok, "moving into its own branch is refused");

    Reply amb = run(m, "done e");
    check(!amb.ok && amb.text.find("passt auf") != std::string::npos, "ambiguous name asks for more: " + amb.text);
    check(!run(m, "done gibtsnicht").ok, "unknown name is an error");

    check(run(m, "fold goal").ok && m.find(m.root())->collapsed, "fold");
    check(run(m, "expand goal").ok && !m.find(m.root())->collapsed, "expand");
    check(run(m, "focus test").ok && m.active() == b.node, "focus changes the active node");
    Reply d = run(m, "add this one");
    check(d.ok && m.find(d.node)->parent == b.node, "new notes land under the focused node");

    Reply list = run(m, "what is open");
    check(list.ok && list.text.find("offen") != std::string::npos, "list: " + list.text);
    check(run(m, "help").ok, "help answers");

    Reply free = run(m, "Vielleicht liegt es am Proxy");
    check(free.ok && m.find(free.node)->text == "Vielleicht liegt es am Proxy", "a plain sentence becomes a note");

    size_t before = m.nodes().size();
    check(run(m, "delete test").ok && m.nodes().size() < before, "delete removes the branch");
    check(!run(m, "delete goal").ok, "the middle cannot be deleted");
    check(run(m, "").text.empty() && !run(m, "   ").ok, "empty line does nothing");

    if (failures == 0) std::cout << "mapcmd_test: all ok\n";
    return failures == 0 ? 0 : 1;
}
