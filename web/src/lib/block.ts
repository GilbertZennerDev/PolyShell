
interface HeredocMark {
  start: number;
  end: number;
  delim: string;
  quoted: boolean;
  dash: boolean;
}

function splitLines(text: string): string[] {
  return text.replace(/\r/g, "").split("\n");
}

function stripLeadingTabs(s: string): string {
  return s.replace(/^\t+/, "");
}

function findHeredoc(line: string): HeredocMark | null {
  let quote = "";
  for (let i = 0; i < line.length; i++) {
    const c = line[i];
    if (quote) {
      if (c === quote) quote = "";
      continue;
    }
    if (c === '"' || c === "'") {
      quote = c;
      continue;
    }
    if (c === "#" && (i === 0 || /\s/.test(line[i - 1]))) return null;
    if (c !== "<" || line[i + 1] !== "<") continue;
    if (line[i + 2] === "<") {
      i += 2;
      continue;
    }
    let p = i + 2;
    const dash = line[p] === "-";
    if (dash) p++;
    while (line[p] === " ") p++;
    const quoted = line[p] === "'" || line[p] === '"';
    const q = quoted ? line[p++] : "";
    const b = p;
    while (p < line.length && /[A-Za-z0-9_]/.test(line[p])) p++;
    if (p === b) continue;
    const delim = line.slice(b, p);
    if (q && line[p] === q) p++;
    return { start: i, end: p, delim, quoted, dash };
  }
  return null;
}

export function joinBashBlock(text: string): string {
  const lines = splitLines(text);
  let out = "";
  const append = (piece: string) => {
    if (out === "") {
      out = piece;
      return;
    }
    if (out.endsWith("\\")) {
      out = out.slice(0, -1) + " " + piece;
      return;
    }
    let open = false;
    for (const w of ["then", "do", "else", "{", "&&", "||", "|", ";", "("]) {
      if (out.endsWith(w) && (out.length === w.length || w.length === 1 || out[out.length - w.length - 1] === " ")) open = true;
    }
    out += (open ? " " : "; ") + piece;
  };
  for (let li = 0; li < lines.length; li++) {
    const t = lines[li].trim();
    if (t === "" || t[0] === "#") continue;
    const hd = findHeredoc(t);
    if (!hd) {
      append(t);
      continue;
    }
    const body: string[] = [];
    let k = li + 1;
    for (; k < lines.length; k++) {
      const cmp = hd.dash ? stripLeadingTabs(lines[k]) : lines[k];
      if (cmp === hd.delim) break;
      body.push(cmp);
    }
    li = k;
    let args = "";
    for (const l of body) {
      let q: string;
      if (hd.quoted && !l.includes("'")) {
        q = "'" + l + "'";
      } else {
        q = '"';
        for (const c of l) {
          if (c === '"' || c === "`" || (hd.quoted && (c === "$" || c === "\\"))) q += "\\";
          q += c;
        }
        q += '"';
      }
      args += " " + q;
    }
    const cmd = (t.slice(0, hd.start) + " " + t.slice(hd.end)).trim();
    const print = body.length === 0 ? "printf ''" : "printf '%s\\n'" + args;
    let piece: string;
    if (cmd === "cat") piece = print;
    else if (cmd.startsWith("cat >")) piece = print + " " + cmd.slice(3).trim();
    else piece = print + " | " + cmd;
    append(piece);
  }
  return out;
}
