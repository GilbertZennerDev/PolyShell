#pragma once
#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

class MindMap {
public:
    enum class Kind { Goal, Note, Command };

    struct Node {
        int id = 0;
        int parent = 0;
        Kind kind = Kind::Note;
        std::string text;
        bool done = false;
        bool collapsed = false;
        int exitCode = -1;
        int terminal = 0;
    };

    struct Pos {
        float x = 0, y = 0;
        int depth = 0;
    };

    MindMap() { root_ = add(0, Kind::Goal, "Was hast du vor?"); active_ = root_; }

    int root() const { return root_; }
    int active() const { return active_; }
    void setActive(int id) { if (find(id)) active_ = id; }
    const std::vector<Node>& nodes() const { return nodes_; }
    const Node* find(int id) const {
        for (const auto& n : nodes_) if (n.id == id) return &n;
        return nullptr;
    }
    Node* find(int id) {
        for (auto& n : nodes_) if (n.id == id) return &n;
        return nullptr;
    }
    std::vector<int> children(int id) const {
        std::vector<int> out;
        for (const auto& n : nodes_) if (n.parent == id && n.id != id) out.push_back(n.id);
        return out;
    }

    int add(int parent, Kind kind, const std::string& text) {
        Node n;
        n.id = nextId_++;
        n.parent = parent;
        n.kind = kind;
        n.text = text;
        nodes_.push_back(n);
        return n.id;
    }

    int addCommand(const std::string& cmd, int terminal) {
        const Node* a = find(active_);
        int parent = !a ? root_ : (a->kind == Kind::Command && a->parent ? a->parent : a->id);
        int id = add(parent, Kind::Command, cmd);
        find(id)->terminal = terminal;
        if (Node* p = find(parent)) p->collapsed = false;
        return id;
    }
    void setResult(int id, int exitCode) { if (Node* n = find(id)) n->exitCode = exitCode; }
    void setText(int id, const std::string& t) { if (Node* n = find(id)) if (!t.empty()) n->text = t; }
    void toggleDone(int id) { if (Node* n = find(id)) n->done = !n->done; }
    void toggleCollapsed(int id) { if (Node* n = find(id)) n->collapsed = !n->collapsed; }

    bool isUnder(int id, int ancestor) const {
        for (int guard = 0; id && guard < 100000; ++guard) {
            if (id == ancestor) return true;
            const Node* n = find(id);
            if (!n) return false;
            id = n->parent;
        }
        return false;
    }

    bool move(int id, int newParent) {
        if (id == root_ || !find(id) || !find(newParent) || isUnder(newParent, id)) return false;
        find(id)->parent = newParent;
        return true;
    }

    bool remove(int id) {
        if (id == root_ || !find(id)) return false;
        const int parent = find(id)->parent;
        nodes_.erase(std::remove_if(nodes_.begin(), nodes_.end(), [&](const Node& n) { return isUnder(n.id, id); }), nodes_.end());
        if (!find(active_)) active_ = find(parent) ? parent : root_;
        return true;
    }

    std::map<int, Pos> layout(float colW, float rowH) const {
        std::map<int, Pos> out;
        float nextRow = 0;
        place(root_, 0, colW, rowH, nextRow, out);
        return out;
    }

    int openCount() const {
        int c = 0;
        for (const auto& n : nodes_) if (n.id != root_ && n.kind != Kind::Command && !n.done) ++c;
        return c;
    }

    bool save(const std::string& path) const {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << "polyshell-map 1\n" << active_ << "\n";
        for (const auto& n : nodes_)
            f << n.id << '\t' << n.parent << '\t' << static_cast<int>(n.kind) << '\t' << n.done << '\t' << n.collapsed << '\t'
              << n.exitCode << '\t' << n.terminal << '\t' << esc(n.text) << '\n';
        return static_cast<bool>(f);
    }

    bool load(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        std::string head, line;
        if (!f || !std::getline(f, head) || head != "polyshell-map 1") return false;
        std::vector<Node> loaded;
        int active = 0, maxId = 0;
        if (!std::getline(f, line)) return false;
        active = std::atoi(line.c_str());
        while (std::getline(f, line)) {
            std::vector<std::string> p;
            std::stringstream ss(line);
            std::string cell;
            while (std::getline(ss, cell, '\t')) p.push_back(cell);
            if (p.size() < 7) continue;
            Node n;
            n.id = std::atoi(p[0].c_str());
            n.parent = std::atoi(p[1].c_str());
            n.kind = static_cast<Kind>(std::clamp(std::atoi(p[2].c_str()), 0, 2));
            n.done = p[3] == "1";
            n.collapsed = p[4] == "1";
            n.exitCode = std::atoi(p[5].c_str());
            n.terminal = std::atoi(p[6].c_str());
            n.text = p.size() > 7 ? unesc(p[7]) : "";
            if (n.id <= 0) continue;
            maxId = std::max(maxId, n.id);
            loaded.push_back(n);
        }
        if (loaded.empty() || loaded[0].parent != 0) return false;
        nodes_ = loaded;
        root_ = nodes_[0].id;
        nextId_ = maxId + 1;
        active_ = find(active) ? active : root_;
        return true;
    }

private:
    static std::string esc(const std::string& s) {
        std::string o;
        for (char c : s) o += c == '\\' ? "\\\\" : c == '\t' ? "\\t" : c == '\n' ? "\\n" : c == '\r' ? "" : std::string(1, c);
        return o;
    }
    static std::string unesc(const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                ++i;
                o += s[i] == 't' ? '\t' : s[i] == 'n' ? '\n' : s[i];
            } else {
                o += s[i];
            }
        }
        return o;
    }

    float place(int id, int depth, float colW, float rowH, float& nextRow, std::map<int, Pos>& out) const {
        std::vector<int> kids;
        if (!find(id)->collapsed) kids = children(id);
        float y;
        if (kids.empty()) {
            y = nextRow++ * rowH;
        } else {
            float first = 0, last = 0;
            for (size_t i = 0; i < kids.size(); ++i) {
                float cy = place(kids[i], depth + 1, colW, rowH, nextRow, out);
                if (i == 0) first = cy;
                last = cy;
            }
            y = (first + last) / 2;
        }
        out[id] = Pos{static_cast<float>(depth) * colW, y, depth};
        return y;
    }

    std::vector<Node> nodes_;
    int root_ = 0, active_ = 0, nextId_ = 1;
};
