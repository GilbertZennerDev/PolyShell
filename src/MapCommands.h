#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "MindMap.h"

namespace mapcmd {

struct Reply {
    bool ok = false;
    std::string text;
    int node = 0;
};

inline std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline std::string trimmed(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> w;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') { if (!cur.empty()) w.push_back(cur), cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}
inline std::string join(const std::vector<std::string>& w, size_t from, size_t to) {
    std::string o;
    for (size_t i = from; i < to && i < w.size(); ++i) o += (o.empty() ? "" : " ") + w[i];
    return o;
}
inline bool isAny(const std::string& w, std::initializer_list<const char*> set) {
    for (const char* s : set) if (w == s) return true;
    return false;
}
inline bool isSep(const std::string& w) { return isAny(w, {"under", "in", "to", "into", "unter", "zu", "nach", "als"}); }

inline int resolve(const MindMap& m, const std::string& ref, std::string& err) {
    std::string r = lower(trimmed(ref));
    if (r.empty() || isAny(r, {"this", "here", "it", "das", "hier", "es"})) return m.active();
    if (isAny(r, {"goal", "root", "ziel", "mitte", "center"})) return m.root();
    if (isAny(r, {"last", "letzte", "letzter", "letztes", "previous"})) return m.nodes().back().id;
    std::vector<int> hits;
    for (const auto& n : m.nodes()) {
        std::string t = lower(n.text);
        if (t == r) return n.id;
        if (t.find(r) != std::string::npos) hits.push_back(n.id);
    }
    if (hits.size() == 1) return hits[0];
    err = hits.empty() ? "Ich finde keinen Knoten mit \"" + trimmed(ref) + "\"."
                       : "\"" + trimmed(ref) + "\" passt auf " + std::to_string(hits.size()) + " Knoten, bitte genauer.";
    return 0;
}

inline std::string shortText(const MindMap& m, int id) {
    const auto* n = m.find(id);
    if (!n) return "?";
    return n->text.size() > 40 ? n->text.substr(0, 37) + "..." : n->text;
}

inline Reply fail(const std::string& t) { return Reply{false, t, 0}; }

inline Reply run(MindMap& m, const std::string& line) {
    std::vector<std::string> w = words(trimmed(line));
    if (w.empty()) return fail("");
    const std::string act = lower(w[0]);
    const std::string whole = lower(trimmed(line));

    if (isAny(whole, {"help", "hilfe", "?"}))
        return Reply{true, "add <Text> [unter <Knoten>] | done <Knoten> | rename <Knoten> zu <Text> | move <Knoten> unter <Knoten> | "
                           "delete <Knoten> | focus <Knoten> | fold/expand <Knoten> | goal <Text> | list",
                     0};
    if (isAny(whole, {"list", "open", "what is open", "what's open", "whats open", "was ist offen", "offen", "liste"})) {
        std::string o;
        int c = 0;
        for (const auto& n : m.nodes())
            if (n.id != m.root() && n.kind != MindMap::Kind::Command && !n.done) o += (c++ ? ", " : "") + shortText(m, n.id);
        return Reply{true, c ? std::to_string(c) + " offen: " + o : "Alles erledigt.", 0};
    }

    size_t sep = w.size();
    for (size_t i = 2; i < w.size(); ++i)
        if (isSep(lower(w[i]))) { sep = i; break; }
    const std::string first = join(w, 1, sep);
    const std::string second = sep < w.size() ? join(w, sep + 1, w.size()) : "";
    std::string err;

    if (isAny(act, {"goal", "ziel"})) {
        if (first.empty() && second.empty()) return fail("Welches Ziel?");
        m.setText(m.root(), trimmed(join(w, 1, w.size())));
        return Reply{true, "Ziel: " + shortText(m, m.root()), m.root()};
    }
    if (isAny(act, {"add", "note", "idea", "task", "todo", "notiz", "idee", "neu", "new"})) {
        if (first.empty()) return fail("Was soll ich hinzufügen?");
        int parent = m.active();
        if (!second.empty()) {
            parent = resolve(m, second, err);
            if (!parent) return fail(err);
        } else if (const auto* a = m.find(parent); a && a->kind == MindMap::Kind::Command && a->parent) {
            parent = a->parent;
        }
        int id = m.add(parent, MindMap::Kind::Note, first);
        m.find(parent)->collapsed = false;
        m.setActive(id);
        return Reply{true, "Neu unter \"" + shortText(m, parent) + "\": " + shortText(m, id), id};
    }
    if (isAny(act, {"done", "finish", "check", "erledigt", "fertig", "tick"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        if (!m.find(id)->done) m.toggleDone(id);
        return Reply{true, "Erledigt: " + shortText(m, id), id};
    }
    if (isAny(act, {"undone", "reopen", "untick", "offen"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        if (m.find(id)->done) m.toggleDone(id);
        return Reply{true, "Wieder offen: " + shortText(m, id), id};
    }
    if (isAny(act, {"rename", "umbenennen"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        if (second.empty()) return fail("Wie soll er heißen? (rename <Knoten> zu <Text>)");
        m.setText(id, second);
        return Reply{true, "Umbenannt: " + shortText(m, id), id};
    }
    if (isAny(act, {"move", "verschiebe", "verschieben"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        int to = resolve(m, second, err);
        if (!to) return fail(second.empty() ? "Wohin? (move <Knoten> unter <Knoten>)" : err);
        if (!m.move(id, to)) return fail("Das geht nicht (Mitte oder Schleife).");
        return Reply{true, "Verschoben: " + shortText(m, id) + " -> " + shortText(m, to), id};
    }
    if (isAny(act, {"delete", "remove", "rm", "lösche", "loesche", "löschen", "entferne"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        std::string name = shortText(m, id);
        if (!m.remove(id)) return fail("Die Mitte lässt sich nicht löschen.");
        return Reply{true, "Gelöscht: " + name, 0};
    }
    if (isAny(act, {"focus", "select", "go", "work", "gehe", "arbeite", "fokus"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        m.setActive(id);
        return Reply{true, "Du arbeitest an: " + shortText(m, id), id};
    }
    if (isAny(act, {"fold", "collapse", "zu", "zuklappen"}) || isAny(act, {"expand", "unfold", "auf", "aufklappen"})) {
        int id = resolve(m, first, err);
        if (!id) return fail(err);
        m.find(id)->collapsed = isAny(act, {"fold", "collapse", "zu", "zuklappen"});
        return Reply{true, (m.find(id)->collapsed ? "Eingeklappt: " : "Aufgeklappt: ") + shortText(m, id), id};
    }

    int parent = m.active();
    if (const auto* a = m.find(parent); a && a->kind == MindMap::Kind::Command && a->parent) parent = a->parent;
    int id = m.add(parent, MindMap::Kind::Note, trimmed(line));
    m.setActive(id);
    return Reply{true, "Notiert unter \"" + shortText(m, parent) + "\"", id};
}

}
