
interface Tok {
  k: "Num" | "Str" | "Ident" | "Regex" | "Op" | "Newline" | "End";
  s: string;
}

const isDig = (c: string | undefined) => c !== undefined && c >= "0" && c <= "9";
const isAlpha = (c: string | undefined) => c !== undefined && /[A-Za-z_]/.test(c);
const isAlnum = (c: string | undefined) => c !== undefined && /[A-Za-z0-9_]/.test(c);

const TWO = ["&&", "||", "==", "!=", "<=", ">=", "+=", "-=", "*=", "/=", "%=", "++", "--", "!~", ">>"];

function lex(p: string): Tok[] {
  const t: Tok[] = [];
  let i = 0;
  const prevOperand = () => {
    if (t.length === 0) return false;
    const l = t[t.length - 1];
    return l.k === "Num" || l.k === "Str" || l.k === "Ident" || (l.k === "Op" && (l.s === ")" || l.s === "]"));
  };
  while (i < p.length) {
    const c = p[i];
    if (c === " " || c === "\t" || c === "\r") { i++; continue; }
    if (c === "\\" && p[i + 1] === "\n") { i += 2; continue; }
    if (c === "#") { while (i < p.length && p[i] !== "\n") i++; continue; }
    if (c === "\n") { t.push({ k: "Newline", s: "\n" }); i++; continue; }
    if (isDig(c) || (c === "." && isDig(p[i + 1]))) {
      let j = i;
      while (j < p.length && (isDig(p[j]) || p[j] === ".")) j++;
      t.push({ k: "Num", s: p.slice(i, j) });
      i = j;
      continue;
    }
    if (isAlpha(c)) {
      let j = i;
      while (j < p.length && isAlnum(p[j])) j++;
      t.push({ k: "Ident", s: p.slice(i, j) });
      i = j;
      continue;
    }
    if (c === '"') {
      let raw = "";
      let j = i + 1;
      for (; j < p.length && p[j] !== '"'; j++) {
        if (p[j] === "\\" && j + 1 < p.length) { raw += p[j]; raw += p[++j]; }
        else raw += p[j];
      }
      if (j >= p.length) throw new Error("unterminated string");
      t.push({ k: "Str", s: raw });
      i = j + 1;
      continue;
    }
    if (c === "/" && !prevOperand()) {
      let raw = "";
      let j = i + 1;
      for (; j < p.length && p[j] !== "/"; j++) {
        if (p[j] === "\\" && j + 1 < p.length && p[j + 1] === "/") { raw += "/"; j++; }
        else if (p[j] === "\\" && j + 1 < p.length) { raw += p[j]; raw += p[++j]; }
        else raw += p[j];
      }
      if (j >= p.length) throw new Error("unterminated regex");
      t.push({ k: "Regex", s: raw });
      i = j + 1;
      continue;
    }
    const two = TWO.find((o) => p.startsWith(o, i));
    if (two) { t.push({ k: "Op", s: two }); i += 2; continue; }
    t.push({ k: "Op", s: c });
    i++;
  }
  t.push({ k: "End", s: "" });
  return t;
}

interface Node {
  kind: string;
  s: string;
  a: Node[];
}
const mk = (kind: string, s = "", a: Node[] = []): Node => ({ kind, s, a });

interface Item {
  kind: "begin" | "end" | "main";
  pattern?: Node;
  action?: Node;
}

const KNOWN_FUNCS = new Set(["length", "substr", "index", "toupper", "tolower", "int", "sqrt"]);

class Parser {
  arrays = new Set<string>();
  vars = new Set<string>();
  private p = 0;
  constructor(private t: Tok[]) {}

  program(): Item[] {
    const items: Item[] = [];
    for (;;) {
      this.skipSeps();
      if (this.peek().k === "End") break;
      const it: Item = { kind: "main" };
      if (this.isIdent("BEGIN")) { this.p++; it.kind = "begin"; it.action = this.block(); }
      else if (this.isIdent("END")) { this.p++; it.kind = "end"; it.action = this.block(); }
      else {
        if (!this.isOp("{")) it.pattern = this.expr(false);
        if (this.isOp("{")) it.action = this.block();
      }
      items.push(it);
    }
    return items;
  }

  private peek(): Tok { return this.t[this.p]; }
  private isOp(o: string) { return this.peek().k === "Op" && this.peek().s === o; }
  private isIdent(o: string) { return this.peek().k === "Ident" && this.peek().s === o; }
  private expectOp(o: string) {
    if (!this.isOp(o)) throw new Error(`expected '${o}'`);
    this.p++;
  }
  private skipNl() { while (this.peek().k === "Newline") this.p++; }
  private skipSeps() { while (this.peek().k === "Newline" || this.isOp(";")) this.p++; }

  private block(): Node {
    this.skipNl();
    this.expectOp("{");
    const st: Node[] = [];
    for (;;) {
      this.skipSeps();
      if (this.isOp("}")) { this.p++; break; }
      if (this.peek().k === "End") throw new Error("missing '}'");
      st.push(this.stmt());
    }
    return mk("block", "", st);
  }

  private atStmtEnd() {
    return this.peek().k === "Newline" || this.peek().k === "End" || this.isOp(";") || this.isOp("}");
  }

  private simpleOrBlock(): Node {
    this.skipNl();
    if (this.isOp("{")) return this.block();
    return this.stmt();
  }

  private stmt(): Node {
    if (this.isOp("{")) return this.block();
    if (this.peek().k === "Ident") {
      const w = this.peek().s;
      if (w === "print" || w === "printf") {
        this.p++;
        const args: Node[] = [];
        if (!this.atStmtEnd() && !this.isOp(">") && !this.isOp(">>") && !this.isOp("|")) {
          args.push(this.expr(true));
          while (this.isOp(",")) { this.p++; this.skipNl(); args.push(this.expr(true)); }
        }
        if (this.isOp(">") || this.isOp(">>") || this.isOp("|")) throw new Error("output redirection in print");
        if (w === "printf" && args.length === 0) throw new Error("printf without format");
        return mk(w, "", args);
      }
      if (w === "next") { this.p++; return mk("next"); }
      if (["exit", "getline", "delete", "function", "return", "do"].includes(w)) throw new Error(`'${w}' is not supported`);
      if (w === "if") {
        this.p++;
        this.expectOp("(");
        const c = this.expr(false);
        this.expectOp(")");
        const th = this.simpleOrBlock();
        const save = this.p;
        this.skipSeps();
        if (this.isIdent("else")) {
          this.p++;
          const el = this.simpleOrBlock();
          return mk("if", "", [c, th, el]);
        }
        this.p = save;
        return mk("if", "", [c, th]);
      }
      if (w === "while") {
        this.p++;
        this.expectOp("(");
        const c = this.expr(false);
        this.expectOp(")");
        return mk("while", "", [c, this.simpleOrBlock()]);
      }
      if (w === "for") {
        this.p++;
        this.expectOp("(");
        const t = this.t;
        const p = this.p;
        if (t[p].k === "Ident" && t[p + 1].k === "Ident" && t[p + 1].s === "in" && t[p + 2].k === "Ident" && t[p + 3].k === "Op" && t[p + 3].s === ")") {
          const k = t[p].s;
          const arr = t[p + 2].s;
          this.p += 4;
          this.arrays.add(arr);
          this.vars.add(k);
          return mk("forin", k + " " + arr, [this.simpleOrBlock()]);
        }
        const init = this.stmt();
        this.expectOp(";");
        const c = this.expr(false);
        this.expectOp(";");
        const inc = this.stmt();
        this.expectOp(")");
        return mk("for", "", [init, c, inc, this.simpleOrBlock()]);
      }
    }
    const e = this.expr(false);
    if (e.kind !== "assign" && e.kind !== "incdec") throw new Error("expression statement without effect");
    return mk("expr", "", [e]);
  }

  private expr(noGt: boolean): Node { return this.ternary(noGt); }

  private ternary(noGt: boolean): Node {
    const c = this.orExpr(noGt);
    if (this.isOp("?")) {
      this.p++;
      const a = this.ternary(noGt);
      this.expectOp(":");
      const b = this.ternary(noGt);
      return mk("cond", "", [c, a, b]);
    }
    if (this.peek().k === "Op") {
      const o = this.peek().s;
      if (["=", "+=", "-=", "*=", "/=", "%="].includes(o)) {
        if (c.kind !== "var" && c.kind !== "elem") throw new Error("assignment target not supported");
        this.p++;
        const r = this.ternary(noGt);
        return mk("assign", o, [c, r]);
      }
    }
    return c;
  }

  private orExpr(g: boolean): Node {
    let l = this.andExpr(g);
    while (this.isOp("||")) { this.p++; this.skipNl(); l = mk("logic", "||", [l, this.andExpr(g)]); }
    return l;
  }
  private andExpr(g: boolean): Node {
    let l = this.matchExpr(g);
    while (this.isOp("&&")) { this.p++; this.skipNl(); l = mk("logic", "&&", [l, this.matchExpr(g)]); }
    return l;
  }
  private matchExpr(g: boolean): Node {
    let l = this.cmpExpr(g);
    while (this.isOp("~") || this.isOp("!~")) {
      const o = this.peek().s;
      this.p++;
      l = mk("match", o, [l, this.cmpExpr(g)]);
    }
    return l;
  }
  private cmpExpr(g: boolean): Node {
    const l = this.concat();
    if (this.peek().k === "Op") {
      const o = this.peek().s;
      if (o === "==" || o === "!=" || o === "<" || o === "<=" || o === ">=" || (o === ">" && !g)) {
        this.p++;
        return mk("cmp", o, [l, this.concat()]);
      }
    }
    return l;
  }
  private startsOperand(): boolean {
    const k = this.peek();
    if (k.k === "Num" || k.k === "Str" || k.k === "Regex") return true;
    if (k.k === "Ident") return k.s !== "in" && k.s !== "else";
    if (k.k === "Op") return k.s === "$" || k.s === "(";
    return false;
  }
  private concat(): Node {
    let l = this.additive();
    while (this.startsOperand()) l = mk("concat", "", [l, this.additive()]);
    return l;
  }
  private additive(): Node {
    let l = this.term();
    while (this.isOp("+") || this.isOp("-")) {
      const o = this.peek().s;
      this.p++;
      l = mk("bin", o, [l, this.term()]);
    }
    return l;
  }
  private term(): Node {
    let l = this.unary();
    while (this.isOp("*") || this.isOp("/") || this.isOp("%")) {
      const o = this.peek().s;
      this.p++;
      l = mk("bin", o, [l, this.unary()]);
    }
    return l;
  }
  private unary(): Node {
    if (this.isOp("!")) { this.p++; return mk("not", "", [this.unary()]); }
    if (this.isOp("-")) { this.p++; return mk("neg", "", [this.unary()]); }
    if (this.isOp("+")) { this.p++; return this.unary(); }
    return this.postfix();
  }
  private postfix(): Node {
    const e = this.primary();
    if ((this.isOp("++") || this.isOp("--")) && (e.kind === "var" || e.kind === "elem")) {
      const o = this.peek().s;
      this.p++;
      return mk("incdec", o, [e]);
    }
    return e;
  }
  private primary(): Node {
    const k = this.peek();
    if (k.k === "Num") { this.p++; return mk("num", k.s); }
    if (k.k === "Str") { this.p++; return mk("str", k.s); }
    if (k.k === "Regex") { this.p++; return mk("regex", k.s); }
    if (this.isOp("$")) {
      this.p++;
      if (this.isOp("-") || this.isOp("!") || this.isOp("+")) throw new Error("unsupported field index");
      return mk("field", "", [this.primary()]);
    }
    if (this.isOp("(")) {
      this.p++;
      const e = this.expr(false);
      this.expectOp(")");
      return e;
    }
    if (k.k === "Ident") {
      this.p++;
      if (this.isOp("(")) {
        this.p++;
        const args: Node[] = [];
        if (!this.isOp(")")) {
          args.push(this.expr(false));
          while (this.isOp(",")) { this.p++; args.push(this.expr(false)); }
        }
        this.expectOp(")");
        if (!KNOWN_FUNCS.has(k.s)) throw new Error(`function '${k.s}' is not supported`);
        return mk("call", k.s, args);
      }
      if (k.s === "length") return mk("call", "length");
      if (this.isOp("[")) {
        this.p++;
        const key = this.expr(false);
        this.expectOp("]");
        this.arrays.add(k.s);
        return mk("elem", k.s, [key]);
      }
      if (k.s === "NF" || k.s === "NR" || k.s === "FNR") return mk("var", k.s);
      if (["FS", "OFS", "ORS", "RS", "FILENAME", "SUBSEP"].includes(k.s)) throw new Error(`built-in variable ${k.s} is not supported`);
      this.vars.add(k.s);
      return mk("var", k.s);
    }
    throw new Error(`unexpected '${k.s === "" ? "end of program" : k.s}'`);
  }
}

interface E {
  c: string;
  t: "n" | "s" | "u";
}

const sq = (s: string) => "'" + s.replace(/'/g, "''") + "'";

function unescape(raw: string): string {
  let o = "";
  for (let i = 0; i < raw.length; i++) {
    if (raw[i] === "\\" && i + 1 < raw.length) {
      const n = raw[++i];
      if (n === "n") o += "\n";
      else if (n === "t") o += "\t";
      else if (n === "r") o += "\r";
      else if (n === "\\") o += "\\";
      else if (n === '"') o += '"';
      else if (n === "/") o += "/";
      else o += "\\" + n;
    } else o += raw[i];
  }
  return o;
}

function dq(s: string): string {
  let o = '"';
  for (const c of s) {
    if (c === '"') o += '`"';
    else if (c === "$") o += "`$";
    else if (c === "`") o += "``";
    else if (c === "\n") o += "`n";
    else if (c === "\t") o += "`t";
    else if (c === "\r") o += "`r";
    else o += c;
  }
  return o + '"';
}

const RESERVED = ["input", "args", "error", "home", "host", "pid", "pwd", "matches", "null", "true", "false", "this", "foreach", "switch", "psitem", "env", "event", "sender", "profile"];

class Gen {
  variable(n: string): string {
    return RESERVED.includes(n.toLowerCase()) ? "$" + n + "_" : "$" + n;
  }

  stmt(n: Node): string {
    const k = n.kind;
    if (k === "block") return n.a.map((s) => this.stmt(s)).join("; ");
    if (k === "next") return "return";
    if (k === "expr") return this.effect(n.a[0]);
    if (k === "print") {
      if (n.a.length === 0) return "Write-Output $_";
      if (n.a.length === 1) return "Write-Output (" + this.str(this.gen(n.a[0])) + ")";
      return "Write-Output (@(" + n.a.map((x) => this.str(this.gen(x))).join(", ") + ") -join ' ')";
    }
    if (k === "printf") return this.printfStmt(n);
    if (k === "if") {
      let o = "if (" + this.truth(this.gen(n.a[0])) + ") { " + this.stmt(n.a[1]) + " }";
      if (n.a.length > 2) o += " else { " + this.stmt(n.a[2]) + " }";
      return o;
    }
    if (k === "while") return "while (" + this.truth(this.gen(n.a[0])) + ") { " + this.stmt(n.a[1]) + " }";
    if (k === "for") return "for (" + this.stmt(n.a[0]) + "; " + this.truth(this.gen(n.a[1])) + "; " + this.stmt(n.a[2]) + ") { " + this.stmt(n.a[3]) + " }";
    if (k === "forin") {
      const sp = n.s.indexOf(" ");
      return "foreach (" + this.variable(n.s.slice(0, sp)) + " in @(" + this.variable(n.s.slice(sp + 1)) + ".Keys)) { " + this.stmt(n.a[0]) + " }";
    }
    throw new Error(`statement '${k}' is not supported`);
  }

  private num(e: E) { return e.t === "n" ? e.c : "[double](" + e.c + ")"; }
  private str(e: E) { return e.t === "s" ? e.c : "[string](" + e.c + ")"; }
  private truth(e: E) {
    if (e.t === "n") return e.c;
    if (e.t === "s") return "(" + e.c + " -ne '')";
    return "([string](" + e.c + ") -notin @('', '0'))";
  }
  private lval(n: Node): string {
    if (n.kind === "var") return this.variable(n.s);
    return this.variable(n.s) + "[[string](" + this.str(this.gen(n.a[0])) + ")]";
  }
  private effect(e: Node): string {
    const l = this.lval(e.a[0]);
    if (e.kind === "incdec") return l + " = [double](" + l + ") " + (e.s === "++" ? "+" : "-") + " 1";
    const r = this.gen(e.a[1]);
    if (e.s === "=") return l + " = " + r.c;
    return l + " = [double](" + l + ") " + e.s[0] + " " + this.num(r);
  }

  private printfStmt(n: Node): string {
    if (n.a[0].kind !== "str") throw new Error("printf needs a literal format string");
    let fmt = unescape(n.a[0].s);
    if (fmt === "" || fmt[fmt.length - 1] !== "\n") throw new Error("printf without trailing \\n");
    fmt = fmt.slice(0, -1);
    let out = "";
    const args: string[] = [];
    let idx = 0;
    for (let i = 0; i < fmt.length; i++) {
      const c = fmt[i];
      if (c === "{") { out += "{{"; continue; }
      if (c === "}") { out += "}}"; continue; }
      if (c !== "%") { out += c; continue; }
      if (fmt[i + 1] === "%") { out += "%"; i++; continue; }
      let j = i + 1;
      let flags = "";
      let width = "";
      let prec = "";
      while (j < fmt.length && (fmt[j] === "-" || fmt[j] === "0" || fmt[j] === "+")) flags += fmt[j++];
      while (j < fmt.length && isDig(fmt[j])) width += fmt[j++];
      if (fmt[j] === ".") { j++; while (j < fmt.length && isDig(fmt[j])) prec += fmt[j++]; }
      if (j >= fmt.length) throw new Error("bad printf format");
      const conv = fmt[j];
      if (idx + 1 >= n.a.length) throw new Error("printf: too few arguments");
      const a = this.gen(n.a[idx + 1]);
      let argc: string;
      let spec = "";
      if (conv === "s") argc = this.str(a);
      else if (conv === "d" || conv === "i") argc = "[long][Math]::Truncate(" + this.num(a) + ")";
      else if (conv === "f") { argc = this.num(a); spec = ":F" + (prec === "" ? "6" : prec); }
      else throw new Error(`printf %${conv} is not supported`);
      let w = width === "" ? "" : "," + (flags.includes("-") ? "-" : "") + width;
      if (flags.includes("0") && !flags.includes("-") && width !== "" && conv !== "s") {
        if (conv === "f") spec = ":" + "0".repeat(parseInt(width, 10) - 1) + "." + "0".repeat(prec === "" ? 6 : parseInt(prec, 10));
        else spec = ":" + "0".repeat(parseInt(width, 10));
        w = "";
      }
      out += "{" + idx + w + spec + "}";
      args.push("(" + argc + ")");
      idx++;
      i = j;
    }
    if (idx + 1 < n.a.length) throw new Error("printf: too many arguments");
    return "Write-Output ([string]::Format([cultureinfo]::InvariantCulture, " + sq(out) + (idx ? ", " + args.join(", ") : "") + "))";
  }

  private gen(n: Node): E {
    const k = n.kind;
    if (k === "num") return { c: n.s, t: "n" };
    if (k === "str") return { c: dq(unescape(n.s)), t: "s" };
    if (k === "regex") return { c: "($_ -cmatch " + sq(n.s) + ")", t: "n" };
    if (k === "var") {
      if (n.s === "NF") return { c: "$__f.Count", t: "n" };
      if (n.s === "NR" || n.s === "FNR") return { c: "$__nr", t: "n" };
      return { c: this.variable(n.s), t: "u" };
    }
    if (k === "elem") return { c: this.lval(n), t: "u" };
    if (k === "field") {
      const a = n.a[0];
      if (a.kind === "num") {
        const i = parseInt(a.s, 10) || 0;
        return { c: i === 0 ? "$_" : "$__f[" + (i - 1) + "]", t: "u" };
      }
      if (a.kind === "var" && a.s === "NF") return { c: "$__f[-1]", t: "u" };
      return { c: "$__f[" + this.num(this.gen(a)) + " - 1]", t: "u" };
    }
    if (k === "bin") return { c: "(" + this.num(this.gen(n.a[0])) + " " + n.s + " " + this.num(this.gen(n.a[1])) + ")", t: "n" };
    if (k === "neg") return { c: "(-" + this.num(this.gen(n.a[0])) + ")", t: "n" };
    if (k === "not") return { c: "(-not " + this.truth(this.gen(n.a[0])) + ")", t: "n" };
    if (k === "concat") return { c: "(" + this.str(this.gen(n.a[0])) + " + " + this.str(this.gen(n.a[1])) + ")", t: "s" };
    if (k === "logic") return { c: "(" + this.truth(this.gen(n.a[0])) + (n.s === "&&" ? " -and " : " -or ") + this.truth(this.gen(n.a[1])) + ")", t: "n" };
    if (k === "cond") {
      const a = this.gen(n.a[1]);
      const b = this.gen(n.a[2]);
      return { c: "$(if (" + this.truth(this.gen(n.a[0])) + ") { " + a.c + " } else { " + b.c + " })", t: a.t === b.t ? a.t : "u" };
    }
    if (k === "match") {
      const r = n.a[1];
      const re = r.kind === "regex" ? sq(r.s) : r.kind === "str" ? sq(unescape(r.s)) : this.str(this.gen(r));
      return { c: "(" + this.str(this.gen(n.a[0])) + (n.s === "~" ? " -cmatch " : " -cnotmatch ") + re + ")", t: "n" };
    }
    if (k === "cmp") {
      const a = this.gen(n.a[0]);
      const b = this.gen(n.a[1]);
      const map: Record<string, string> = { "==": "eq", "!=": "ne", "<": "lt", "<=": "le", ">": "gt", ">=": "ge" };
      const pso = map[n.s];
      const strCmp = a.t === "s" || b.t === "s";
      const numCmp = a.t === "n" || b.t === "n";
      if (strCmp && !numCmp) {
        if (pso === "eq" || pso === "ne") return { c: "(" + this.str(a) + " -c" + pso + " " + this.str(b) + ")", t: "n" };
        return { c: "([string]::CompareOrdinal(" + this.str(a) + ", " + this.str(b) + ") -" + pso + " 0)", t: "n" };
      }
      if (!numCmp && (pso === "eq" || pso === "ne")) return { c: "(" + this.str(a) + " -c" + pso + " " + this.str(b) + ")", t: "n" };
      return { c: "(" + this.num(a) + " -" + pso + " " + this.num(b) + ")", t: "n" };
    }
    if (k === "call") {
      const f = n.s;
      const arg = (i: number) => this.gen(n.a[i]);
      if (f === "length") return { c: n.a.length === 0 ? "$_.Length" : "(" + this.str(arg(0)) + ").Length", t: "n" };
      if (f === "toupper") return { c: "(" + this.str(arg(0)) + ").ToUpper()", t: "s" };
      if (f === "tolower") return { c: "(" + this.str(arg(0)) + ").ToLower()", t: "s" };
      if (f === "int") return { c: "[Math]::Truncate(" + this.num(arg(0)) + ")", t: "n" };
      if (f === "sqrt") return { c: "[Math]::Sqrt(" + this.num(arg(0)) + ")", t: "n" };
      if (f === "index") return { c: "((" + this.str(arg(0)) + ").IndexOf(" + this.str(arg(1)) + ", [StringComparison]::Ordinal) + 1)", t: "n" };
      if (f === "substr") {
        if (n.a.length < 2) throw new Error("substr needs 2 or 3 arguments");
        const s = this.str(arg(0));
        const m = "[Math]::Max(" + this.num(arg(1)) + ", 1)";
        const tail = "(" + s + ").Substring([Math]::Min(" + m + " - 1, (" + s + ").Length))";
        if (n.a.length === 2) return { c: tail, t: "s" };
        return { c: "(" + tail + ").Substring(0, [Math]::Min([Math]::Max(" + this.num(arg(2)) + ", 0), (" + tail + ").Length))", t: "s" };
      }
    }
    throw new Error(`expression '${k}' is not supported here`);
  }

}

export function transpileAwk(
  program: string,
  fieldSep: string,
  fsIsDefault: boolean,
  assigns: Array<[string, string]>,
  hasInput: boolean,
): string {
  const ps = new Parser(lex(program));
  const items = ps.program();
  const g = new Gen();
  let begin = "";
  let proc = "";
  let end = "";
  let anyMain = false;
  let anyEnd = false;
  for (const it of items) {
    if (it.kind === "begin") {
      if (begin) begin += "; ";
      begin += g.stmt(it.action!);
    } else if (it.kind === "end") {
      anyEnd = true;
      if (end) end += "; ";
      end += g.stmt(it.action!);
    } else {
      anyMain = true;
      const one = it.pattern
        ? g.stmt(mk("if", "", [it.pattern, it.action ?? mk("print")]))
        : g.stmt(it.action ?? mk("print"));
      if (proc) proc += "; ";
      proc += one;
    }
  }
  let init = "";
  for (const a of ps.arrays) init += g.variable(a) + " = @{}; ";
  for (const v of ps.vars) {
    if (ps.arrays.has(v)) continue;
    init += g.variable(v) + " = $null; ";
  }
  for (const [k, v] of assigns) init += g.variable(k) + " = " + sq(v) + "; ";
  const split = fsIsDefault ? "@($_.Trim() -split '\\s+')" : "@($_ -split " + fieldSep + ")";
  if (!anyMain && !anyEnd) {
    if (hasInput) throw new Error("BEGIN-only programs take no input");
    return "& { " + init + begin + " }";
  }
  let o = "ForEach-Object -Begin { $__nr = 0; " + init + begin + " } -Process { $__nr++; $__f = " + split + "; " + proc + " }";
  if (anyEnd) o += " -End { " + end + " }";
  return o;
}
