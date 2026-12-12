
import { type Direction, translateSimpleCommand, knownCommands } from "./commands";

export type { Direction };
export { knownCommands };

type TokenType = "Word" | "Pipe" | "And" | "Or" | "Semi" | "RedirOut" | "RedirAppend" | "RedirIn" | "Background";

interface Token {
  type: TokenType;
  text: string;
  start: number;
  end: number;
}

const isDigit = (c: string | undefined) => c !== undefined && c >= "0" && c <= "9";
const isAlpha = (c: string | undefined) => c !== undefined && ((c >= "a" && c <= "z") || (c >= "A" && c <= "Z"));
const isAlnum = (c: string | undefined) => isAlpha(c) || isDigit(c);
const isSpace = (c: string | undefined) => c !== undefined && (c === " " || (c >= "\t" && c <= "\r"));

function tokenize(line: string): Token[] {
  const tokens: Token[] = [];
  let word = "";
  let inWord = false;
  let quote = "";
  let wordStart = 0;

  const flushWord = (endPos: number) => {
    if (inWord) {
      tokens.push({ type: "Word", text: word, start: wordStart, end: endPos });
      word = "";
      inWord = false;
    }
  };

  const emitRedirect = (prefix: string, start: number, gtPos: number): number => {
    let end = gtPos + 1;
    let op = prefix + ">";
    let type: TokenType = "RedirOut";
    if (end < line.length && line[end] === ">") {
      op += ">";
      type = "RedirAppend";
      end++;
    }
    if (end + 1 < line.length && line[end] === "&" && isDigit(line[end + 1])) {
      op += "&" + line[end + 1];
      end += 2;
    }
    tokens.push({ type, text: op, start, end });
    return end - 1;
  };

  for (let i = 0; i < line.length; i++) {
    const c = line[i];

    if (quote !== "") {
      if (c === quote) quote = "";
      else {
        word += quote === "'" && c === "$" ? "\x03" : c;
        inWord = true;
      }
      continue;
    }

    if (!inWord) wordStart = i;

    if (c === "\\" && i + 1 < line.length && ";&|()<>".includes(line[i + 1])) {
      word += line[++i];
      inWord = true;
      continue;
    }

    if (c === "'" || c === '"') {
      quote = c;
      inWord = true;
      continue;
    }

    if ((c === "$" || c === "<") && i + 1 < line.length && line[i + 1] === "(") {
      inWord = true;
      word += c + "(";
      let depth = 1;
      let j = i + 2;
      let innerQuote = "";
      for (; j < line.length && depth > 0; j++) {
        const cj = line[j];
        if (innerQuote !== "") {
          word += cj;
          if (cj === innerQuote) innerQuote = "";
          continue;
        }
        if (cj === "'" || cj === '"') {
          innerQuote = cj;
          word += cj;
          continue;
        }
        if (cj === "(") depth++;
        if (cj === ")") depth--;
        word += cj;
      }
      i = j - 1;
      continue;
    }

    if (c === "`") {
      inWord = true;
      word += "`";
      let j = i + 1;
      for (; j < line.length && line[j] !== "`"; j++) word += line[j];
      if (j < line.length) {
        word += "`";
        j++;
      }
      i = j - 1;
      continue;
    }

    if (isSpace(c)) {
      flushWord(i);
      continue;
    }

    if (c === "|") {
      flushWord(i);
      if (i + 1 < line.length && line[i + 1] === "|") {
        tokens.push({ type: "Or", text: "||", start: i, end: i + 2 });
        i++;
      } else tokens.push({ type: "Pipe", text: "|", start: i, end: i + 1 });
      continue;
    }

    if (c === "&" && i + 1 < line.length && line[i + 1] === ">") {
      flushWord(i);
      i = emitRedirect("&", i, i + 1);
      continue;
    }

    if (c === "&") {
      flushWord(i);
      if (i + 1 < line.length && line[i + 1] === "&") {
        tokens.push({ type: "And", text: "&&", start: i, end: i + 2 });
        i++;
      } else tokens.push({ type: "Background", text: "&", start: i, end: i + 1 });
      continue;
    }

    if (c === ";") {
      flushWord(i);
      tokens.push({ type: "Semi", text: ";", start: i, end: i + 1 });
      continue;
    }

    if (c === ">") {
      let prefix = "";
      let start = i;
      if (inWord && wordStart + word.length === i && (word === "1" || word === "2" || word === "*")) {
        prefix = word;
        start = wordStart;
        word = "";
        inWord = false;
      } else flushWord(i);
      i = emitRedirect(prefix, start, i);
      continue;
    }

    if (c === "<") {
      flushWord(i);
      tokens.push({ type: "RedirIn", text: "<", start: i, end: i + 1 });
      continue;
    }

    word += c;
    inWord = true;
  }
  flushWord(line.length);
  return tokens;
}

function globToRegex(g: string, lazy: boolean): string {
  let out = "";
  for (const c of g) {
    if (c === "*") out += lazy ? ".*?" : ".*";
    else if (c === "?") out += ".";
    else if (".+()[]{}^$|\\".includes(c)) out += "\\" + c;
    else if (c === "'") out += "''";
    else out += c;
  }
  return out;
}

function psSingle(s: string): string {
  return "'" + s.replace(/'/g, "''") + "'";
}

function paramExpansion(name: string, op: string): string {
  const v = "$env:" + name;
  if (op.startsWith(":-") || (op.startsWith("-") && !op.startsWith("--"))) {
    const d = op.slice(op[0] === ":" ? 2 : 1);
    const quoted = d.includes("$") ? '"' + d + '"' : psSingle(d);
    return "$(if (" + v + ") { " + v + " } else { " + quoted + " })";
  }
  if (op.startsWith("%%")) return "$(" + v + " -replace '^(.*?)" + globToRegex(op.slice(2), false) + "$','$1')";
  if (op.startsWith("%")) return "$(" + v + " -replace '^(.*)" + globToRegex(op.slice(1), false) + "$','$1')";
  if (op.startsWith("##")) return "$(" + v + " -replace '^" + globToRegex(op.slice(2), false) + "(.*)$','$1')";
  if (op.startsWith("#")) return "$(" + v + " -replace '^" + globToRegex(op.slice(1), true) + "(.*)$','$1')";
  if (op.startsWith("/")) {
    const all = op.startsWith("//");
    const rest = op.slice(all ? 2 : 1);
    const sl = rest.indexOf("/");
    const from = sl < 0 ? rest : rest.slice(0, sl);
    const to = sl < 0 ? "" : rest.slice(sl + 1);
    if (all) return "$(" + v + ".Replace(" + psSingle(from) + ", " + psSingle(to) + "))";
    return "$(([regex]" + psSingle("(?s)" + globToRegex(from, true)) + ").Replace(" + v + ", " + psSingle(to) + ", 1))";
  }
  return "";
}

function expandBashEnvVars(word: string): string {
  let result = "";
  let wrapEnd = 0;
  for (let i = 0; i < word.length; i++) {
    if (word[i] === "\x03") {
      result += "$";
      continue;
    }
    if (word[i] === "$" && i + 1 < word.length && isDigit(word[i + 1]) && word[i + 1] !== "0") {
      const n = word.charCodeAt(i + 1) - 48;
      result += "$($args[" + (n - 1) + "])";
      i++;
      continue;
    }
    if (word[i] === "$" && i + 1 < word.length && (word[i + 1] === "@" || word[i + 1] === "*")) {
      result += "$($args -join ' ')";
      i++;
      continue;
    }
    if (word[i] === "$" && i + 1 < word.length && word[i + 1] === "#") {
      result += "$($args.Count)";
      i++;
      continue;
    }
    if (word[i] === "$" && i + 1 < word.length && (isAlpha(word[i + 1]) || word[i + 1] === "{")) {
      let start = i + 1;
      const braced = word[start] === "{";
      if (braced) start++;
      let j = start;
      while (j < word.length && (isAlnum(word[j]) || word[j] === "_")) j++;
      const name = word.slice(start, j);
      if (braced) {
        const close = word.indexOf("}", start);
        let expr = "";
        if (name === "" && word[start] === "#" && close >= 0) {
          const n2 = word.slice(start + 1, close);
          if (/^[A-Za-z0-9_]+$/.test(n2)) expr = "$($env:" + n2 + ".Length)";
        } else if (name !== "" && j < word.length && word[j] !== "}" && close >= 0) {
          expr = paramExpansion(name, word.slice(j, close));
        }
        if (expr !== "") {
          if (result === "" && wrapEnd === 0) wrapEnd = expr.length;
          result += expr;
          i = close;
          continue;
        }
      }
      if (name !== "") {
        result += "$env:" + name;
        i = braced && j < word.length && word[j] === "}" ? j : j - 1;
        continue;
      }
    }
    result += word[i];
  }
  if (wrapEnd > 0 && result.length > wrapEnd) result = '$("' + result + '")';
  return result;
}

function expandPowerShellEnvVars(word: string): string {
  const prefix = "$env:";
  let result = "";
  for (let i = 0; i < word.length; ) {
    if (word[i] === "\x03") {
      result += "$";
      i++;
      continue;
    }
    if (word.startsWith(prefix, i)) {
      let j = i + prefix.length;
      const start = j;
      while (j < word.length && (isAlnum(word[j]) || word[j] === "_")) j++;
      const name = word.slice(start, j);
      if (name !== "") {
        result += "$" + name;
        i = j;
        continue;
      }
    }
    result += word[i];
    i++;
  }
  return result;
}

const expandEnvVars = (word: string, dir: Direction) =>
  dir === "bashToPs" ? expandBashEnvVars(word) : expandPowerShellEnvVars(word);

function translateArithmetic(expr: string): string {
  let result = "";
  let i = 0;
  while (i < expr.length) {
    if (expr[i] === "$" && i + 1 < expr.length && (isAlpha(expr[i + 1]) || expr[i + 1] === "_")) i++;
    if (isAlpha(expr[i]) || expr[i] === "_") {
      const start = i;
      while (i < expr.length && (isAlnum(expr[i]) || expr[i] === "_")) i++;
      result += "[int]$env:" + expr.slice(start, i);
      continue;
    }
    result += expr[i];
    i++;
  }
  return result;
}

function expandCommandSubstitution(word: string, dir: Direction, pieces: string[]): string {
  let result = "";
  let i = 0;
  while (i < word.length) {
    const isProcSubst = word[i] === "<" && i + 1 < word.length && word[i + 1] === "(" && dir === "bashToPs";
    const isDollarParen = isProcSubst || (word[i] === "$" && i + 1 < word.length && word[i + 1] === "(");
    const isBacktick = word[i] === "`" && dir === "bashToPs";
    if (!isDollarParen && !isBacktick) {
      result += word[i];
      i++;
      continue;
    }

    let inner = "";
    let j: number;
    if (isDollarParen) {
      let depth = 1;
      let innerQuote = "";
      j = i + 2;
      for (; j < word.length && depth > 0; j++) {
        const c = word[j];
        if (innerQuote !== "") {
          inner += c;
          if (c === innerQuote) innerQuote = "";
          continue;
        }
        if (c === "'" || c === '"') {
          innerQuote = c;
          inner += c;
          continue;
        }
        if (c === "(") {
          depth++;
          inner += c;
          continue;
        }
        if (c === ")") {
          depth--;
          if (depth === 0) break;
          inner += c;
          continue;
        }
        inner += c;
      }
      i = j < word.length ? j + 1 : j;
    } else {
      j = i + 1;
      for (; j < word.length && word[j] !== "`"; j++) inner += word[j];
      i = j < word.length ? j + 1 : j;
    }

    let isArith = false;
    if (isDollarParen && inner.length >= 2 && inner[0] === "(" && inner[inner.length - 1] === ")") {
      let d = 0;
      isArith = true;
      for (let k = 0; k < inner.length; k++) {
        if (inner[k] === "(") d++;
        else if (inner[k] === ")") {
          d--;
          if (d === 0 && k !== inner.length - 1) {
            isArith = false;
            break;
          }
        }
      }
    }

    const replacement = isProcSubst
      ? "$($__t = New-TemporaryFile; " + translateLine(inner, dir) + " | Set-Content $__t; $__t.FullName)"
      : isArith
        ? "$(" + translateArithmetic(inner.slice(1, inner.length - 1)) + ")"
        : "$(" + translateLine(inner, dir) + ")";
    pieces.push(replacement);
    result += "\x01" + (pieces.length - 1) + "\x02";
  }
  return result;
}

function restorePlaceholders(word: string, pieces: string[]): string {
  let result = "";
  for (let i = 0; i < word.length; i++) {
    if (word[i] === "\x01") {
      let j = i + 1;
      let idxStr = "";
      while (j < word.length && word[j] !== "\x02") {
        idxStr += word[j];
        j++;
      }
      const m = /^\s*[+-]?\d+/.exec(idxStr);
      const idx = m ? parseInt(m[0], 10) : 0;
      if (idx >= 0 && idx < pieces.length) result += pieces[idx];
      i = j;
    } else result += word[i];
  }
  return result;
}

interface Stage {
  words: string[];
  redirectOp: string;
  redirectTarget: string;
  outRedirects: [string, string][];
}
const newStage = (): Stage => ({ words: [], redirectOp: "", redirectTarget: "", outRedirects: [] });

function renderRedirect(op: string, target: string, dir: Direction): string {
  const dup = op.length >= 2 && op[op.length - 2] === "&" && isDigit(op[op.length - 1]);
  if (dir === "bashToPs") {
    let o = op;
    if (o.length > 1 && o[0] === "&" && o[1] === ">") o = "*" + o.slice(1);
    if (dup) return o;
    if (target === "/dev/null") return o + " $null";
    const quoted = target !== "" && (target[0] === '"' || target[0] === "'");
    if (!quoted && /[$ ]/.test(target)) return o + ` "${target}"`;
    return o + " " + target;
  }
  if (dup) return op[0] === "*" ? "2" + op.slice(1) : op;
  const t = target === "$null" ? "/dev/null" : target;
  if (op[0] === "*") return (op === "*>>" ? ">>" : ">") + " " + t + " 2>&1";
  return op + " " + t;
}

function tryTranslateEnvAssignment(stage: Stage): string {
  if (stage.words.length < 3) return "";
  const lhs = stage.words[0];
  if (lhs.length < 2 || lhs[0] !== "$") return "";
  if (stage.words[1] !== "=") return "";
  let out = "export " + lhs.slice(1) + "=" + stage.words[2];
  for (let i = 3; i < stage.words.length; i++) out += " " + stage.words[i];
  return out;
}

function tryTranslateBashAssignment(stage: Stage): string {
  if (stage.words.length === 0) return "";
  const first = stage.words[0];
  const eq = first.indexOf("=");
  if (eq < 0 || eq === 0) return "";
  if (!isAlpha(first[0]) && first[0] !== "_") return "";
  for (let i = 1; i < eq; i++) {
    const c = first[i];
    if (!(isAlnum(c) || c === "_")) return "";
  }
  let out = "$env:" + first.slice(0, eq) + " = " + psQuoteAlways(first.slice(eq + 1));
  for (let i = 1; i < stage.words.length; i++) out += " " + psQuoteAlways(stage.words[i]);
  return out;
}

function psQuoteAlways(value: string): string {
  return `"${value.replace(/"/g, '""')}"`;
}

function translateStage(stage: Stage, dir: Direction): string {
  if (stage.words.length === 0) return "";

  let translated = dir === "psToBash" ? tryTranslateEnvAssignment(stage) : tryTranslateBashAssignment(stage);
  if (translated === "") {
    const name = stage.words[0];
    translated = translateSimpleCommand(name, stage.words.slice(1), dir);
    if (dir === "bashToPs" && (name === "test" || name === "[") && translated !== "" && translated[0] === "(") {
      translated = `Get-Item -LiteralPath (${translated} ? "." : "::none") -ErrorAction SilentlyContinue | Out-Null`;
    }
  }

  if (stage.redirectOp === "<") {
    const catCmd = dir === "bashToPs" ? "Get-Content " + stage.redirectTarget : "cat " + stage.redirectTarget;
    translated = catCmd + " | " + translated;
  }
  for (const [op, target] of stage.outRedirects) translated += " " + renderRedirect(op, target, dir);
  return translated;
}

function expandWord(text: string, dir: Direction): string {
  const subs: string[] = [];
  const withPlaceholders = expandCommandSubstitution(text, dir, subs);
  const expanded = expandEnvVars(withPlaceholders, dir);
  return subs.length === 0 ? expanded : restorePlaceholders(expanded, subs);
}

function translateSegment(tokens: Token[], dir: Direction): string {
  const stages: Stage[] = [];
  let current = newStage();

  let i = 0;
  while (i < tokens.length) {
    const t = tokens[i];
    if (t.type === "Word") {
      current.words.push(expandWord(t.text, dir));
      i++;
    } else if (t.type === "Pipe") {
      stages.push(current);
      current = newStage();
      i++;
    } else if (t.type === "RedirOut" || t.type === "RedirAppend" || t.type === "RedirIn") {
      const isDup = t.text.length >= 2 && t.text[t.text.length - 2] === "&" && isDigit(t.text[t.text.length - 1]);
      const hasTarget = !isDup && i + 1 < tokens.length && tokens[i + 1].type === "Word";
      const target = hasTarget ? expandEnvVars(tokens[i + 1].text, dir) : "";
      if (t.type === "RedirIn") {
        current.redirectOp = t.text;
        current.redirectTarget = target;
      } else current.outRedirects.push([t.text, target]);
      i += hasTarget ? 2 : 1;
    } else i++;
  }
  stages.push(current);
  return stages.map((s) => translateStage(s, dir)).join(" | ");
}

const trim = (s: string) => s.replace(/^[ \t]+|[ \t]+$/g, "");

function sliceTokens(line: string, tokens: Token[], from: number, to: number): string {
  if (from >= tokens.length || to > tokens.length || from >= to) return "";
  const startPos = tokens[from].start;
  const endPos = to < tokens.length ? tokens[to].start : line.length;
  if (endPos < startPos) return "";
  return trim(line.slice(startPos, endPos));
}

const NPOS = -1;

function findKeywordAfterSemi(tokens: Token[], from: number, targets: string[]): number {
  let depth = 0;
  for (let i = from; i < tokens.length; i++) {
    if (tokens[i].type !== "Word") continue;
    const w = tokens[i].text;
    const precededBySemi = i > 0 && tokens[i - 1].type === "Semi";
    if (depth === 0 && precededBySemi && targets.includes(w)) return i - 1;
    if (w === "for" || w === "while" || w === "until" || w === "if") depth++;
    else if ((w === "done" || w === "fi") && depth > 0) depth--;
  }
  return NPOS;
}

const containsGlobChar = (s: string) => /[*?[]/.test(s);

function parseBraceRange(s: string): [number, number] | null {
  if (s.length < 5 || s[0] !== "{" || s[s.length - 1] !== "}") return null;
  const dd = s.indexOf("..");
  if (dd < 0) return null;
  const loStr = s.slice(1, dd);
  const hiStr = s.slice(dd + 2, s.length - 1);
  if (loStr === "" || hiStr === "") return null;
  const num = /^\s*[+-]?\d+$/;
  if (!num.test(loStr) || !num.test(hiStr)) return null;
  return [parseInt(loStr, 10), parseInt(hiStr, 10)];
}

function translateWordList(text: string, dir: Direction): string[] {
  return tokenize(text)
    .filter((t) => t.type === "Word")
    .map((t) => expandWord(t.text, dir));
}

function translateForList(listText: string, dir: Direction): string {
  const items = translateWordList(listText, dir);
  if (items.length === 1) {
    const r = parseBraceRange(items[0]);
    if (r) return `(${r[0]}..${r[1]})`;
    if (containsGlobChar(items[0]))
      return `(Get-ChildItem ${psQuoteAlways(items[0])} | ForEach-Object { $_.FullName.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/' })`;
  }
  return "@(" + items.map(psQuoteAlways).join(",") + ")";
}

function translateCondition(text: string, dir: Direction): string {
  const t = trim(text);
  const tokens = tokenize(t);
  if (tokens.length > 0 && tokens[0].type === "Word" && (tokens[0].text === "[" || tokens[0].text === "test")) {
    const args: string[] = [];
    for (let i = 1; i < tokens.length; i++) if (tokens[i].type === "Word") args.push(expandEnvVars(tokens[i].text, dir));
    return translateSimpleCommand(tokens[0].text, args, dir);
  }
  if (t === "true") return "$true";
  if (t === "false") return "$false";
  return "(" + translateLine(t, dir) + ")";
}

function parseIfChain(line: string, tokens: Token[], ifIdx: number, dir: Direction, end: { idx: number }): string {
  const condStart = ifIdx + 1;
  const thenSemi = findKeywordAfterSemi(tokens, condStart, ["then"]);
  if (thenSemi === NPOS) {
    end.idx = tokens.length;
    return "";
  }
  const condExpr = translateCondition(sliceTokens(line, tokens, condStart, thenSemi), dir);

  const bodyStart = thenSemi + 2;
  const branchSemi = findKeywordAfterSemi(tokens, bodyStart, ["else", "elif", "fi"]);
  if (branchSemi === NPOS) {
    end.idx = tokens.length;
    return "";
  }
  const thenBody = translateLine(sliceTokens(line, tokens, bodyStart, branchSemi), dir);

  const kwIdx = branchSemi + 1;
  const kw = tokens[kwIdx].text;
  let out = `if (${condExpr}) { ${thenBody} }`;
  if (kw === "fi") {
    end.idx = kwIdx;
  } else if (kw === "else") {
    const fiSemi = findKeywordAfterSemi(tokens, kwIdx + 1, ["fi"]);
    if (fiSemi === NPOS) {
      end.idx = tokens.length;
      return "";
    }
    out += ` else { ${translateLine(sliceTokens(line, tokens, kwIdx + 1, fiSemi), dir)} }`;
    end.idx = fiSemi + 1;
  } else {
    const nestedEnd = { idx: 0 };
    const nested = parseIfChain(line, tokens, kwIdx, dir, nestedEnd);
    if (nested === "") {
      end.idx = tokens.length;
      return "";
    }
    out += ` else { ${nested} }`;
    end.idx = nestedEnd.idx;
  }
  return out;
}

function translateRemainder(line: string, tokens: Token[], closeIdx: number, dir: Direction): string {
  if (closeIdx + 1 >= tokens.length) return "";
  let remStart = closeIdx + 1;
  let op = ";";
  if (tokens[remStart].type === "Semi") {
    op = ";";
    remStart++;
  } else if (tokens[remStart].type === "And") {
    op = "&&";
    remStart++;
  } else if (tokens[remStart].type === "Or") {
    op = "||";
    remStart++;
  }
  if (remStart >= tokens.length) return "";
  return ` ${op} ${translateLine(line.slice(tokens[remStart].start), dir)}`;
}

function tryTranslateCompound(line: string, dir: Direction): string {
  if (dir !== "bashToPs") return "";
  const tokens = tokenize(line);
  if (tokens.length === 0 || tokens[0].type !== "Word") return "";
  const kw = tokens[0].text;

  if (kw === "for") {
    if (tokens.length < 3 || tokens[1].type !== "Word" || tokens[2].type !== "Word" || tokens[2].text !== "in") return "";
    const v = tokens[1].text;
    const doSemi = findKeywordAfterSemi(tokens, 3, ["do"]);
    if (doSemi === NPOS) return "";
    const listExpr = translateForList(sliceTokens(line, tokens, 3, doSemi), dir);
    const bodyStart = doSemi + 2;
    const doneSemi = findKeywordAfterSemi(tokens, bodyStart, ["done"]);
    if (doneSemi === NPOS) return "";
    const body = translateLine(sliceTokens(line, tokens, bodyStart, doneSemi), dir);
    return `foreach ($__${v} in ${listExpr}) { $env:${v} = $__${v}; ${body} }` + translateRemainder(line, tokens, doneSemi + 1, dir);
  }

  if (kw === "while" || kw === "until") {
    const doSemi = findKeywordAfterSemi(tokens, 1, ["do"]);
    if (doSemi === NPOS) return "";
    let cond = translateCondition(sliceTokens(line, tokens, 1, doSemi), dir);
    if (kw === "until") cond = `-not (${cond})`;
    const bodyStart = doSemi + 2;
    const doneSemi = findKeywordAfterSemi(tokens, bodyStart, ["done"]);
    if (doneSemi === NPOS) return "";
    const body = translateLine(sliceTokens(line, tokens, bodyStart, doneSemi), dir);
    return `while (${cond}) { ${body} }` + translateRemainder(line, tokens, doneSemi + 1, dir);
  }

  if (kw === "if") {
    const end = { idx: 0 };
    const translated = parseIfChain(line, tokens, 0, dir, end);
    if (translated === "") return "";
    return translated + translateRemainder(line, tokens, end.idx, dir);
  }
  return "";
}

function tryTranslateReadLoop(compound: string, dir: Direction): string {
  if (dir !== "bashToPs") return "";
  const tokens = tokenize(compound);
  if (tokens.length < 4 || tokens[1].type !== "Word" || tokens[1].text !== "read") return "";
  let v = "";
  for (let k = 2; k < tokens.length && tokens[k].type === "Word"; k++) {
    if (tokens[k].text[0] === "-") continue;
    v = tokens[k].text;
    break;
  }
  if (v === "") v = "REPLY";
  const doSemi = findKeywordAfterSemi(tokens, 1, ["do"]);
  if (doSemi === NPOS) return "";
  const doneSemi = findKeywordAfterSemi(tokens, doSemi + 2, ["done"]);
  if (doneSemi === NPOS) return "";
  const body = translateLine(sliceTokens(compound, tokens, doSemi + 2, doneSemi), dir);
  return `ForEach-Object { $env:${v} = "$_"; ${body} }` + translateRemainder(compound, tokens, doneSemi + 1, dir);
}

function findClosingBrace(s: string, open: number): number {
  let depth = 0;
  let quote = "";
  for (let i = open; i < s.length; i++) {
    const c = s[i];
    if (quote) {
      if (c === quote) quote = "";
      continue;
    }
    if (c === '"' || c === "'") {
      quote = c;
      continue;
    }
    if (c === "{") depth++;
    else if (c === "}" && --depth === 0) return i;
  }
  return NPOS;
}

function tryTranslateFunctionDef(line: string, dir: Direction): string {
  if (dir !== "bashToPs") return "";
  const s = trim(line);
  if (s === "" || s[s.length - 1] !== "}") return "";

  let name = "";
  let bodyOpen = NPOS;

  const paren = s.indexOf("()");
  if (paren > 0) {
    const before = s.slice(0, paren);
    let valid = isAlpha(before[0]) || before[0] === "_";
    for (const c of before) if (!(isAlnum(c) || c === "_")) valid = false;
    if (valid) {
      let rest = paren + 2;
      while (rest < s.length && isSpace(s[rest])) rest++;
      if (rest < s.length && s[rest] === "{") {
        name = before;
        bodyOpen = rest;
      }
    }
  }
  if (bodyOpen === NPOS && s.startsWith("function ")) {
    let p = 9;
    while (p < s.length && isSpace(s[p])) p++;
    const nameStart = p;
    while (p < s.length && (isAlnum(s[p]) || s[p] === "_")) p++;
    if (p > nameStart) {
      name = s.slice(nameStart, p);
      while (p < s.length && isSpace(s[p])) p++;
      if (p + 1 < s.length && s[p] === "(" && s[p + 1] === ")") p += 2;
      while (p < s.length && isSpace(s[p])) p++;
      if (p < s.length && s[p] === "{") bodyOpen = p;
      else name = "";
    }
  }
  if (bodyOpen === NPOS || name === "") return "";

  const body = s.slice(bodyOpen + 1, bodyOpen + 1 + (s.length - bodyOpen - 2));
  return `function ${name} { ${translateLine(body, dir)} }`;
}

function tryTranslateSubshell(line: string, dir: Direction): string {
  if (dir !== "bashToPs") return "";
  const s = trim(line);
  if (s.length < 2 || s[0] !== "(" || s[s.length - 1] !== ")") return "";
  let depth = 0;
  for (let i = 0; i < s.length; i++) {
    if (s[i] === "(") depth++;
    else if (s[i] === ")") {
      depth--;
      if (depth === 0 && i !== s.length - 1) return "";
    }
  }
  if (depth !== 0) return "";
  return `& { ${translateLine(s.slice(1, s.length - 1), dir)} }`;
}

export function arrowToPipe(s: string): string {
  if (!s.includes("->")) return s;
  let out = "";
  let quote = "";
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (quote) {
      if (c === quote) quote = "";
      out += c;
      continue;
    }
    if (c === '"' || c === "'") {
      quote = c;
      out += c;
      continue;
    }
    if (c === "-" && s[i + 1] === ">" && i > 0 && /\s/.test(s[i - 1]) && i + 2 < s.length && /\s/.test(s[i + 2])) {
      out += "|";
      i++;
      continue;
    }
    out += c;
  }
  return out;
}

export function translateLine(rawLine: string, dir: Direction): string {
  const line = arrowToPipe(rawLine);
  if (dir === "bashToPs") {
    let whole = tryTranslateFunctionDef(line, dir);
    if (whole === "") whole = tryTranslateSubshell(line, dir);
    if (whole !== "") return whole;

    {
      const brace = line.indexOf("{");
      const paren = line.indexOf("()");
      const defHead = brace !== NPOS && (line.startsWith("function ") || (paren !== NPOS && paren < brace));
      if (defHead) {
        const close = findClosingBrace(line, brace);
        if (close !== NPOS && close + 1 < line.length) {
          const def = tryTranslateFunctionDef(trim(line.slice(0, close + 1)), dir);
          let rest = trim(line.slice(close + 1));
          while (rest !== "" && (rest[0] === ";" || rest[0] === " ")) rest = rest.slice(1);
          if (def !== "") return rest === "" ? def : def + " ; " + translateLine(rest, dir);
        }
      }
    }

    const scan = tokenize(line);
    for (let i = 0; i < scan.length; i++) {
      if (scan[i].type !== "Word") continue;
      const w = scan[i].text;
      if (w !== "for" && w !== "while" && w !== "until" && w !== "if") continue;
      if (w === "while" && i > 0 && scan[i - 1].type === "Pipe") {
        const loop = tryTranslateReadLoop(line.slice(scan[i].start), dir);
        if (loop === "") break;
        return translateLine(line.slice(0, scan[i - 1].start), dir) + " | " + loop;
      }
      const atStart = i === 0;
      const afterTopOp = i > 0 && (scan[i - 1].type === "Semi" || scan[i - 1].type === "And" || scan[i - 1].type === "Or");
      if (!atStart && !afterTopOp) continue;

      const compound = tryTranslateCompound(line.slice(scan[i].start), dir);
      if (compound === "") break;
      if (atStart) return compound;
      const prefix = translateLine(line.slice(0, scan[i - 1].start), dir);
      return `${prefix} ${scan[i - 1].text} ${compound}`;
    }
  }

  const tokens = tokenize(line);
  if (tokens.length === 0) return "";

  let result = "";
  let segment: Token[] = [];
  let pendingOp = "";

  const flushSegment = (background: boolean) => {
    if (segment.length === 0) return;
    if (pendingOp !== "") result += ` ${pendingOp} `;
    let translated = translateSegment(segment, dir);
    if (background) translated = `Start-Job -ScriptBlock { ${translated} } | Out-Null`;
    result += translated;
    segment = [];
  };

  for (const t of tokens) {
    if (t.type === "Semi" || t.type === "And" || t.type === "Or") {
      flushSegment(false);
      pendingOp = t.type === "Semi" ? ";" : t.text;
    } else if (t.type === "Background") {
      flushSegment(true);
      pendingOp = ";";
    } else segment.push(t);
  }
  flushSegment(false);
  return result;
}
