export type Syntax = "neutral" | "bash" | "powershell";

const BASH_ONLY = new Set([
  "sudo", "export", "unset", "source", "grep", "egrep", "fgrep", "sed", "awk", "chmod", "chown", "chgrp",
  "ln", "touch", "head", "tail", "wc", "cut", "tr", "xargs", "which", "whereis", "apt", "apt-get", "dpkg",
  "yum", "dnf", "pacman", "brew", "uname", "df", "du", "free", "dirname", "basename", "gzip", "nohup",
  "printenv", "seq", "id", "locate", "nl",
]);
const PS_ONLY = new Set(["gci", "sls", "iex", "iwr", "irm", "gps", "gcm", "spps", "sal", "ipmo"]);
const PS_OP_WORDS = /^-(eq|ne|gt|lt|ge|le|like|match|and|or|not|in|is|as|f)$/;

function commandWords(line: string): string[] {
  const out: string[] = [];
  let word = "";
  let atCommand = true;
  let quote = "";
  const flush = () => {
    if (word && atCommand) {
      out.push(word);
      atCommand = false;
    }
    word = "";
  };
  for (const c of line) {
    if (quote) {
      if (c === quote) quote = "";
      word += c;
    } else if (c === "'" || c === '"') {
      quote = c;
      word += c;
    } else if ("|;&({".includes(c)) {
      flush();
      atCommand = true;
    } else if (/\s/.test(c)) {
      flush();
    } else {
      word += c;
    }
  }
  flush();
  return out;
}

export function detectSyntax(line: string): Syntax {
  let bash = 0;
  let ps = 0;
  const has = (re: RegExp) => re.test(line);

  for (const w of commandWords(line)) {
    if (/^[A-Z][a-z]+-[A-Z][A-Za-z0-9]+$/.test(w) || PS_ONLY.has(w)) ps += 2;
    else if (BASH_ONLY.has(w) || /^[A-Za-z_][A-Za-z0-9_]*=/.test(w)) bash += 2;
  }

  const bashTest = has(/\[\[|(^|\s)\[\s/);
  const backticks = (line.match(/`/g) ?? []).length;
  const cmpOps = /(^|\s)-(eq|ne|gt|lt|ge|le|ceq|cne)(\s|$)/i;

  if (has(/\$env:[A-Za-z_]/i)) ps += 2;
  if (has(/\$(_|PSItem|true|false|null|PSVersionTable|PSScriptRoot|LASTEXITCODE)\b/i)) ps += 2;
  if (has(/@\(|@\{/)) ps += 2;
  if (has(/\[(int|long|string|bool|datetime|array|regex|math|char|double|decimal|void|pscustomobject|System\.[A-Za-z.]+|IO\.[A-Za-z.]+)\]/i)) ps += 2;
  if (has(/\]::/)) ps += 2;
  if (has(/(^|\s)-(like|notlike|match|notmatch|contains|notcontains|and|or|not|xor|isnot|replace)(\s|$)/i)) ps += 2;
  if (!bashTest && has(cmpOps)) ps += 2;
  if (has(/\|\s*[%?]\s/)) ps += 2;
  if (backticks % 2 === 1 && has(/`\s*$/)) ps += 2;
  if (has(/(^|\s)-[A-Z][a-z]+[A-Za-z]*(\s|:|$)/)) ps += 1;

  if (has(/\[\[/)) bash += 2;
  if (bashTest && has(cmpOps)) bash += 2;
  if (has(/\[\s+!?\s*-[a-zA-Z]\s/)) bash += 2;
  if (has(/\$\(\(/)) bash += 2;
  if (backticks >= 2 && has(/`[^`]+`/)) bash += 2;
  if (has(/\/dev\/(null|zero|tty|stderr|stdout)/)) bash += 2;
  if (has(/(;|^|\s)(then|done|fi|esac|elif)(\s*;|\s|$)/)) bash += 2;
  if (has(/\$([1-9@#*]|\{[1-9@#*])/)) bash += 2;
  if (has(/<<-?\s*['"]?[A-Za-z_]+|<<</)) bash += 2;
  if (has(/\|&|&>/)) bash += 2;

  for (const m of line.matchAll(/(?:^|\s)(-[a-z]{2,4})(?=\s|$)/g)) {
    if (!PS_OP_WORDS.test(m[1])) {
      bash += 1;
      break;
    }
  }
  if (has(/(^|\s)--[a-z][a-z0-9-]+/)) bash += 1;
  if (
    has(/\$\{?[A-Z_][A-Z0-9_]*\}?/) &&
    !has(/\$\{?(HOME|PWD|PID|PROFILE|HOST|ARGS|ERROR|MATCHES|INPUT|EVENT|PSHOME|SHELL)\b/i) &&
    !has(/\$env:[A-Za-z_]/i)
  ) {
    bash += 1;
  }

  if (ps > bash) return "powershell";
  if (bash > ps) return "bash";
  return "neutral";
}
