
import { transpileAwk } from "./awk";

export type Direction = "bashToPs" | "psToBash";

type Tr = (args: string[]) => string;

const lower = (s: string) => s.toLowerCase();
const isDigit = (c: string | undefined) => c !== undefined && c >= "0" && c <= "9";
const atoi = (s: string): number => {
  const m = /^\s*[+-]?\d+/.exec(s);
  return m ? parseInt(m[0], 10) : 0;
};

export function psQuote(value: string): string {
  if (value.length > 0 && value[0] === "$") return value;
  return `"${value.replace(/"/g, '""')}"`;
}

export function shQuote(value: string): string {
  if (value.length > 0 && value[0] === "$") return value;
  if (!/[ \t'"|&;()<>$]/.test(value)) return value;
  return `'${value.replace(/'/g, "'\\''")}'`;
}

const joinQuotedPS = (args: string[], start = 0) => args.slice(start).map(psQuote).join(" ");
const joinQuotedPSArray = (args: string[]) => args.map(psQuote).join(",");
const joinQuotedSh = (args: string[], start = 0) => args.slice(start).map(shQuote).join(" ");

interface ParsedArgs {
  flags: string[];
  operands: string[];
}

function splitFlags(args: string[]): ParsedArgs {
  const flags: string[] = [];
  const operands: string[] = [];
  for (const a of args) {
    if (a.length > 1 && a[0] === "-" && a !== "-") flags.push(a);
    else operands.push(a);
  }
  return { flags, operands };
}

function hasFlag(pa: ParsedArgs, shortName: string, longName = ""): boolean {
  for (const f of pa.flags) {
    if (f === shortName || (longName !== "" && f === longName)) return true;
    if (shortName.length === 2 && f.length > 1 && f[0] === "-" && f[1] !== "-") {
      if (f.includes(shortName[1])) return true;
    }
  }
  return false;
}

const hasPSFlag = (args: string[], name: string) => args.some((a) => lower(a) === lower(name));

function psParamValue(args: string[], name: string): string {
  const l = lower(name);
  for (let i = 0; i < args.length; i++) {
    if (lower(args[i]) === l && i + 1 < args.length) return args[i + 1];
  }
  return "";
}

const tr_ls: Tr = (args) => {
  const pa = splitFlags(args);
  const all = hasFlag(pa, "-a", "--all");
  const longFmt = hasFlag(pa, "-l");
  const recurse = hasFlag(pa, "-R", "--recursive");
  let out = "Get-ChildItem";
  if (all) out += " -Force";
  if (recurse) out += " -Recurse";
  for (const op of pa.operands) out += " " + psQuote(op);
  const byTime = hasFlag(pa, "-t");
  const bySize = hasFlag(pa, "-S");
  const rev = hasFlag(pa, "-r", "--reverse");
  if (byTime || bySize) {
    out += " | Sort-Object " + (bySize ? "Length" : "LastWriteTime");
    if (!rev) out += " -Descending";
  }
  if (longFmt) out += " | Format-Table -AutoSize";
  else if (!byTime && !bySize) out += " -Name";
  return out;
};

const tr_cat: Tr = (args) => "Get-Content " + joinQuotedPSArray(args);

const tr_rm: Tr = (args) => {
  const pa = splitFlags(args);
  const recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
  const force = hasFlag(pa, "-f") || hasFlag(pa, "--force");
  let out = "Remove-Item";
  if (recurse) out += " -Recurse";
  if (force) out += " -Force";
  if (pa.operands.length > 0) out += " " + joinQuotedPSArray(pa.operands);
  return out;
};

const tr_cp: Tr = (args) => {
  const pa = splitFlags(args);
  const recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
  let out = "Copy-Item";
  if (recurse) out += " -Recurse";
  if (pa.operands.length > 2) {
    const sources = pa.operands.slice(0, -1);
    out += " -Path " + joinQuotedPSArray(sources) + " -Destination " + psQuote(pa.operands[pa.operands.length - 1]);
  } else {
    for (const op of pa.operands) out += " " + psQuote(op);
  }
  return out;
};

const tr_mv: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length > 2) {
    const sources = pa.operands.slice(0, -1);
    return "Move-Item -Path " + joinQuotedPSArray(sources) + " -Destination " + psQuote(pa.operands[pa.operands.length - 1]);
  }
  return "Move-Item " + joinQuotedPS(args);
};

const tr_mkdir: Tr = (args) => {
  const pa = splitFlags(args);
  let out = "New-Item -ItemType Directory -Force";
  if (pa.operands.length > 0) out += " -Path " + joinQuotedPSArray(pa.operands);
  out += " | Out-Null";
  return out;
};

const tr_rmdir: Tr = (args) => "Remove-Item " + joinQuotedPSArray(args);

const tr_touch: Tr = (args) =>
  args
    .map(
      (a) =>
        `if (Test-Path ${psQuote(a)}) { (Get-Item ${psQuote(a)}).LastWriteTime = Get-Date } else { New-Item -ItemType File ${psQuote(a)} | Out-Null }`,
    )
    .join("; ");

const tr_grep: Tr = (args) => {
  const pa = splitFlags(args);
  const ignoreCase = hasFlag(pa, "-i", "--ignore-case");
  const invert = hasFlag(pa, "-v", "--invert-match");
  if (pa.operands.length === 0) return "Select-String" + (ignoreCase ? " -CaseSensitive:$false" : "");
  let pattern = pa.operands[0];
  const fixedStr = hasFlag(pa, "-F", "--fixed-strings");
  const onlyMatch = hasFlag(pa, "-o", "--only-matching");
  const listFiles = hasFlag(pa, "-l", "--files-with-matches");
  if (hasFlag(pa, "-w", "--word-regexp") && !fixedStr) pattern = "\\b" + pattern + "\\b";
  let out = "Select-String -Pattern " + psQuote(pattern);
  if (fixedStr) out += " -SimpleMatch";
  if (invert) out += " -NotMatch";
  if (!ignoreCase) out += " -CaseSensitive";
  const recursive = hasFlag(pa, "-r", "--recursive") || hasFlag(pa, "-R", "--dereference-recursive");
  const lineNum = hasFlag(pa, "-n", "--line-number");
  const files = pa.operands.slice(1);
  const showName = recursive || files.length > 1 || files.some((f) => /[*?]/.test(f));
  const rel = "$_.Path.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/'";
  if (recursive) {
    out = "Get-ChildItem -Recurse -File -Path " + (files.length === 0 ? "'.'" : joinQuotedPSArray(files));
    out += " | Select-String -Pattern " + psQuote(pattern);
    if (fixedStr) out += " -SimpleMatch";
    if (invert) out += " -NotMatch";
    if (!ignoreCase) out += " -CaseSensitive";
  } else if (files.length > 0) {
    out += " -Path " + joinQuotedPSArray(files);
  }
  if (hasFlag(pa, "-c", "--count")) {
    out += " | Measure-Object | Select-Object -ExpandProperty Count";
  } else if (onlyMatch) {
    out += " | ForEach-Object { $_.Matches.Value }";
  } else if (listFiles) {
    out += ` | ForEach-Object { ${rel} } | Select-Object -Unique`;
  } else if (files.length > 0 || recursive) {
    let text = "";
    if (showName) text += `$(${rel}):`;
    if (lineNum) text += "$($_.LineNumber):";
    text += "$($_.Line)";
    out += !showName && !lineNum ? " | ForEach-Object { $_.Line }" : ` | ForEach-Object { "${text}" }`;
  } else if (lineNum) {
    out += ' | ForEach-Object { "$($_.LineNumber):$($_.Line)" }';
  }
  return out;
};

const tr_find: Tr = (args) => {
  let path = ".";
  let type = "";
  let maxDepth = 0;
  let negate = false;
  let orNames = false;
  let doDelete = false;
  const names: string[] = [];
  const conditions: string[] = [];
  const pathTests: [boolean, string][] = [];
  const exec: string[] = [];
  const signOf = (spec: string) => (spec !== "" && (spec[0] === "+" || spec[0] === "-") ? spec[0] : " ");
  for (let i = 0; i < args.length; i++) {
    const hasNext = i + 1 < args.length;
    if ((args[i] === "-exec" || args[i] === "-execdir") && hasNext) {
      for (i++; i < args.length && args[i] !== ";" && args[i] !== "+"; i++) exec.push(args[i]);
    } else if (args[i] === "-not" || args[i] === "!") {
      negate = true;
      continue;
    } else if (args[i] === "-o" || args[i] === "-or") orNames = true;
    else if (args[i] === "(" || args[i] === ")") {
    } else if (args[i] === "-delete") doDelete = true;
    else if ((args[i] === "-name" || args[i] === "-iname") && hasNext) {
      if (negate) conditions.push("$_.Name -notlike " + psQuote(args[++i]));
      else names.push(args[++i]);
    } else if ((args[i] === "-path" || args[i] === "-ipath") && hasNext) pathTests.push([negate, args[++i]]);
    else if (args[i] === "-type" && hasNext) type = args[++i];
    else if (args[i] === "-maxdepth" && hasNext) maxDepth = atoi(args[++i]);
    else if (args[i] === "-mindepth" && hasNext) i++;
    else if ((args[i] === "-mtime" || args[i] === "-mmin") && hasNext) {
      const spec = args[++i];
      const sign = signOf(spec);
      const n = Math.abs(atoi(spec));
      const unit = args[i - 1] === "-mmin" ? "AddMinutes" : "AddDays";
      const limit = `(Get-Date).${unit}(-${n})`;
      if (sign === "+") conditions.push(`$_.LastWriteTime -lt ${limit}`);
      else if (sign === "-") conditions.push(`$_.LastWriteTime -gt ${limit}`);
      else conditions.push(`$_.LastWriteTime -ge (Get-Date).${unit}(-${n + 1}) -and $_.LastWriteTime -lt ${limit}`);
    } else if (args[i] === "-size" && hasNext) {
      const spec = args[++i];
      const sign = signOf(spec);
      const digits = spec.slice(sign === " " ? 0 : 1);
      let unit = digits === "" ? "b" : digits[digits.length - 1];
      const num = isDigit(unit) ? digits : digits.slice(0, -1);
      if (isDigit(unit)) unit = "b";
      const size =
        unit === "c" ? num : unit === "k" ? num + "KB" : unit === "M" ? num + "MB" : unit === "G" ? num + "GB" : String(atoi(num) * 512);
      conditions.push(`$_.Length ${sign === "+" ? "-gt" : sign === "-" ? "-lt" : "-eq"} ${size}`);
      if (type === "") type = "f";
    } else if (args[i] !== "" && args[i][0] !== "-") path = args[i];
    negate = false;
  }
  while (path.length > 1 && path.endsWith("/")) path = path.slice(0, -1);
  const rel = `(${psQuote(path)} + ($_.FullName.Substring((Convert-Path ${psQuote(path)}).Length) -replace '\\\\','/'))`;
  for (const [neg, pat] of pathTests) conditions.push(rel + (neg ? " -notlike " : " -like ") + psQuote(pat));
  let filter = "*";
  if (names.length === 1 && !orNames) filter = names[0];
  else if (names.length > 0) conditions.push("(" + names.map((n) => "$_.Name -like " + psQuote(n)).join(" -or ") + ")");
  let out = `Get-ChildItem -Path ${psQuote(path)}`;
  if (maxDepth !== 1) out += " -Recurse";
  if (maxDepth > 1) out += ` -Depth ${maxDepth - 1}`;
  out += ` -Force -Filter ${psQuote(filter)}`;
  if (type === "f") out += " -File";
  if (type === "d") out += " -Directory";
  if (conditions.length) out += " | Where-Object { " + conditions.join(" -and ") + " }";
  if (exec.length) {
    const rest = exec.slice(1).map((a) => a.split("{}").join("PSHOLDER__"));
    let body = translateSimpleCommand(exec[0], rest, "bashToPs");
    for (const q of ['"PSHOLDER__"', "'PSHOLDER__'", "PSHOLDER__"]) body = body.split(q).join("$__f");
    out += ` | ForEach-Object { $__f = ${rel}; ${body} }`;
  } else if (doDelete) out += " | Remove-Item -Recurse -Force";
  else out += ` | ForEach-Object { ${rel} }`;
  return out;
};

const tr_ps: Tr = () => "Get-Process";

const tr_kill: Tr = (args) => {
  let out = "Stop-Process";
  for (const a of args) {
    if (a.startsWith("-9") || a === "-KILL" || a === "-SIGKILL") out += " -Force";
    else if (a[0] !== "-") out += " -Id " + psQuote(a);
  }
  return out;
};

const tr_pwd: Tr = () => "Get-Location";

const tr_true: Tr = () => "& { }";
const tr_false: Tr = () => "Write-Error 'false' -ErrorAction SilentlyContinue";

const tr_echo: Tr = (args) => {
  const noNewline = args.length > 0 && args[0] === "-n";
  const joined = args.slice(noNewline ? 1 : 0).join(" ");
  if (noNewline) return "Write-Host -NoNewline " + psQuote(joined);
  return "Write-Output " + psQuote(joined);
};

const tr_head: Tr = (args) => {
  let n = 10;
  const operands: string[] = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-n" && i + 1 < args.length) {
      n = atoi(args[i + 1]);
      i++;
    } else if (args[i].startsWith("-") && args[i].length > 1 && isDigit(args[i][1])) n = atoi(args[i].slice(1));
    else if (!args[i].startsWith("-") || args[i] === "-") operands.push(args[i]);
  }
  if (operands.length === 0) return `Select-Object -First ${n}`;
  let out = "Get-Content";
  for (const op of operands) out += " " + psQuote(op);
  return out + ` -TotalCount ${n}`;
};

const tr_tail: Tr = (args) => {
  let n = 10;
  let follow = false;
  let fromLine = false;
  const operands: string[] = [];
  const count = (v: string) => {
    fromLine = v.startsWith("+");
    n = atoi(fromLine ? v.slice(1) : v);
  };
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-n" && i + 1 < args.length) {
      count(args[i + 1]);
      i++;
    } else if (args[i].startsWith("-n") && args[i].length > 2) count(args[i].slice(2));
    else if (args[i] === "-f" || args[i] === "--follow") follow = true;
    else if (args[i].startsWith("-") && args[i].length > 1 && isDigit(args[i][1])) n = atoi(args[i].slice(1));
    else if (!args[i].startsWith("-") || args[i] === "-") operands.push(args[i]);
  }
  if (fromLine) {
    const skip = `Select-Object -Skip ${n > 0 ? n - 1 : 0}`;
    return operands.length === 0 ? skip : `Get-Content ${joinQuotedPSArray(operands)} | ${skip}`;
  }
  if (operands.length === 0) return `Select-Object -Last ${n}`;
  let out = "Get-Content";
  for (const op of operands) out += " " + psQuote(op);
  out += ` -Tail ${n}`;
  if (follow) out += " -Wait";
  return out;
};

const tr_wc: Tr = (args) => {
  const pa = splitFlags(args);
  const lines = hasFlag(pa, "-l", "--lines");
  const words = hasFlag(pa, "-w", "--words");
  const chars = hasFlag(pa, "-c", "--bytes") || hasFlag(pa, "-m", "--chars");
  let out = "";
  if (pa.operands.length > 0) {
    out += "Get-Content";
    for (const op of pa.operands) out += " " + psQuote(op);
    out += " | ";
  }
  if (pa.operands.length > 1) {
    const parts: string[] = [];
    if (!lines && !words && !chars) parts.push("$v[0]", "$v[1]", "$v[2]");
    else {
      if (lines) parts.push("$v[0]");
      if (words) parts.push("$v[1]");
      if (chars) parts.push("$v[2]");
    }
    const sel = parts.join(",");
    const relName = "$i.FullName.Replace($PWD.Path + [IO.Path]::DirectorySeparatorChar, '') -replace '\\\\','/'";
    return (
      `& { $f = @(Get-ChildItem -File -Path ${joinQuotedPSArray(pa.operands)}); ` +
      "$w = ([string]($f | Measure-Object Length -Sum).Sum).Length; $t = @(0,0,0); " +
      "foreach ($i in $f) { $s = [string](Get-Content -LiteralPath $i.FullName -Raw); " +
      "$v = @(@(Get-Content -LiteralPath $i.FullName).Count, [regex]::Matches($s, '\\S+').Count, $i.Length); " +
      "for ($k = 0; $k -lt 3; $k++) { $t[$k] += $v[$k] }; " +
      `((${sel}) | ForEach-Object { "$_".PadLeft($w) }) -join ' ' | ForEach-Object { "$_ $(${relName})" } }; ` +
      `$v = $t; ((${sel}) | ForEach-Object { "$_".PadLeft($w) }) -join ' ' | ForEach-Object { "$_ total" } }`
    );
  }
  if (pa.operands.length === 1 && hasFlag(pa, "-c", "--bytes") && !lines && !words) {
    return `"{0} {1}" -f (Get-Item ${psQuote(pa.operands[0])}).Length, ${psQuote(pa.operands[0])}`;
  }
  if (pa.operands.length === 1) {
    const what = lines ? "-Line" : words ? "-Word" : chars ? "-Character" : "-Line -Word -Character";
    const props = lines ? "$_.Lines" : words ? "$_.Words" : chars ? "$_.Characters" : "$_.Lines, $_.Words, $_.Characters";
    const fmt = lines || words || chars ? "{0} {1}" : "{0} {1} {2} {3}";
    return `Get-Content ${psQuote(pa.operands[0])} | Measure-Object ${what} | ForEach-Object { "${fmt}" -f ${props}, ${psQuote(pa.operands[0])} }`;
  }
  if (lines) return out + "Measure-Object -Line | Select-Object -ExpandProperty Lines";
  if (words) return out + "Measure-Object -Word | Select-Object -ExpandProperty Words";
  if (chars) return out + "Measure-Object -Character | Select-Object -ExpandProperty Characters";
  return out + 'Measure-Object -Line -Word -Character | ForEach-Object { "{0} {1} {2}" -f $_.Lines, $_.Words, $_.Characters }';
};

const tr_clear: Tr = () => "Clear-Host";
const tr_which: Tr = (args) => "Get-Command " + joinQuotedPS(args) + " | Select-Object -ExpandProperty Source";

const tr_export: Tr = (args) => {
  let out = "";
  for (let i = 0; i < args.length; i++) {
    const eq = args[i].indexOf("=");
    if (eq < 0) continue;
    const key = args[i].slice(0, eq);
    const val = args[i].slice(eq + 1).replace(/"/g, '""');
    if (i > 0) out += "; ";
    out += `$env:${key} = "${val}"`;
  }
  return out;
};

const tr_env: Tr = () => "Get-ChildItem Env:";
const tr_unset: Tr = (args) => args.map((a) => `Remove-Item Env:${a} -ErrorAction SilentlyContinue`).join("; ");
const tr_source: Tr = (args) => (args.length === 0 ? "" : ". " + psQuote(args[0]));

const tr_du: Tr = (args) => {
  const rest: string[] = [];
  for (let i = 0; i < args.length; i++) {
    if ((args[i] === "-d" || args[i] === "--max-depth") && i + 1 < args.length) i++;
    else rest.push(args[i]);
  }
  const pa = splitFlags(rest);
  const path = pa.operands.length === 0 ? "." : pa.operands[pa.operands.length - 1];
  if (hasFlag(pa, "-h", "--human-readable"))
    return `"{0:N1} MB" -f ((Get-ChildItem ${psQuote(path)} -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1MB)`;
  return `Get-ChildItem ${psQuote(path)} -Recurse | Measure-Object -Property Length -Sum`;
};

const tr_df: Tr = () => "Get-PSDrive -PSProvider FileSystem";
const tr_whoami: Tr = () => "whoami";
const tr_hostname: Tr = () => "$env:COMPUTERNAME";
const tr_date: Tr = () => "Get-Date";
const tr_sleep: Tr = (args) => "Start-Sleep -Seconds " + joinQuotedPS(args);
const tr_chmod: Tr = () => "# chmod has no direct Windows equivalent; skipped";
const tr_history: Tr = () => "Get-History";

const tr_alias: Tr = (args) => {
  if (args.length === 0) return "Get-Alias";
  let out = "";
  for (const a of args) {
    const eq = a.indexOf("=");
    if (eq >= 0) out += `Set-Alias ${psQuote(a.slice(0, eq))} ${psQuote(a.slice(eq + 1))}`;
  }
  return out;
};

const tr_cd: Tr = (args) => (args.length === 0 ? "Set-Location $HOME" : "Set-Location " + joinQuotedPS(args));

const tr_tar: Tr = (args) => {
  let extract = false;
  let create = false;
  let archive = "";
  const files: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const flags = args[i] !== "" && args[i][0] === "-" ? args[i].slice(1) : args[i];
    const isFlagBundle = flags !== "" && /^[xctvzjJf]+$/.test(flags);
    if (isFlagBundle) {
      for (const c of flags) {
        if (c === "x") extract = true;
        else if (c === "c") create = true;
        else if (c === "f" && i + 1 < args.length) archive = args[++i];
      }
    } else files.push(args[i]);
  }
  if (archive.toLowerCase().endsWith(".zip") && files.length >= 1 && files[0] !== "-C") {
    if (extract) return `Expand-Archive -Path ${psQuote(archive)} -DestinationPath .`;
    if (create) return `Compress-Archive -Path ${files.map(psQuote).join(",")} -DestinationPath ${psQuote(archive)}`;
  }
  return "tar.exe " + joinQuotedPS(args);
};

const tr_curl: Tr = (args) => {
  let url = "";
  let outFile = "";
  for (let i = 0; i < args.length; i++) {
    if ((args[i] === "-o" || args[i] === "--output") && i + 1 < args.length) outFile = args[++i];
    else if (args[i] !== "" && args[i][0] !== "-") url = args[i];
  }
  if (url === "") return "curl.exe " + joinQuotedPSArray(args);
  let out = "Invoke-WebRequest -UseBasicParsing -Uri " + psQuote(url);
  if (outFile !== "") out += " -OutFile " + psQuote(outFile);
  return out;
};

const tr_wget: Tr = (args) => {
  let url = "";
  let outFile = "";
  for (let i = 0; i < args.length; i++) {
    if ((args[i] === "-O" || args[i] === "--output-document") && i + 1 < args.length) outFile = args[++i];
    else if (args[i] !== "" && args[i][0] !== "-") url = args[i];
  }
  if (outFile === "" && url !== "") {
    const pos = url.lastIndexOf("/");
    outFile = pos < 0 ? url : url.slice(pos + 1);
  }
  return `Invoke-WebRequest -UseBasicParsing -Uri ${psQuote(url)} -OutFile ${psQuote(outFile)}`;
};

const tr_top: Tr = () => "Get-Process | Sort-Object CPU -Descending";

const tr_paste: Tr = (args) => {
  let delim = "\t";
  let serial = false;
  const files: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if (a === "-d" && i + 1 < args.length) delim = args[++i];
    else if (a.startsWith("-d") && a.length > 2) delim = a.slice(2);
    else if (a === "-s") serial = true;
    else if (a.length > 1 && a[0] === "-" && a !== "-" && /^-[sd]+$/.test(a)) {
      if (a.includes("s")) serial = true;
      const d = a.indexOf("d");
      if (d >= 0 && d + 1 < a.length) delim = a.slice(d + 1);
    } else if (a.startsWith("-sd") && a.length > 3) {
      serial = true;
      delim = a.slice(3);
    } else files.push(a);
  }
  const stdinOnly = files.length === 0 || (files.length === 1 && files[0] === "-");
  if (serial) {
    if (stdinOnly) return `& { @($input) -join ${psQuote(delim)} }`;
    return `(Get-Content ${joinQuotedPSArray(files)}) -join ${psQuote(delim)}`;
  }
  if (files.length === 2)
    return `& { $a = @(Get-Content ${psQuote(files[0])}); $b = @(Get-Content ${psQuote(files[1])}); 0..([Math]::Max($a.Count, $b.Count) - 1) | ForEach-Object { $a[$_] + ${psQuote(delim)} + $b[$_] } }`;
  return "paste " + joinQuotedPS(args);
};

function splitDelim(d: string): string {
  return psQuote(d.replace(/[.|*+?()[\]{}^$\\]/g, "\\$&"));
}

const tr_sort: Tr = (args) => {
  let reverse = false;
  let unique = false;
  let numeric = false;
  let sep = "";
  let key = "";
  const files: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if (a === "-t" && i + 1 < args.length) sep = args[++i];
    else if (a.startsWith("-t") && a.length > 2) sep = a.slice(2);
    else if (a === "-k" && i + 1 < args.length) key = args[++i];
    else if (a.startsWith("-k") && a.length > 2) key = a.slice(2);
    else if (a === "--reverse") reverse = true;
    else if (a === "--unique") unique = true;
    else if (a === "--numeric-sort") numeric = true;
    else if (a.length > 1 && a[0] === "-" && a[1] !== "-") {
      for (const c of a.slice(1)) {
        if (c === "r") reverse = true;
        else if (c === "u") unique = true;
        else if (c === "n") numeric = true;
      }
    } else if (a !== "-" && a !== "--") files.push(a);
  }
  let out = "";
  if (files.length > 0) out += "Get-Content " + joinQuotedPS(files) + " | ";
  out += "Sort-Object";
  if (key !== "") {
    let field = atoi(key);
    if (field < 1) field = 1;
    if (key.includes("n")) numeric = true;
    if (key.includes("r")) reverse = true;
    const split = sep === "" ? "$_.Trim() -split '\\s+'" : "$_ -split " + splitDelim(sep);
    const f = key.includes(",") ? `(${split})[${field - 1}]` : `((${split}) | Select-Object -Skip ${field - 1}) -join ' '`;
    if (numeric) out += ` { [double]([regex]::Match(${f}, '^\\s*-?[\\d.]+').Value) }, { "$_" }`;
    else out += ` { ${f} }, { "$_" }`;
  } else if (numeric) out += " { [double]([regex]::Match(\"$_\", '^\\s*-?[\\d.]+').Value) }, { \"$_\" }";
  if (reverse) out += " -Descending";
  if (unique) out += " -Unique";
  return out;
};

const tr_uniq: Tr = (args) => {
  const pa = splitFlags(args);
  const head = pa.operands.length === 0 ? "" : "Get-Content " + psQuote(pa.operands[0]) + " | ";
  if (hasFlag(pa, "-c", "--count"))
    return head + "Group-Object -CaseSensitive | ForEach-Object { '{0,7} {1}' -f $_.Count, $_.Name }";
  return head + "Get-Unique";
};

const tr_diff: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length < 2) return "Compare-Object " + joinQuotedPS(args);
  return `Compare-Object (Get-Content ${psQuote(pa.operands[0])}) (Get-Content ${psQuote(pa.operands[1])})`;
};

const tr_ln: Tr = (args) => {
  const pa = splitFlags(args);
  const itemType = hasFlag(pa, "-s", "--symbolic") ? "SymbolicLink" : "HardLink";
  if (pa.operands.length < 2) return `New-Item -ItemType ${itemType} ${joinQuotedPS(args)}`;
  return `New-Item -ItemType ${itemType} -Path ${psQuote(pa.operands[1])} -Target ${psQuote(pa.operands[0])}`;
};

const tr_tee: Tr = (args) => {
  const pa = splitFlags(args);
  let out = "Tee-Object";
  if (pa.operands.length > 0) out += " -FilePath " + psQuote(pa.operands[0]);
  if (hasFlag(pa, "-a", "--append")) out += " -Append";
  return out;
};

const tr_basename: Tr = (args) => (args.length === 0 ? "Split-Path -Leaf" : "Split-Path -Leaf " + psQuote(args[0]));
const tr_dirname: Tr = (args) => (args.length === 0 ? "Split-Path -Parent" : "Split-Path -Parent " + psQuote(args[0]));

const tr_id: Tr = () => "whoami /all";
const tr_uptime: Tr = () => "(Get-CimInstance Win32_OperatingSystem).LastBootUpTime";
const tr_uname: Tr = () => "$PSVersionTable.OS";
const tr_nproc: Tr = () => "(Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors";
const tr_type: Tr = (args) => "Get-Command " + joinQuotedPS(args);
const tr_man: Tr = (args) => "Get-Help " + joinQuotedPS(args);

const tr_killall: Tr = (args) => {
  const pa = splitFlags(args);
  const force = hasFlag(pa, "-9") || hasFlag(pa, "-KILL");
  let out = "Stop-Process -Name";
  for (const op of pa.operands) out += " " + psQuote(op);
  if (force) out += " -Force";
  return out;
};

const tr_read: Tr = (args) => {
  if (args.length === 0) return "$REPLY = Read-Host";
  return args.map((a) => `$${a} = Read-Host`).join("; ");
};

function parseFieldList(spec: string): number[] {
  const indices: number[] = [];
  for (const part of spec.split(",")) {
    const dash = part.indexOf("-");
    if (dash >= 0) {
      const lo = atoi(part.slice(0, dash));
      const hi = atoi(part.slice(dash + 1));
      for (let v = lo; v <= hi; v++) indices.push(v - 1);
    } else if (part !== "") indices.push(atoi(part) - 1);
  }
  return indices;
}

const tr_cut: Tr = (args) => {
  let delim = "\t";
  let fieldSpec = "";
  let charSpec = "";
  const files: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if ((a === "-d" || a === "--delimiter") && i + 1 < args.length) delim = args[++i];
    else if (a.startsWith("-d") && a.length > 2) delim = a.slice(2);
    else if ((a === "-f" || a === "--fields") && i + 1 < args.length) fieldSpec = args[++i];
    else if (a.startsWith("-f") && a.length > 2 && isDigit(a[2])) fieldSpec = a.slice(2);
    else if ((a === "-c" || a === "--characters") && i + 1 < args.length) charSpec = args[++i];
    else if (a.startsWith("-c") && a.length > 2 && isDigit(a[2])) charSpec = a.slice(2);
    else if (a[0] !== "-") files.push(a);
  }
  const prefix = files.length === 0 ? "" : "Get-Content " + joinQuotedPSArray(files) + " | ";
  if (charSpec !== "") {
    const idx = parseFieldList(charSpec).join(",");
    return `${prefix}ForEach-Object { $c=$_.ToCharArray(); (($${idx}|ForEach-Object{$c[$_]}) -join '') }`;
  }
  const spec = fieldSpec === "" ? "1" : fieldSpec;
  const open = spec.includes("-") && (spec.endsWith("-") || spec.includes(",-") || spec[0] === "-");
  if (open) {
    const items: string[] = [];
    for (const part of spec.split(",")) {
      if (part === "") continue;
      const dash = part.indexOf("-");
      if (dash < 0) items.push(String(atoi(part) - 1));
      else if (dash === 0) items.push(`0..${atoi(part.slice(1)) - 1}`);
      else if (dash + 1 === part.length) items.push(`${atoi(part) - 1}..($p.Count-1)`);
      else items.push(`${atoi(part) - 1}..${atoi(part.slice(dash + 1)) - 1}`);
    }
    return `${prefix}ForEach-Object { $p = $_ -split ${splitDelim(delim)}; $p[${items.join(",")}] -join ${psQuote(delim)} }`;
  }
  const idx = parseFieldList(spec).join(",");
  return `${prefix}ForEach-Object { ($_ -split ${splitDelim(delim)})[${idx}] -join ${psQuote(delim)} }`;
};

const tr_tr: Tr = (args) => {
  const pa = splitFlags(args);
  if (hasFlag(pa, "-d", "--delete") && pa.operands.length > 0) {
    return `ForEach-Object { $_ -replace "[${pa.operands[0]}]", '' }`;
  }
  if (pa.operands.length >= 2) {
    const unescape = (s: string) => s.replace(/\\([ntr])/g, (_m, c: string) => (c === "n" ? "\n" : c === "t" ? "\t" : "\r"));
    const psChar = (c: string) =>
      c === "\n" ? '"`n"' : c === "\t" ? '"`t"' : c === "\r" ? '"`r"' : c === "'" ? "''''" : `'${c}'`;
    const from = unescape(pa.operands[0]);
    const to = unescape(pa.operands[1]);
    if (from === "a-z" && to === "A-Z") return "ForEach-Object { $_.ToUpper() }";
    if (from === "A-Z" && to === "a-z") return "ForEach-Object { $_.ToLower() }";
    let out = "ForEach-Object { $s = $_; ";
    const n = Math.min(from.length, to.length);
    for (let i = 0; i < n; i++) out += `$s = $s -replace [regex]::Escape(${psChar(from[i])}), ${psChar(to[i])}; `;
    return out + "$s }";
  }
  return "ForEach-Object { $_ }";
};

const tr_sed: Tr = (args) => {
  const pa = splitFlags(args);
  const inPlace = hasFlag(pa, "-i", "--in-place");
  if (pa.operands.length === 0) return "ForEach-Object { $_ }";
  const script = pa.operands[0];
  const files = pa.operands.slice(1);
  const prefix = files.length === 0 ? "" : "Get-Content " + joinQuotedPSArray(files) + " | ";

  {
    const quiet = hasFlag(pa, "-n", "--quiet");
    const cmd = script === "" ? " " : script[script.length - 1];
    const addr = script === "" ? "" : script.slice(0, -1);
    if (addr !== "" && /^[0-9,$]+$/.test(addr) && ((cmd === "p" && quiet) || cmd === "d")) {
      const comma = addr.indexOf(",");
      const a = comma < 0 ? addr : addr.slice(0, comma);
      const b = comma < 0 ? "" : addr.slice(comma + 1);
      const lo = atoi(a);
      const hi = comma < 0 ? lo : b === "$" ? -1 : atoi(b);
      let out = prefix;
      if (a === "$") {
        out += cmd === "p" ? "Select-Object -Last 1" : "& { $l = @($input); $l[0..($l.Count-2)] }";
      } else if (cmd === "p") {
        if (hi < 0) out += `Select-Object -Skip ${lo - 1}`;
        else if (lo <= 1) out += `Select-Object -First ${hi}`;
        else out += `Select-Object -Skip ${lo - 1} | Select-Object -First ${hi - lo + 1}`;
      } else {
        out += `ForEach-Object -Begin { $n = 0 } -Process { $n++; if (-not ($n -ge ${lo}${hi < 0 ? "" : " -and $n -le " + hi})) { $_ } }`;
      }
      if (inPlace && files.length > 0 && cmd === "d") out += " | Set-Content " + joinQuotedPSArray(files);
      return out;
    }
    if (quiet && cmd === "p" && script.length > 3 && script[0] === "/") {
      const close = script.lastIndexOf("/");
      if (close > 0 && close === script.length - 2) return prefix + "Where-Object { $_ -match " + psQuote(script.slice(1, close)) + " }";
    }
  }

  if (script.length > 1 && script[0] === "s") {
    const sep = script[1];
    const p1 = script.indexOf(sep, 2);
    const p2 = p1 < 0 ? -1 : script.indexOf(sep, p1 + 1);
    if (p1 >= 0 && p2 >= 0) {
      const pattern = script.slice(2, p1);
      const repl = script.slice(p1 + 1, p2);
      const flags = script.slice(p2 + 1);
      const ci = flags.includes("i");
      let out = `${prefix}ForEach-Object { $_ -replace ${ci ? `'(?i)${pattern}'` : psQuote(pattern)}, ${psQuote(repl)} }`;
      if (inPlace && files.length > 0) out += " | Set-Content " + joinQuotedPSArray(files);
      return out;
    }
  }
  if (script.length > 2 && script[0] === "/" && script[script.length - 1] === "d") {
    const pattern = script.slice(1, script.length - 2);
    let out = `${prefix}Where-Object { $_ -notmatch ${psQuote(pattern)} }`;
    if (inPlace && files.length > 0) out += " | Set-Content " + joinQuotedPSArray(files);
    return out;
  }
  return "Write-Error " + psQuote("sed: script not supported by PolyShell: " + script);
};

const tr_awk: Tr = (args) => {
  let fieldSep = "\\s+";
  let fsDefault = true;
  let program = "";
  let haveProgram = false;
  const files: string[] = [];
  const assigns: Array<[string, string]> = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    let fs: string | undefined;
    if (a === "-F" && i + 1 < args.length) fs = args[++i];
    else if (a.startsWith("-F") && a.length > 2) fs = a.slice(2);
    if (fs !== undefined) {
      if (fs === " ") continue;
      fsDefault = false;
      if (fs === "t") fs = "\\t";
      const re = fs.length === 1 && "|.*+?()[]{}^$\\".includes(fs) ? "\\" + fs : fs;
      fieldSep = "'" + re.replace(/'/g, "''") + "'";
      continue;
    }
    if (a === "-v" && i + 1 < args.length) {
      const kv = args[++i];
      const eq = kv.indexOf("=");
      if (eq < 0) return "Write-Error 'awk: bad -v assignment'";
      assigns.push([kv.slice(0, eq), kv.slice(eq + 1)]);
      continue;
    }
    if (!haveProgram) { program = a; haveProgram = true; }
    else files.push(a);
  }
  if (!haveProgram) return "Write-Error 'awk: no program given'";
  try {
    const stage = transpileAwk(program, fieldSep, fsDefault, assigns, files.length > 0);
    if (stage.startsWith("& {")) return stage;
    return (files.length === 0 ? "" : "Get-Content " + joinQuotedPSArray(files) + " | ") + stage;
  } catch (e) {
    return "Write-Error " + psQuote("awk: program not supported by PolyShell: " + (e as Error).message);
  }
};

function substitutePlaceholder(arg: string, placeholder: string): string {
  if (placeholder === "") return psQuote(arg);
  const pieces: string[] = [];
  let prev = 0;
  let pos: number;
  let any = false;
  while ((pos = arg.indexOf(placeholder, prev)) >= 0) {
    any = true;
    if (pos > prev) pieces.push(psQuote(arg.slice(prev, pos)));
    pieces.push("$_");
    prev = pos + placeholder.length;
  }
  if (!any) return psQuote(arg);
  if (prev < arg.length) pieces.push(psQuote(arg.slice(prev)));
  return "(" + pieces.join(" + ") + ")";
}

const tr_xargs: Tr = (args) => {
  if (args.length === 0) return "ForEach-Object { & $_ }";
  const cmdArgs = [...args];
  let placeholder = "";
  while (cmdArgs.length > 0 && cmdArgs[0].length >= 2 && cmdArgs[0][0] === "-" && !cmdArgs[0].startsWith("-I")) {
    const o = cmdArgs.shift()!;
    if ((o === "-n" || o === "-P" || o === "-L") && cmdArgs.length > 0) cmdArgs.shift();
  }
  for (let i = 0; i < cmdArgs.length; i++) {
    if (cmdArgs[i] === "-I" && i + 1 < cmdArgs.length) {
      placeholder = cmdArgs[i + 1];
      cmdArgs.splice(i, 2);
      break;
    }
    if (cmdArgs[i].startsWith("-I") && cmdArgs[i].length > 2) {
      placeholder = cmdArgs[i].slice(2);
      cmdArgs.splice(i, 1);
      break;
    }
  }
  if (cmdArgs.length === 0) return "ForEach-Object { & $_ }";
  let out = "ForEach-Object { & " + psQuote(cmdArgs[0]);
  for (let i = 1; i < cmdArgs.length; i++) out += " " + substitutePlaceholder(cmdArgs[i], placeholder);
  if (placeholder === "") out += " $_";
  return out + " }";
};

const tr_printf: Tr = (args) => {
  if (args.length === 0) return "Write-Host -NoNewline";
  const format = args[0];
  const vals = args.slice(1);
  let psFormat = "";
  let valIdx = 0;
  for (let i = 0; i < format.length; i++) {
    if (format[i] === "%" && i + 1 < format.length) {
      const c = format[i + 1];
      if (c === "s" || c === "d" || c === "f") {
        psFormat += `{${valIdx++}}`;
        i++;
        continue;
      }
      if (c === "%") {
        psFormat += "%";
        i++;
        continue;
      }
    }
    if (format[i] === "\\" && i + 1 < format.length) {
      if (format[i + 1] === "n") {
        psFormat += "`n";
        i++;
        continue;
      }
      if (format[i + 1] === "t") {
        psFormat += "`t";
        i++;
        continue;
      }
    }
    psFormat += format[i];
  }
  if (psFormat.endsWith("`n")) psFormat = psFormat.slice(0, -2);
  if (valIdx >= 1 && vals.length > valIdx) {
    if (psFormat === "{0}") return "(" + joinQuotedPSArray(vals) + ")";
    const parts: string[] = [];
    for (let i = 0; i < vals.length; i += valIdx)
      parts.push("(" + psQuote(psFormat) + " -f " + joinQuotedPSArray(vals.slice(i, i + valIdx)) + ")");
    return "(" + parts.join(", ") + ")";
  }
  if (vals.length === 0) return "(" + psQuote(psFormat) + ")";
  return "(" + psQuote(psFormat) + " -f " + joinQuotedPSArray(vals) + ")";
};

const tr_jobs: Tr = () => "Get-Job";
const tr_fg: Tr = (args) => {
  if (args.length > 0 && args[0] !== "" && args[0][0] !== "-") return `Receive-Job -Id ${psQuote(args[0])} -Wait`;
  return "Get-Job | Select-Object -Last 1 | Receive-Job -Wait";
};
const tr_bg: Tr = (args) =>
  args.length > 0 ? "Get-Job -Id " + psQuote(args[0]) : "Get-Job | Where-Object { $_.State -eq 'Suspended' } | Resume-Job";
const tr_wait: Tr = (args) => (args.length === 0 ? "Get-Job | Wait-Job" : "Wait-Job -Id " + joinQuotedPSArray(args));
const tr_nohup: Tr = (args) => {
  if (args.length === 0) return "Start-Job -ScriptBlock {} | Out-Null";
  let out = "Start-Job -ScriptBlock { & " + psQuote(args[0]);
  for (let i = 1; i < args.length; i++) out += " " + psQuote(args[i]);
  return out + " } | Out-Null";
};
const tr_disown: Tr = (args) => (args.length > 0 ? `Remove-Job -Id ${psQuote(args[0])} -Force` : "Get-Job | Remove-Job -Force");

const tr_chown: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length < 2) return "Get-Acl";
  let owner = pa.operands[0];
  const colon = owner.indexOf(":");
  if (colon >= 0) owner = owner.slice(0, colon);
  const out: string[] = [];
  for (let i = 1; i < pa.operands.length; i++) out.push(`icacls ${psQuote(pa.operands[i])} /setowner ${psQuote(owner)}`);
  return out.join("; ");
};

const tr_umask: Tr = () => "Write-Warning 'umask has no Windows equivalent; NTFS uses ACLs, not a creation mask'";

const tr_time: Tr = (args) => {
  if (args.length === 0) return "Measure-Command {}";
  let out = "Measure-Command { & " + psQuote(args[0]);
  for (let i = 1; i < args.length; i++) out += " " + psQuote(args[i]);
  return out + " }";
};

const tr_zip: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length < 2) return "Compress-Archive";
  return `Compress-Archive -Path ${joinQuotedPSArray(pa.operands.slice(1))} -DestinationPath ${psQuote(pa.operands[0])} -Force`;
};

const tr_unzip: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return "Expand-Archive";
  let dest = ".";
  for (let i = 0; i < args.length; i++) if (args[i] === "-d" && i + 1 < args.length) dest = args[i + 1];
  return `Expand-Archive -Path ${psQuote(pa.operands[0])} -DestinationPath ${psQuote(dest)} -Force`;
};

const tr_gzip: Tr = (args) => {
  const pa = splitFlags(args);
  const decompress = hasFlag(pa, "-d", "--decompress");
  const keep = hasFlag(pa, "-k", "--keep");
  if (pa.operands.length === 0) return "";
  const file = pa.operands[0];
  let out: string;
  if (decompress) {
    const outFile = file.length > 3 && file.endsWith(".gz") ? file.slice(0, -3) : file + ".out";
    out =
      `$in=[IO.File]::OpenRead(${psQuote(file)}); $out=[IO.File]::Create(${psQuote(outFile)}); ` +
      "$gz=New-Object IO.Compression.GZipStream($in,[IO.Compression.CompressionMode]::Decompress); " +
      "$gz.CopyTo($out); $gz.Close(); $out.Close(); $in.Close()";
  } else {
    const outFile = file + ".gz";
    out =
      `$in=[IO.File]::OpenRead(${psQuote(file)}); $out=[IO.File]::Create(${psQuote(outFile)}); ` +
      "$gz=New-Object IO.Compression.GZipStream($out,[IO.Compression.CompressionMode]::Compress); " +
      "$in.CopyTo($gz); $gz.Close(); $out.Close(); $in.Close()";
  }
  if (!keep) out += "; Remove-Item " + psQuote(file);
  return out;
};

const tr_gunzip: Tr = (args) => tr_gzip(["-d", ...args]);
const tr_netstat: Tr = () => "Get-NetTCPConnection";

const tr_test: Tr = (rawArgs) => {
  const args = [...rawArgs];
  if (args.length > 0 && args[args.length - 1] === "]") args.pop();
  if (args.length === 2) {
    const [op, val] = args;
    if (op === "-e") return `(Test-Path ${psQuote(val)})`;
    if (op === "-f") return `(Test-Path ${psQuote(val)} -PathType Leaf)`;
    if (op === "-d") return `(Test-Path ${psQuote(val)} -PathType Container)`;
    if (op === "-z") return `([string]::IsNullOrEmpty(${psQuote(val)}))`;
    if (op === "-n") return `(-not [string]::IsNullOrEmpty(${psQuote(val)}))`;
    if (op === "!") return `(-not (${tr_test([val])}))`;
  }
  if (args.length === 3) {
    const [lhs, op, rhs] = args;
    if (op === "=" || op === "==") return `(${psQuote(lhs)} -ceq ${psQuote(rhs)})`;
    if (op === "!=") return `(${psQuote(lhs)} -cne ${psQuote(rhs)})`;
    if (["-eq", "-ne", "-lt", "-gt", "-le", "-ge"].includes(op)) return `(${psQuote(lhs)} ${op} ${psQuote(rhs)})`;
  }
  if (args.length === 1) return `(-not [string]::IsNullOrEmpty(${psQuote(args[0])}))`;
  return "$true";
};

const tr_stat: Tr = (args) =>
  args.length === 0 ? "Get-Item ." :
  args.length >= 3 && (args[0] === "-c" || args[0] === "--format") && (args[1] === "%s" || args[1] === "%n")
    ? "(Get-Item " + joinQuotedPSArray(args.slice(2)) + ")." + (args[1] === "%s" ? "Length" : "Name") : "Get-Item " + joinQuotedPSArray(args) + " | Format-List Name,Length,Mode,LastWriteTime,CreationTime";

const tr_readlink: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return "Get-Item .";
  if (hasFlag(pa, "-f", "--canonicalize")) return `(Resolve-Path ${psQuote(pa.operands[0])}).Path`;
  return `(Get-Item ${psQuote(pa.operands[0])}).Target`;
};

const tr_expr: Tr = (args) => args.join(" ");

const tr_seq: Tr = (args) => {
  const nums = args.filter((a) => a !== "" && a[0] !== "-");
  if (nums.length === 1) return "1.." + nums[0];
  if (nums.length === 2) return nums[0] + ".." + nums[1];
  if (nums.length >= 3) return `for ($i = ${nums[0]}; $i -le ${nums[2]}; $i += ${nums[1]}) { $i }`;
  return "1..10";
};

const tr_tac: Tr = (args) => {
  const pa = splitFlags(args);
  const prefix = pa.operands.length === 0 ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
  return prefix + "& { $l = @($input); [array]::Reverse($l); $l }";
};

const tr_rev: Tr = (args) => {
  const pa = splitFlags(args);
  const prefix = pa.operands.length === 0 ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
  return prefix + "ForEach-Object { $c = $_.ToCharArray(); [array]::Reverse($c); -join $c }";
};

const tr_nl: Tr = (args) => {
  const pa = splitFlags(args);
  const prefix = pa.operands.length === 0 ? "" : "Get-Content " + joinQuotedPS(pa.operands) + " | ";
  return prefix + '& { $i = 0; $input | ForEach-Object { $i++; "{0,6}`t{1}" -f $i, $_ } }';
};

const tr_base64: Tr = (args) => {
  const pa = splitFlags(args);
  const decode = hasFlag(pa, "-d", "--decode");
  if (pa.operands.length === 0) {
    if (decode) return "& { [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String((@($input) -join ''))) }";
    return '& { [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(((@($input) -join "`n") + "`n"))) }';
  }
  const f = psQuote(pa.operands[0]);
  if (decode) return `[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String((Get-Content ${f} -Raw).Trim()))`;
  return `[Convert]::ToBase64String([IO.File]::ReadAllBytes((Resolve-Path ${f})))`;
};

function hashSum(args: string[], algo: string): string {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return "Get-FileHash -Algorithm " + algo;
  return pa.operands
    .map((op) => `"$((Get-FileHash -Algorithm ${algo} ${psQuote(op)}).Hash.ToLower())  ${op}"`)
    .join("; ");
}
const tr_md5sum: Tr = (a) => hashSum(a, "MD5");
const tr_sha1sum: Tr = (a) => hashSum(a, "SHA1");
const tr_sha256sum: Tr = (a) => hashSum(a, "SHA256");
const tr_sha512sum: Tr = (a) => hashSum(a, "SHA512");
const tr_shasum: Tr = (args) => {
  let algo = "SHA1";
  const rest: string[] = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-a" && i + 1 < args.length) {
      algo = "SHA" + args[i + 1];
      i++;
    } else rest.push(args[i]);
  }
  return hashSum(rest, algo);
};

const tr_ping: Tr = (args) => {
  let out = "ping";
  let host = "";
  let counted = false;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-c" && i + 1 < args.length) {
      out += " -n " + args[i + 1];
      counted = true;
      i++;
    } else if (args[i].length > 2 && args[i].startsWith("-c")) {
      out += " -n " + args[i].slice(2);
      counted = true;
    } else if (args[i] !== "" && args[i][0] === "-") continue;
    else host = args[i];
  }
  if (!counted) out += " -t";
  if (host !== "") out += " " + psQuote(host);
  return out;
};

const tr_sudo: Tr = (args) => {
  let i = 0;
  while (i < args.length && args[i] !== "" && args[i][0] === "-") i++;
  if (i >= args.length) return "";
  return translateSimpleCommand(args[i], args.slice(i + 1), "bashToPs");
};

const tr_mktemp: Tr = (args) => {
  const pa = splitFlags(args);
  if (hasFlag(pa, "-d", "--directory"))
    return "(New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString()))).FullName";
  return "(New-TemporaryFile).FullName";
};

const tr_less: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return "Out-Host -Paging";
  return "Get-Content " + joinQuotedPS(pa.operands) + " | Out-Host -Paging";
};

const tr_printenv: Tr = (args) =>
  args.length === 0
    ? 'Get-ChildItem Env: | ForEach-Object { "{0}={1}" -f $_.Name, $_.Value }'
    : `[Environment]::GetEnvironmentVariable(${psQuote(args[0])})`;

const tr_free: Tr = () =>
  'Get-CimInstance Win32_OperatingSystem | ForEach-Object { "total {0} MB, free {1} MB" -f ' +
  "[int]($_.TotalVisibleMemorySize / 1024), [int]($_.FreePhysicalMemory / 1024) }";

const tr_lsof: Tr = () => "Get-NetTCPConnection | Format-Table -AutoSize";

const tr_nslookup: Tr = (args) => {
  const pa = splitFlags(args);
  return pa.operands.length === 0 ? "Resolve-DnsName" : "Resolve-DnsName " + psQuote(pa.operands[0]);
};

const tr_ifconfig: Tr = () => "Get-NetIPAddress | Format-Table -AutoSize";

const tr_ip: Tr = (args) => {
  if (args.length > 0 && ["a", "addr", "address"].includes(args[0])) return "Get-NetIPAddress | Format-Table -AutoSize";
  if (args.length > 0 && ["r", "route"].includes(args[0])) return "Get-NetRoute | Format-Table -AutoSize";
  return "ip " + joinQuotedPS(args);
};

const tr_traceroute: Tr = (args) => "tracert " + joinQuotedPS(args);

function serviceCommand(action: string, name: string): string {
  if (name.length > 8 && name.endsWith(".service")) name = name.slice(0, -8);
  if (action === "status" || action === "is-active") return "Get-Service " + psQuote(name);
  if (action === "start") return "Start-Service " + psQuote(name);
  if (action === "stop") return "Stop-Service " + psQuote(name);
  if (action === "restart" || action === "reload") return "Restart-Service " + psQuote(name);
  return "";
}

const tr_systemctl: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length > 0 && (pa.operands[0] === "list-units" || pa.operands[0] === "list-unit-files")) return "Get-Service";
  if (pa.operands.length >= 2) {
    const cmd = serviceCommand(pa.operands[0], pa.operands[1]);
    if (cmd !== "") return cmd;
  }
  return "systemctl " + joinQuotedPS(args);
};

const tr_service: Tr = (args) => {
  if (args.length >= 2) {
    const cmd = serviceCommand(args[1], args[0]);
    if (cmd !== "") return cmd;
  }
  return "service " + joinQuotedPS(args);
};

const tr_pgrep: Tr = (args) => {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return "Get-Process";
  return `Get-Process -Name ${psQuote(pa.operands[0])} -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id`;
};

const tr_pkill: Tr = (args) => {
  const pa = splitFlags(args);
  let out = "Stop-Process -Name";
  for (const op of pa.operands) out += " " + psQuote(op);
  if (hasFlag(pa, "-9") || hasFlag(pa, "-KILL")) out += " -Force";
  return out;
};

const tr_realpath: Tr = (args) => {
  const pa = splitFlags(args);
  return pa.operands.length === 0 ? "(Get-Location).Path" : `(Resolve-Path ${psQuote(pa.operands[0])}).Path`;
};

const tr_open: Tr = (args) => "Start-Process " + joinQuotedPS(args);

const pkgArgPS = (s: string) => (s !== "" && s[0] !== "$" && /^[A-Za-z0-9._+-]+$/.test(s) ? s : psQuote(s));

const wingetFor = (verb: string, pkgs: string[]): string => {
  if (pkgs.length <= 1) return `winget ${verb}` + (pkgs.length ? " " + pkgArgPS(pkgs[0]) : "");
  return pkgs.map(psQuote).join(",") + ` | ForEach-Object { winget ${verb} $_ }`;
};

const trPackageManager = (name: string, args: string[]): string => {
  const pa = splitFlags(args);
  if (pa.operands.length === 0) return name + (args.length ? " " + joinQuotedPS(args) : "");
  const verb = pa.operands[0];
  const pkgs = pa.operands.slice(1);
  if (["install", "add", "reinstall"].includes(verb)) return wingetFor("install", pkgs);
  if (["remove", "uninstall", "purge", "rm", "delete"].includes(verb)) return wingetFor("uninstall", pkgs);
  if (verb === "update") return "winget source update";
  if (["upgrade", "full-upgrade", "dist-upgrade"].includes(verb))
    return pkgs.length === 0 ? "winget upgrade --all" : wingetFor("upgrade", pkgs);
  if (verb === "search" || verb === "find") return wingetFor("search", pkgs);
  if (verb === "list") return "winget list";
  if (verb === "show" || verb === "info") return wingetFor("show", pkgs);
  return name + " " + joinQuotedPS(args);
};

const tr_apt: Tr = (args) => trPackageManager("apt", args);
const tr_apt_get: Tr = (args) => trPackageManager("apt-get", args);
const tr_brew: Tr = (args) => trPackageManager("brew", args);

let packageTarget: "apt" | "brew" = "apt";
export function setPackageTarget(target: "apt" | "brew"): void {
  packageTarget = target;
}

const UNIX_PACKAGE_NAMES: Record<string, string> = {
  "git.git": "git",
  "microsoft.visualstudiocode": "code",
  "python.python.3": "python3",
  "openjs.nodejs": "nodejs",
  "openjs.nodejs.lts": "nodejs",
  "curl.curl": "curl",
  "gnu.wget": "wget",
  "vim.vim": "vim",
  "7zip.7zip": "p7zip",
  "jqlang.jq": "jq",
  "docker.dockerdesktop": "docker",
};
const unixPackageName = (id: string): string => {
  const l = lower(id);
  if (l.startsWith("python.python.3.")) return "python3";
  return UNIX_PACKAGE_NAMES[l] ?? id;
};

const rtr_winget: Tr = (args) => {
  const pos: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const l = lower(args[i]);
    const isFlag = args[i].length > 1 && args[i][0] === "-";
    if (l === "--id" || l === "--name" || l === "--query" || l === "-q") {
      if (i + 1 < args.length) pos.push(args[++i]);
    } else if (["--source", "-s", "--version", "-v", "--scope", "--location", "-l", "--override"].includes(l)) {
      i++;
    } else if (!isFlag) {
      pos.push(args[i]);
    }
  }
  const all = args.some((a) => lower(a) === "--all");
  if (pos.length === 0 && !all) return "winget " + joinQuotedSh(args);
  const verb = pos.length === 0 ? "upgrade" : lower(pos[0]);
  const pkgs = pos.slice(pos.length === 0 ? 0 : 1).map(unixPackageName);
  const list = joinQuotedSh(pkgs);
  const space = pkgs.length === 0 ? "" : " ";
  if (packageTarget === "brew") {
    if (verb === "install") return "brew install" + space + list;
    if (verb === "uninstall" || verb === "remove") return "brew uninstall" + space + list;
    if (verb === "upgrade" || verb === "update") return "brew upgrade" + space + list;
    if (verb === "source" && pkgs.length > 0 && lower(pkgs[0]) === "update") return "brew update";
    if (verb === "search") return "brew search" + space + list;
    if (verb === "list") return "brew list";
    if (verb === "show") return "brew info" + space + list;
    return "winget " + joinQuotedSh(args);
  }
  if (verb === "install") return "sudo apt install -y" + space + list;
  if (verb === "uninstall" || verb === "remove") return "sudo apt remove -y" + space + list;
  if (verb === "upgrade" || verb === "update") {
    if (all || (pkgs.length === 0 && verb === "update")) return "sudo apt upgrade -y";
    if (pkgs.length === 0) return "apt list --upgradable";
    return "sudo apt install --only-upgrade -y " + list;
  }
  if (verb === "source" && pkgs.length > 0 && lower(pkgs[0]) === "update") return "sudo apt update";
  if (verb === "search") return "apt search" + space + list;
  if (verb === "list") return "apt list --installed";
  if (verb === "show") return "apt show" + space + list;
  return "winget " + joinQuotedSh(args);
};

const bashToPowerShellTable: Record<string, Tr> = {
  apt: tr_apt, "apt-get": tr_apt_get, brew: tr_brew,
  ls: tr_ls, dir: tr_ls, cat: tr_cat, rm: tr_rm, cp: tr_cp, mv: tr_mv, mkdir: tr_mkdir, rmdir: tr_rmdir,
  touch: tr_touch, grep: tr_grep, find: tr_find, ps: tr_ps, kill: tr_kill, pwd: tr_pwd, true: tr_true, false: tr_false, echo: tr_echo,
  head: tr_head, tail: tr_tail, wc: tr_wc, clear: tr_clear, cls: tr_clear, which: tr_which, export: tr_export,
  env: tr_env, du: tr_du, df: tr_df, whoami: tr_whoami, hostname: tr_hostname, date: tr_date, sleep: tr_sleep,
  chmod: tr_chmod, history: tr_history, alias: tr_alias, cd: tr_cd, tar: tr_tar, curl: tr_curl, wget: tr_wget,
  top: tr_top, sort: tr_sort, paste: tr_paste, uniq: tr_uniq, diff: tr_diff, ln: tr_ln, tee: tr_tee, basename: tr_basename,
  dirname: tr_dirname, id: tr_id, uptime: tr_uptime, uname: tr_uname, nproc: tr_nproc, type: tr_type, man: tr_man,
  tac: tr_tac, rev: tr_rev, nl: tr_nl, base64: tr_base64, md5sum: tr_md5sum, sha1sum: tr_sha1sum,
  sha256sum: tr_sha256sum, sha512sum: tr_sha512sum, shasum: tr_shasum, ping: tr_ping, sudo: tr_sudo,
  mktemp: tr_mktemp, less: tr_less, more: tr_less, printenv: tr_printenv, free: tr_free, lsof: tr_lsof,
  nslookup: tr_nslookup, dig: tr_nslookup, ifconfig: tr_ifconfig, ip: tr_ip, traceroute: tr_traceroute,
  systemctl: tr_systemctl, service: tr_service, pgrep: tr_pgrep, pkill: tr_pkill, realpath: tr_realpath,
  open: tr_open, "xdg-open": tr_open, killall: tr_killall, read: tr_read, cut: tr_cut, tr: tr_tr, sed: tr_sed,
  awk: tr_awk, xargs: tr_xargs, printf: tr_printf, seq: tr_seq, jobs: tr_jobs, fg: tr_fg, bg: tr_bg, wait: tr_wait,
  nohup: tr_nohup, disown: tr_disown, chown: tr_chown, umask: tr_umask, time: tr_time, zip: tr_zip,
  unzip: tr_unzip, gzip: tr_gzip, gunzip: tr_gunzip, netstat: tr_netstat, unset: tr_unset, source: tr_source,
  ".": tr_source, test: tr_test, "[": tr_test, stat: tr_stat, readlink: tr_readlink, expr: tr_expr,
};

function psPositionals(args: string[], valueParams: string[]): string[] {
  const out: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if (a.length > 1 && a[0] === "-" && !isDigit(a[1])) {
      if (valueParams.includes(lower(a))) i++;
      continue;
    }
    out.push(a);
  }
  return out;
}

function psArg(args: string[], name: string, valueParams: string[], position: number): string {
  const v = psParamValue(args, name);
  if (v !== "") return v;
  const pos = psPositionals(args, valueParams);
  return position < pos.length ? pos[position] : "";
}

const rtr_get_childitem: Tr = (args) => {
  for (const a of args) if (lower(a) === "env:") return "env";
  const recurse = hasPSFlag(args, "-Recurse");
  const force = hasPSFlag(args, "-Force");
  const filter = psParamValue(args, "-Filter");
  if (filter !== "") {
    const path = psParamValue(args, "-Path");
    return `find ${path === "" ? "." : shQuote(path)} -name ${shQuote(filter)}`;
  }
  let out = "ls";
  if (force) out += " -a";
  if (recurse) out += " -R";
  for (const a of args) {
    if (a === "" || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
};

const rtr_get_content: Tr = (args) => {
  const totalCount = psParamValue(args, "-TotalCount");
  const tail = psParamValue(args, "-Tail");
  const follow = hasPSFlag(args, "-Wait");
  const paths: string[] = [];
  for (let i = 0; i < args.length; i++) {
    const l = lower(args[i]);
    if (l === "-totalcount" || l === "-tail") {
      i++;
      continue;
    }
    if (args[i] === "" || args[i][0] === "-") continue;
    paths.push(args[i]);
  }
  let out: string;
  if (totalCount !== "") out = "head -n " + totalCount;
  else if (tail !== "") out = "tail -n " + tail + (follow ? " -f" : "");
  else out = "cat";
  for (const p of paths) out += " " + shQuote(p);
  return out;
};

const rtr_remove_item: Tr = (args) => {
  let out = "rm";
  if (hasPSFlag(args, "-Recurse")) out += " -r";
  if (hasPSFlag(args, "-Force")) out += " -f";
  for (const a of args) {
    if (a === "" || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
};

const rtr_rmdir: Tr = (args) => {
  let out = "rmdir";
  for (const a of args) {
    if (a === "" || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
};

const rtr_copy_item: Tr = (args) => {
  let out = "cp";
  if (hasPSFlag(args, "-Recurse")) out += " -r";
  for (const a of args) {
    if (a === "" || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
};

const rtr_move_item: Tr = (args) => "mv " + joinQuotedSh(args);

const rtr_new_item: Tr = (args) => {
  const itemType = psParamValue(args, "-ItemType");
  const paths: string[] = [];
  for (let i = 0; i < args.length; i++) {
    if (lower(args[i]) === "-itemtype") {
      i++;
      continue;
    }
    if (args[i] === "" || args[i][0] === "-") continue;
    paths.push(args[i]);
  }
  let out = lower(itemType) === "directory" ? "mkdir" : "touch";
  for (const p of paths) out += " " + shQuote(p);
  return out;
};

const rtr_select_string: Tr = (args) => {
  const invert = hasPSFlag(args, "-NotMatch");
  const caseSensitive = hasPSFlag(args, "-CaseSensitive");
  let pattern = psParamValue(args, "-Pattern");
  let pathArg = psParamValue(args, "-Path");
  const pos = psPositionals(args, ["-pattern", "-path"]);
  let next = 0;
  if (pattern === "" && next < pos.length) pattern = pos[next++];
  if (pathArg === "" && next < pos.length) pathArg = pos[next++];
  let out = "grep";
  if (!caseSensitive) out += " -i";
  if (invert) out += " -v";
  if (pattern !== "") out += " " + shQuote(pattern);
  if (pathArg !== "") for (const item of pathArg.split(",")) if (item !== "") out += " " + shQuote(item);
  return out;
};

const rtr_get_process: Tr = () => "ps";

const rtr_stop_process: Tr = (args) => {
  const force = hasPSFlag(args, "-Force");
  let id = psParamValue(args, "-Id");
  if (id === "") for (const a of args) if (a !== "" && a[0] !== "-") { id = a; break; }
  let out = "kill";
  if (force) out += " -9";
  if (id !== "") out += " " + shQuote(id);
  return out;
};

const rtr_get_location: Tr = () => "pwd";
const rtr_write_output: Tr = (args) => "echo " + joinQuotedSh(args);

const rtr_measure_object: Tr = (args) => {
  if (hasPSFlag(args, "-Word")) return "wc -w";
  if (hasPSFlag(args, "-Character")) return "wc -m";
  return "wc -l";
};

const rtr_clear_host: Tr = () => "clear";
const rtr_get_command: Tr = (args) => "which " + joinQuotedSh(args);
const rtr_get_psdrive: Tr = () => "df";
const rtr_whoami: Tr = () => "whoami";
const rtr_get_date: Tr = () => "date";
const rtr_start_sleep: Tr = (args) => {
  const seconds = psParamValue(args, "-Seconds");
  return "sleep " + (seconds === "" ? joinQuotedSh(args) : shQuote(seconds));
};
const rtr_get_history: Tr = () => "history";
const rtr_get_alias: Tr = () => "alias";
const rtr_set_alias: Tr = (args) => (args.length < 2 ? "alias " + joinQuotedSh(args) : "alias " + args[0] + "=" + shQuote(args[1]));

const rtr_test_path: Tr = (args) => {
  const type = lower(psParamValue(args, "-PathType"));
  const pos = psPositionals(args, ["-pathtype"]);
  let path = psParamValue(args, "-Path");
  if (path === "" && pos.length > 0) path = pos[0];
  const flag = type === "container" ? "-d" : type === "leaf" ? "-f" : "-e";
  return `test ${flag} ${shQuote(path)}`;
};

const rtr_set_location: Tr = (args) => {
  const path = psArg(args, "-Path", ["-path", "-literalpath"], 0);
  return path === "" ? "cd" : "cd " + shQuote(path);
};

function writeContent(args: string[], redirect: string): string {
  const pos = psPositionals(args, ["-path", "-value", "-encoding", "-literalpath"]);
  let path = psParamValue(args, "-Path");
  let value = psParamValue(args, "-Value");
  if (path === "" && pos.length > 0) path = pos[0];
  const noPath = psParamValue(args, "-Path") === "";
  if (value === "" && pos.length > (noPath ? 1 : 0)) value = pos[noPath ? 1 : 0];
  let out = value !== "" ? `printf '%s\\n' ${shQuote(value)} ` : "cat ";
  out += `${redirect} ${shQuote(path)}`;
  return out;
}
const rtr_set_content: Tr = (a) => writeContent(a, ">");
const rtr_add_content: Tr = (a) => writeContent(a, ">>");

const rtr_out_file: Tr = (args) => {
  const pos = psPositionals(args, ["-filepath", "-encoding", "-width"]);
  let path = psParamValue(args, "-FilePath");
  if (path === "" && pos.length > 0) path = pos[0];
  return `cat ${hasPSFlag(args, "-Append") ? ">>" : ">"} ${shQuote(path)}`;
};

const rtr_clear_content: Tr = (args) => ": > " + shQuote(psArg(args, "-Path", ["-path"], 0));

const rtr_rename_item: Tr = (args) => {
  const path = psArg(args, "-Path", ["-path", "-newname"], 0);
  let newName = psParamValue(args, "-NewName");
  if (newName === "") {
    const pos = psPositionals(args, ["-path", "-newname"]);
    if (pos.length > 1) newName = pos[1];
  }
  return `mv ${shQuote(path)} ${shQuote(newName)}`;
};

const rtr_resolve_path: Tr = (args) => "realpath " + shQuote(psArg(args, "-Path", ["-path"], 0));

const rtr_join_path: Tr = (args) => {
  const pos = psPositionals(args, ["-path", "-childpath"]);
  let path = psParamValue(args, "-Path");
  let child = psParamValue(args, "-ChildPath");
  let next = 0;
  if (path === "" && next < pos.length) path = pos[next++];
  if (child === "" && next < pos.length) child = pos[next++];
  while (path !== "" && path[path.length - 1] === "/") path = path.slice(0, -1);
  return "printf '%s\\n' " + shQuote(path + "/" + child);
};

const rtr_split_path: Tr = (args) => {
  const path = psArg(args, "-Path", ["-path"], 0);
  return (hasPSFlag(args, "-Leaf") ? "basename " : "dirname ") + shQuote(path);
};

const rtr_invoke_webrequest: Tr = (args) => {
  const uri = psArg(args, "-Uri", ["-uri", "-outfile", "-method", "-body"], 0);
  const out = psParamValue(args, "-OutFile");
  const method = psParamValue(args, "-Method");
  const body = psParamValue(args, "-Body");
  let s = "curl -sSL";
  if (method !== "" && lower(method) !== "get") s += " -X " + method;
  if (body !== "") s += " -d " + shQuote(body);
  if (out !== "") s += " -o " + shQuote(out);
  return s + " " + shQuote(uri);
};

const rtr_get_filehash: Tr = (args) => {
  const algo = lower(psParamValue(args, "-Algorithm"));
  const path = psArg(args, "-Path", ["-path", "-algorithm"], 0);
  if (algo === "md5") return "openssl md5 " + shQuote(path);
  if (algo === "sha1") return "shasum -a 1 " + shQuote(path);
  if (algo === "sha512") return "shasum -a 512 " + shQuote(path);
  return "shasum -a 256 " + shQuote(path);
};

const rtr_select_object: Tr = (args) => {
  const first = psParamValue(args, "-First");
  const last = psParamValue(args, "-Last");
  if (first !== "") return "head -n " + shQuote(first);
  if (last !== "") return "tail -n " + shQuote(last);
  if (hasPSFlag(args, "-Unique")) return "uniq";
  return "cat";
};

const rtr_sort_object: Tr = (args) => {
  let out = "sort";
  if (hasPSFlag(args, "-Descending")) out += " -r";
  if (hasPSFlag(args, "-Unique")) out += " -u";
  return out;
};

const rtr_get_item: Tr = (args) => "ls -ld " + shQuote(psArg(args, "-Path", ["-path"], 0));
const rtr_get_help: Tr = (args) => "man " + joinQuotedSh(args);
const rtr_passthrough_cat: Tr = () => "cat";
const rtr_out_null: Tr = () => "cat > /dev/null";
const rtr_get_random: Tr = () => "awk 'BEGIN{srand(); print int(rand()*2147483647)}'";
const rtr_test_connection: Tr = (args) => {
  const host = psArg(args, "-ComputerName", ["-computername", "-count"], 0);
  const count = psParamValue(args, "-Count");
  return `ping -c ${count === "" ? "4" : count} ${shQuote(host)}`;
};
const rtr_resolve_dnsname: Tr = (args) => "nslookup " + shQuote(psArg(args, "-Name", ["-name"], 0));
const rtr_tee_object: Tr = (args) => {
  const path = psArg(args, "-FilePath", ["-filepath"], 0);
  return "tee " + (hasPSFlag(args, "-Append") ? "-a " : "") + shQuote(path);
};
const rtr_get_unique: Tr = () => "uniq";
const rtr_invoke_expression: Tr = (args) => "eval " + joinQuotedSh(args);
const rtr_get_uptime: Tr = () => "uptime";
const rtr_get_volume: Tr = () => "df -h";
const rtr_write_host: Tr = (args) => {
  const rest: string[] = [];
  for (const a of args) {
    const l = lower(a);
    if (l === "-nonewline" || l === "-object") continue;
    if (a !== "" && a[0] === "-" && a.length > 1 && !isDigit(a[1])) continue;
    rest.push(a);
  }
  return "echo " + (hasPSFlag(args, "-NoNewline") ? "-n " : "") + joinQuotedSh(rest);
};
const rtr_new_directory: Tr = (args) => "mkdir -p " + shQuote(psArg(args, "-Path", ["-path"], 0));

const powerShellToBashTable: Record<string, Tr> = {
  "test-path": rtr_test_path, "set-location": rtr_set_location, sl: rtr_set_location,
  "set-content": rtr_set_content, sc: rtr_set_content, "add-content": rtr_add_content, ac: rtr_add_content,
  "out-file": rtr_out_file, "clear-content": rtr_clear_content, "rename-item": rtr_rename_item, rni: rtr_rename_item,
  "resolve-path": rtr_resolve_path, rvpa: rtr_resolve_path, "join-path": rtr_join_path, "split-path": rtr_split_path,
  "invoke-webrequest": rtr_invoke_webrequest, iwr: rtr_invoke_webrequest, "invoke-restmethod": rtr_invoke_webrequest,
  irm: rtr_invoke_webrequest, "get-filehash": rtr_get_filehash, "select-object": rtr_select_object,
  select: rtr_select_object, "sort-object": rtr_sort_object, "get-item": rtr_get_item, gi: rtr_get_item,
  "get-help": rtr_get_help, "format-table": rtr_passthrough_cat, ft: rtr_passthrough_cat,
  "format-list": rtr_passthrough_cat, fl: rtr_passthrough_cat, "out-host": rtr_passthrough_cat,
  "out-string": rtr_passthrough_cat, "out-null": rtr_out_null, "get-random": rtr_get_random,
  "test-connection": rtr_test_connection, "resolve-dnsname": rtr_resolve_dnsname, "tee-object": rtr_tee_object,
  "get-unique": rtr_get_unique, "invoke-expression": rtr_invoke_expression, iex: rtr_invoke_expression,
  "get-uptime": rtr_get_uptime, "get-volume": rtr_get_volume, "write-host": rtr_write_host,
  cpi: rtr_copy_item, mi: rtr_move_item, ni: rtr_new_item, del: rtr_remove_item, erase: rtr_remove_item,
  rd: rtr_rmdir, md: rtr_new_directory, gl: rtr_get_location, measure: rtr_measure_object,
  "get-childitem": rtr_get_childitem, dir: rtr_get_childitem, gci: rtr_get_childitem,
  "get-content": rtr_get_content, gc: rtr_get_content, "remove-item": rtr_remove_item, ri: rtr_remove_item,
  "copy-item": rtr_copy_item, "move-item": rtr_move_item, "new-item": rtr_new_item,
  "select-string": rtr_select_string, sls: rtr_select_string, "get-process": rtr_get_process, gps: rtr_get_process,
  "stop-process": rtr_stop_process, kill: rtr_stop_process, "get-location": rtr_get_location, pwd: rtr_get_location,
  "write-output": rtr_write_output, echo: rtr_write_output, "measure-object": rtr_measure_object,
  "clear-host": rtr_clear_host, cls: rtr_clear_host, clear: rtr_clear_host, "get-command": rtr_get_command,
  gcm: rtr_get_command, "get-psdrive": rtr_get_psdrive, whoami: rtr_whoami, "get-date": rtr_get_date,
  "start-sleep": rtr_start_sleep, sleep: rtr_start_sleep, "get-history": rtr_get_history,
  "get-alias": rtr_get_alias, "set-alias": rtr_set_alias, winget: rtr_winget,
};

const crossPlatform: string[] = [
  "git", "gh", "glab", "svn", "hg",
  "docker", "docker-compose", "podman", "kubectl", "helm", "minikube", "kind", "terraform",
  "tofu", "ansible", "ansible-playbook", "vagrant", "packer",
  "node", "npm", "npx", "pnpm", "yarn", "bun", "bunx", "deno", "tsc", "ts-node", "tsx", "eslint",
  "prettier", "vite", "next", "nuxt", "ng", "vue", "svelte-kit", "astro", "turbo", "nx", "jest",
  "vitest", "playwright", "cypress",
  "python", "python3", "pip", "pip3", "pipx", "uv", "poetry", "conda", "pytest", "black", "ruff",
  "jupyter",
  "ruby", "gem", "bundle", "rails", "go", "cargo", "rustc", "rustup", "java", "javac", "jar",
  "mvn", "gradle", "dotnet", "php", "composer", "perl", "lua", "dart", "flutter", "swift", "kotlin",
  "scala", "sbt", "elixir", "mix", "cmake", "ninja", "make", "gcc", "g++", "clang", "clang++",
  "meson", "bazel",
  "curl", "ssh", "scp", "sftp", "ssh-keygen", "ssh-add", "rsync", "openssl", "nmap", "telnet",
  "hostname", "whoami",
  "aws", "az", "gcloud", "firebase", "vercel", "netlify", "wrangler", "flyctl", "fly", "heroku",
  "supabase", "railway", "doctl", "gsutil",
  "jq", "yq", "sqlite3", "psql", "mysql", "mongosh", "redis-cli", "ffmpeg", "ffprobe", "magick",
  "yt-dlp", "pandoc", "7z", "7za", "tar",
  "code", "vim", "nvim", "nano", "emacs", "claude", "ollama", "codex",
  "adb", "fastboot", "xcodebuild", "pod",
  "tmux", "htop", "btop", "fzf", "rg", "fd", "bat", "delta", "hugo", "jekyll", "mkcert", "ngrok",
];
const crossPlatformSet = new Set(crossPlatform);

function passThrough(name: string, args: string[], ps: boolean): string {
  let out = name;
  for (const a of args) {
    const plain = a !== "" && /^[A-Za-z0-9_./:@=+,%-]+$/.test(a);
    out += " " + (plain ? a : ps ? psQuote(a) : shQuote(a));
  }
  return out;
}

const has = (t: Record<string, Tr>, k: string) => Object.prototype.hasOwnProperty.call(t, k);

export function translateSimpleCommand(name: string, args: string[], dir: Direction): string {
  if (dir === "bashToPs") {
    if (has(bashToPowerShellTable, name)) return bashToPowerShellTable[name](args);
    if (crossPlatformSet.has(name)) return passThrough(name, args, true);
    return [name, ...args.map(psQuote)].join(" ");
  }
  const l = lower(name);
  if (has(powerShellToBashTable, l)) return powerShellToBashTable[l](args);
  if (crossPlatformSet.has(l)) return passThrough(name, args, false);
  return [name, ...args.map(shQuote)].join(" ");
}

export function knownCommands(dir: Direction): string[] {
  const table = dir === "bashToPs" ? bashToPowerShellTable : powerShellToBashTable;
  return [...Object.keys(table), ...crossPlatform];
}
