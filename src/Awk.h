#pragma once

#include <cctype>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace awk {

struct Tok {
    enum K { Num, Str, Ident, Regex, Op, Newline, End } k;
    std::string s;
};

inline std::vector<Tok> lex(const std::string& p) {
    std::vector<Tok> t;
    size_t i = 0;
    auto prevOperand = [&]() {
        if (t.empty()) return false;
        const Tok& l = t.back();
        return l.k == Tok::Num || l.k == Tok::Str || l.k == Tok::Ident || (l.k == Tok::Op && (l.s == ")" || l.s == "]"));
    };
    static const char* two[] = {"&&", "||", "==", "!=", "<=", ">=", "+=", "-=", "*=", "/=", "%=", "++", "--", "!~", ">>"};
    while (i < p.size()) {
        char c = p[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '\\' && i + 1 < p.size() && p[i + 1] == '\n') { i += 2; continue; }
        if (c == '#') { while (i < p.size() && p[i] != '\n') ++i; continue; }
        if (c == '\n') { t.push_back({Tok::Newline, "\n"}); ++i; continue; }
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < p.size() && std::isdigit(static_cast<unsigned char>(p[i + 1])))) {
            size_t j = i;
            while (j < p.size() && (std::isdigit(static_cast<unsigned char>(p[j])) || p[j] == '.')) ++j;
            t.push_back({Tok::Num, p.substr(i, j - i)});
            i = j;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t j = i;
            while (j < p.size() && (std::isalnum(static_cast<unsigned char>(p[j])) || p[j] == '_')) ++j;
            t.push_back({Tok::Ident, p.substr(i, j - i)});
            i = j;
            continue;
        }
        if (c == '"') {
            std::string raw;
            size_t j = i + 1;
            for (; j < p.size() && p[j] != '"'; ++j) {
                if (p[j] == '\\' && j + 1 < p.size()) { raw += p[j]; raw += p[++j]; }
                else raw += p[j];
            }
            if (j >= p.size()) throw std::runtime_error("unterminated string");
            t.push_back({Tok::Str, raw});
            i = j + 1;
            continue;
        }
        if (c == '/' && !prevOperand()) {
            std::string raw;
            size_t j = i + 1;
            for (; j < p.size() && p[j] != '/'; ++j) {
                if (p[j] == '\\' && j + 1 < p.size() && p[j + 1] == '/') { raw += '/'; ++j; }
                else if (p[j] == '\\' && j + 1 < p.size()) { raw += p[j]; raw += p[++j]; }
                else raw += p[j];
            }
            if (j >= p.size()) throw std::runtime_error("unterminated regex");
            t.push_back({Tok::Regex, raw});
            i = j + 1;
            continue;
        }
        bool matched = false;
        for (const char* o : two) {
            if (p.compare(i, 2, o) == 0) { t.push_back({Tok::Op, o}); i += 2; matched = true; break; }
        }
        if (matched) continue;
        t.push_back({Tok::Op, std::string(1, c)});
        ++i;
    }
    t.push_back({Tok::End, ""});
    return t;
}

struct Node;
using NP = std::shared_ptr<Node>;
struct Node {
    std::string kind, s;
    std::vector<NP> a;
};

inline NP mk(const std::string& kind, const std::string& s = "", std::vector<NP> a = {}) {
    auto n = std::make_shared<Node>();
    n->kind = kind;
    n->s = s;
    n->a = std::move(a);
    return n;
}

struct Item {
    std::string kind;
    NP pattern;
    NP action;
};

class Parser {
public:
    explicit Parser(std::vector<Tok> t) : t_(std::move(t)) {}
    std::set<std::string> arrays, vars;

    std::vector<Item> program() {
        std::vector<Item> items;
        for (;;) {
            skipSeps();
            if (peek().k == Tok::End) break;
            Item it;
            if (isIdent("BEGIN")) { ++p_; it.kind = "begin"; it.action = block(); }
            else if (isIdent("END")) { ++p_; it.kind = "end"; it.action = block(); }
            else {
                it.kind = "main";
                if (!isOp("{")) it.pattern = expr(false);
                if (isOp("{")) it.action = block();
            }
            items.push_back(it);
        }
        return items;
    }

private:
    std::vector<Tok> t_;
    size_t p_ = 0;

    const Tok& peek() const { return t_[p_]; }
    bool isOp(const char* o) const { return peek().k == Tok::Op && peek().s == o; }
    bool isIdent(const char* o) const { return peek().k == Tok::Ident && peek().s == o; }
    void expectOp(const char* o) {
        if (!isOp(o)) throw std::runtime_error(std::string("expected '") + o + "'");
        ++p_;
    }
    void skipNl() { while (peek().k == Tok::Newline) ++p_; }
    void skipSeps() { while (peek().k == Tok::Newline || isOp(";")) ++p_; }

    NP block() {
        skipNl();
        expectOp("{");
        std::vector<NP> st;
        for (;;) {
            skipSeps();
            if (isOp("}")) { ++p_; break; }
            if (peek().k == Tok::End) throw std::runtime_error("missing '}'");
            st.push_back(stmt());
        }
        return mk("block", "", st);
    }

    bool atStmtEnd() const { return peek().k == Tok::Newline || peek().k == Tok::End || isOp(";") || isOp("}"); }

    NP simpleOrBlock() {
        skipNl();
        if (isOp("{")) return block();
        return stmt();
    }

    NP stmt() {
        if (isOp("{")) return block();
        if (peek().k == Tok::Ident) {
            const std::string w = peek().s;
            if (w == "print" || w == "printf") {
                ++p_;
                std::vector<NP> args;
                if (!atStmtEnd() && !isOp(">") && !isOp(">>") && !isOp("|")) {
                    args.push_back(expr(true));
                    while (isOp(",")) { ++p_; skipNl(); args.push_back(expr(true)); }
                }
                if (isOp(">") || isOp(">>") || isOp("|")) throw std::runtime_error("output redirection in print");
                if (w == "printf" && args.empty()) throw std::runtime_error("printf without format");
                return mk(w, "", args);
            }
            if (w == "next") { ++p_; return mk("next"); }
            if (w == "exit" || w == "getline" || w == "delete" || w == "function" || w == "return" || w == "do")
                throw std::runtime_error("'" + w + "' is not supported");
            if (w == "if") {
                ++p_;
                expectOp("(");
                NP c = expr(false);
                expectOp(")");
                NP th = simpleOrBlock();
                size_t save = p_;
                skipSeps();
                if (isIdent("else")) {
                    ++p_;
                    NP el = simpleOrBlock();
                    return mk("if", "", {c, th, el});
                }
                p_ = save;
                return mk("if", "", {c, th});
            }
            if (w == "while") {
                ++p_;
                expectOp("(");
                NP c = expr(false);
                expectOp(")");
                return mk("while", "", {c, simpleOrBlock()});
            }
            if (w == "for") {
                ++p_;
                expectOp("(");
                if (peek().k == Tok::Ident && t_[p_ + 1].k == Tok::Ident && t_[p_ + 1].s == "in" && t_[p_ + 2].k == Tok::Ident &&
                    t_[p_ + 3].k == Tok::Op && t_[p_ + 3].s == ")") {
                    std::string k = peek().s, arr = t_[p_ + 2].s;
                    p_ += 4;
                    arrays.insert(arr);
                    vars.insert(k);
                    return mk("forin", k + " " + arr, {simpleOrBlock()});
                }
                NP init = stmt();
                expectOp(";");
                NP c = expr(false);
                expectOp(";");
                NP inc = stmt();
                expectOp(")");
                return mk("for", "", {init, c, inc, simpleOrBlock()});
            }
        }
        NP e = expr(false);
        if (e->kind != "assign" && e->kind != "incdec") throw std::runtime_error("expression statement without effect");
        return mk("expr", "", {e});
    }

    NP expr(bool noGt) { return ternary(noGt); }

    NP ternary(bool noGt) {
        NP c = orExpr(noGt);
        if (isOp("?")) {
            ++p_;
            NP a = ternary(noGt);
            expectOp(":");
            NP b = ternary(noGt);
            return mk("cond", "", {c, a, b});
        }
        if (peek().k == Tok::Op) {
            const std::string o = peek().s;
            if (o == "=" || o == "+=" || o == "-=" || o == "*=" || o == "/=" || o == "%=") {
                if (c->kind != "var" && c->kind != "elem") throw std::runtime_error("assignment target not supported");
                ++p_;
                NP r = ternary(noGt);
                return mk("assign", o, {c, r});
            }
        }
        return c;
    }

    NP orExpr(bool g) {
        NP l = andExpr(g);
        while (isOp("||")) { ++p_; skipNl(); l = mk("logic", "||", {l, andExpr(g)}); }
        return l;
    }
    NP andExpr(bool g) {
        NP l = matchExpr(g);
        while (isOp("&&")) { ++p_; skipNl(); l = mk("logic", "&&", {l, matchExpr(g)}); }
        return l;
    }
    NP matchExpr(bool g) {
        NP l = cmpExpr(g);
        while (isOp("~") || isOp("!~")) {
            std::string o = peek().s;
            ++p_;
            l = mk("match", o, {l, cmpExpr(g)});
        }
        return l;
    }
    NP cmpExpr(bool g) {
        NP l = concat(g);
        if (peek().k == Tok::Op) {
            const std::string o = peek().s;
            if (o == "==" || o == "!=" || o == "<" || o == "<=" || o == ">=" || (o == ">" && !g)) {
                ++p_;
                return mk("cmp", o, {l, concat(g)});
            }
        }
        return l;
    }
    bool startsOperand() const {
        const Tok& k = peek();
        if (k.k == Tok::Num || k.k == Tok::Str || k.k == Tok::Regex) return true;
        if (k.k == Tok::Ident) return k.s != "in" && k.s != "else";
        if (k.k == Tok::Op) return k.s == "$" || k.s == "(" || k.s == "!";
        return false;
    }
    NP concat(bool g) {
        NP l = additive();
        while (startsOperand() && !isOp("!")) l = mk("concat", "", {l, additive()});
        (void)g;
        return l;
    }
    NP additive() {
        NP l = term();
        while (isOp("+") || isOp("-")) {
            std::string o = peek().s;
            ++p_;
            l = mk("bin", o, {l, term()});
        }
        return l;
    }
    NP term() {
        NP l = unary();
        while (isOp("*") || isOp("/") || isOp("%")) {
            std::string o = peek().s;
            ++p_;
            l = mk("bin", o, {l, unary()});
        }
        return l;
    }
    NP unary() {
        if (isOp("!")) { ++p_; return mk("not", "", {unary()}); }
        if (isOp("-")) { ++p_; return mk("neg", "", {unary()}); }
        if (isOp("+")) { ++p_; return unary(); }
        return postfix();
    }
    NP postfix() {
        NP e = primary();
        if ((isOp("++") || isOp("--")) && (e->kind == "var" || e->kind == "elem")) {
            std::string o = peek().s;
            ++p_;
            return mk("incdec", o, {e});
        }
        return e;
    }
    NP primary() {
        const Tok k = peek();
        if (k.k == Tok::Num) { ++p_; return mk("num", k.s); }
        if (k.k == Tok::Str) { ++p_; return mk("str", k.s); }
        if (k.k == Tok::Regex) { ++p_; return mk("regex", k.s); }
        if (isOp("$")) {
            ++p_;
            return mk("field", "", {isOp("(") ? primary() : fieldOperand()});
        }
        if (isOp("(")) {
            ++p_;
            NP e = expr(false);
            expectOp(")");
            return e;
        }
        if (k.k == Tok::Ident) {
            ++p_;
            if (isOp("(")) {
                ++p_;
                std::vector<NP> args;
                if (!isOp(")")) {
                    args.push_back(expr(false));
                    while (isOp(",")) { ++p_; args.push_back(expr(false)); }
                }
                expectOp(")");
                static const std::set<std::string> known = {"length", "substr", "index", "toupper", "tolower", "int", "sqrt"};
                if (!known.count(k.s)) throw std::runtime_error("function '" + k.s + "' is not supported");
                return mk("call", k.s, args);
            }
            if (k.s == "length") return mk("call", "length");
            if (isOp("[")) {
                ++p_;
                NP key = expr(false);
                expectOp("]");
                arrays.insert(k.s);
                return mk("elem", k.s, {key});
            }
            if (k.s == "NF" || k.s == "NR" || k.s == "FNR") return mk("var", k.s);
            if (k.s == "FS" || k.s == "OFS" || k.s == "ORS" || k.s == "RS" || k.s == "FILENAME" || k.s == "SUBSEP")
                throw std::runtime_error("built-in variable " + k.s + " is not supported");
            vars.insert(k.s);
            return mk("var", k.s);
        }
        throw std::runtime_error("unexpected '" + (k.s.empty() ? std::string("end of program") : k.s) + "'");
    }
    NP fieldOperand() {
        if (isOp("-") || isOp("!") || isOp("+")) throw std::runtime_error("unsupported field index");
        return primary();
    }
};

struct E {
    std::string c;
    char t;
};

inline std::string sq(const std::string& s) {
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += '\''; o += c; }
    return o + "'";
}

inline std::string unescape(const std::string& raw) {
    std::string o;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char n = raw[++i];
            if (n == 'n') o += '\n';
            else if (n == 't') o += '\t';
            else if (n == 'r') o += '\r';
            else if (n == '\\') o += '\\';
            else if (n == '"') o += '"';
            else if (n == '/') o += '/';
            else { o += '\\'; o += n; }
        } else o += raw[i];
    }
    return o;
}

inline std::string dq(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"') o += "`\"";
        else if (c == '$') o += "`$";
        else if (c == '`') o += "``";
        else if (c == '\n') o += "`n";
        else if (c == '\t') o += "`t";
        else if (c == '\r') o += "`r";
        else o += c;
    }
    return o + "\"";
}

class Gen {
public:
    std::set<std::string> arrays;

    std::string var(const std::string& n) const {
        static const char* reserved[] = {"input", "args", "error", "home", "host", "pid", "pwd", "matches", "null", "true", "false",
                                         "this", "foreach", "switch", "psitem", "env", "event", "sender", "profile"};
        std::string low;
        for (char c : n) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const char* r : reserved) if (low == r) return "$" + n + "_";
        return "$" + n;
    }

    std::string stmt(const NP& n) {
        const std::string& k = n->kind;
        if (k == "block") {
            std::string o;
            for (auto& s : n->a) { if (!o.empty()) o += "; "; o += stmt(s); }
            return o;
        }
        if (k == "next") return "return";
        if (k == "expr") return effect(n->a[0]);
        if (k == "print") {
            if (n->a.empty()) return "Write-Output $_";
            if (n->a.size() == 1) return "Write-Output (" + str(gen(n->a[0])) + ")";
            std::string o = "Write-Output (@(";
            for (size_t i = 0; i < n->a.size(); ++i) { if (i) o += ", "; o += str(gen(n->a[i])); }
            return o + ") -join ' ')";
        }
        if (k == "printf") return printfStmt(n);
        if (k == "if") {
            std::string o = "if (" + truth(gen(n->a[0])) + ") { " + stmt(n->a[1]) + " }";
            if (n->a.size() > 2) o += " else { " + stmt(n->a[2]) + " }";
            return o;
        }
        if (k == "while") return "while (" + truth(gen(n->a[0])) + ") { " + stmt(n->a[1]) + " }";
        if (k == "for") return "for (" + stmt(n->a[0]) + "; " + truth(gen(n->a[1])) + "; " + stmt(n->a[2]) + ") { " + stmt(n->a[3]) + " }";
        if (k == "forin") {
            size_t sp = n->s.find(' ');
            return "foreach (" + var(n->s.substr(0, sp)) + " in @(" + var(n->s.substr(sp + 1)) + ".Keys)) { " + stmt(n->a[0]) + " }";
        }
        throw std::runtime_error("statement '" + k + "' is not supported");
    }

private:
    std::string num(const E& e) { return e.t == 'n' ? e.c : "[double](" + e.c + ")"; }
    std::string str(const E& e) { return e.t == 's' ? e.c : "[string](" + e.c + ")"; }
    std::string truth(const E& e) {
        if (e.t == 'n') return e.c;
        if (e.t == 's') return "(" + e.c + " -ne '')";
        return "([string](" + e.c + ") -notin @('', '0'))";
    }
    std::string lval(const NP& n) {
        if (n->kind == "var") return var(n->s);
        return var(n->s) + "[[string](" + str(gen(n->a[0])) + ")]";
    }
    std::string effect(const NP& e) {
        std::string l = lval(e->a[0]);
        if (e->kind == "incdec") return l + " = [double](" + l + ") " + (e->s == "++" ? "+" : "-") + " 1";
        const std::string& o = e->s;
        E r = gen(e->a[1]);
        if (o == "=") return l + " = " + r.c;
        return l + " = [double](" + l + ") " + o.substr(0, 1) + " " + num(r);
    }
    std::string printfStmt(const NP& n) {
        if (n->a[0]->kind != "str") throw std::runtime_error("printf needs a literal format string");
        std::string fmt = unescape(n->a[0]->s);
        if (fmt.empty() || fmt.back() != '\n') throw std::runtime_error("printf without trailing \\n");
        fmt.pop_back();
        std::string out, args;
        size_t idx = 0;
        for (size_t i = 0; i < fmt.size(); ++i) {
            char c = fmt[i];
            if (c == '{') { out += "{{"; continue; }
            if (c == '}') { out += "}}"; continue; }
            if (c != '%') { out += c; continue; }
            if (i + 1 < fmt.size() && fmt[i + 1] == '%') { out += '%'; ++i; continue; }
            size_t j = i + 1;
            std::string flags, width, prec;
            while (j < fmt.size() && (fmt[j] == '-' || fmt[j] == '0' || fmt[j] == '+')) flags += fmt[j++];
            while (j < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[j]))) width += fmt[j++];
            if (j < fmt.size() && fmt[j] == '.') { ++j; prec = "0"; while (j < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[j]))) prec += fmt[j++]; prec = prec.substr(1); }
            if (j >= fmt.size()) throw std::runtime_error("bad printf format");
            char conv = fmt[j];
            if (idx + 1 >= n->a.size()) throw std::runtime_error("printf: too few arguments");
            E a = gen(n->a[idx + 1]);
            std::string argc, spec;
            if (conv == 's') argc = str(a);
            else if (conv == 'd' || conv == 'i') argc = "[long][Math]::Truncate(" + num(a) + ")";
            else if (conv == 'f') { argc = num(a); spec = ":F" + (prec.empty() ? std::string("6") : prec); }
            else throw std::runtime_error(std::string("printf %") + conv + " is not supported");
            std::string w = width.empty() ? "" : "," + std::string(flags.find('-') != std::string::npos ? "-" : "") + width;
            if (flags.find('0') != std::string::npos && flags.find('-') == std::string::npos && !width.empty() && conv != 's') {
                spec = ":" + std::string(conv == 'f' ? "F" + (prec.empty() ? std::string("6") : prec) : std::string(std::stoi(width), '0'));
                if (conv == 'f') spec = ":" + std::string(std::stoi(width) - 1, '0') + "." + std::string(prec.empty() ? 6 : std::stoi(prec), '0');
                w = "";
            }
            out += "{" + std::to_string(idx) + w + spec + "}";
            args += (idx ? ", " : "") + std::string("(") + argc + ")";
            ++idx;
            i = j;
        }
        if (idx + 1 < n->a.size()) throw std::runtime_error("printf: too many arguments");
        return "Write-Output ([string]::Format([cultureinfo]::InvariantCulture, " + sq(out) + (idx ? ", " + args : "") + "))";
    }

    E gen(const NP& n) {
        const std::string& k = n->kind;
        if (k == "num") return {n->s, 'n'};
        if (k == "str") return {dq(unescape(n->s)), 's'};
        if (k == "regex") return {"($_ -cmatch " + sq(n->s) + ")", 'n'};
        if (k == "var") {
            if (n->s == "NF") return {"$__f.Count", 'n'};
            if (n->s == "NR" || n->s == "FNR") return {"$__nr", 'n'};
            return {var(n->s), 'u'};
        }
        if (k == "elem") return {lval(n), 'u'};
        if (k == "field") {
            const NP& a = n->a[0];
            if (a->kind == "num") {
                int i = std::atoi(a->s.c_str());
                return {i == 0 ? "$_" : "$__f[" + std::to_string(i - 1) + "]", 'u'};
            }
            if (a->kind == "var" && a->s == "NF") return {"$__f[-1]", 'u'};
            return {"$__f[" + num(gen(a)) + " - 1]", 'u'};
        }
        if (k == "bin") return {"(" + num(gen(n->a[0])) + " " + n->s + " " + num(gen(n->a[1])) + ")", 'n'};
        if (k == "neg") return {"(-" + num(gen(n->a[0])) + ")", 'n'};
        if (k == "not") return {"(-not " + truth(gen(n->a[0])) + ")", 'n'};
        if (k == "concat") return {"(" + str(gen(n->a[0])) + " + " + str(gen(n->a[1])) + ")", 's'};
        if (k == "logic") return {"(" + truth(gen(n->a[0])) + (n->s == "&&" ? " -and " : " -or ") + truth(gen(n->a[1])) + ")", 'n'};
        if (k == "cond") {
            E a = gen(n->a[1]), b = gen(n->a[2]);
            return {"$(if " + std::string("(") + truth(gen(n->a[0])) + ") { " + a.c + " } else { " + b.c + " })", a.t == b.t ? a.t : 'u'};
        }
        if (k == "match") {
            const NP& r = n->a[1];
            std::string re = r->kind == "regex" ? sq(r->s) : r->kind == "str" ? sq(unescape(r->s)) : str(gen(r));
            return {"(" + str(gen(n->a[0])) + (n->s == "~" ? " -cmatch " : " -cnotmatch ") + re + ")", 'n'};
        }
        if (k == "cmp") {
            E a = gen(n->a[0]), b = gen(n->a[1]);
            static const char* ops[][2] = {{"==", "eq"}, {"!=", "ne"}, {"<", "lt"}, {"<=", "le"}, {">", "gt"}, {">=", "ge"}};
            std::string pso;
            for (auto& o : ops) if (n->s == o[0]) pso = o[1];
            bool strCmp = a.t == 's' || b.t == 's';
            bool numCmp = a.t == 'n' || b.t == 'n';
            if (strCmp && !numCmp) {
                if (pso == "eq" || pso == "ne") return {"(" + str(a) + " -c" + pso + " " + str(b) + ")", 'n'};
                return {"([string]::CompareOrdinal(" + str(a) + ", " + str(b) + ") -" + pso + " 0)", 'n'};
            }
            if (!numCmp && (pso == "eq" || pso == "ne")) return {"(" + str(a) + " -c" + pso + " " + str(b) + ")", 'n'};
            return {"(" + num(a) + " -" + pso + " " + num(b) + ")", 'n'};
        }
        if (k == "call") {
            const std::string& f = n->s;
            auto arg = [&](size_t i) { return gen(n->a[i]); };
            if (f == "length") return {n->a.empty() ? "$_.Length" : "(" + str(arg(0)) + ").Length", 'n'};
            if (f == "toupper") return {"(" + str(arg(0)) + ").ToUpper()", 's'};
            if (f == "tolower") return {"(" + str(arg(0)) + ").ToLower()", 's'};
            if (f == "int") return {"[Math]::Truncate(" + num(arg(0)) + ")", 'n'};
            if (f == "sqrt") return {"[Math]::Sqrt(" + num(arg(0)) + ")", 'n'};
            if (f == "index") return {"((" + str(arg(0)) + ").IndexOf(" + str(arg(1)) + ", [StringComparison]::Ordinal) + 1)", 'n'};
            if (f == "substr") {
                if (n->a.size() < 2) throw std::runtime_error("substr needs 2 or 3 arguments");
                std::string s = str(arg(0)), m = "[Math]::Max(" + num(arg(1)) + ", 1)";
                std::string tail = "(" + s + ").Substring([Math]::Min(" + m + " - 1, (" + s + ").Length))";
                if (n->a.size() == 2) return {tail, 's'};
                return {"(" + tail + ").Substring(0, [Math]::Min([Math]::Max(" + num(arg(2)) + ", 0), (" + tail + ").Length))", 's'};
            }
        }
        throw std::runtime_error("expression '" + k + "' is not supported here");
    }
};

inline std::string transpile(const std::string& program, const std::string& fieldSep, bool fsIsDefault,
                             const std::vector<std::pair<std::string, std::string>>& assigns, bool hasInput) {
    Parser ps(lex(program));
    std::vector<Item> items = ps.program();
    Gen g;
    std::string begin, proc, end;
    bool anyMain = false, anyEnd = false;
    for (auto& it : items) {
        if (it.kind == "begin") {
            if (!begin.empty()) begin += "; ";
            begin += g.stmt(it.action);
        } else if (it.kind == "end") {
            anyEnd = true;
            if (!end.empty()) end += "; ";
            end += g.stmt(it.action);
        } else {
            anyMain = true;
            std::string body = it.action ? g.stmt(it.action) : "Write-Output $_";
            std::string one;
            if (it.pattern) {
                Gen g2;
                one = g.stmt(mk("if", "", {it.pattern, it.action ? it.action : mk("print")}));
            } else {
                one = body;
            }
            if (!proc.empty()) proc += "; ";
            proc += one;
        }
    }
    std::string init;
    for (auto& a : ps.arrays) init += g.var(a) + " = @{}; ";
    for (auto& v : ps.vars) {
        if (ps.arrays.count(v)) continue;
        init += g.var(v) + " = $null; ";
    }
    for (auto& a : assigns) init += g.var(a.first) + " = " + sq(a.second) + "; ";
    std::string split = fsIsDefault ? "@($_.Trim() -split '\\s+')" : "@($_ -split " + fieldSep + ")";
    if (!anyMain && !anyEnd) {
        if (hasInput) throw std::runtime_error("BEGIN-only programs take no input");
        return "& { " + init + begin + " }";
    }
    std::string o = "ForEach-Object -Begin { $__nr = 0; " + init + begin + " } -Process { $__nr++; $__f = " + split + "; " + proc + " }";
    if (anyEnd) o += " -End { " + end + " }";
    return o;
}

}
