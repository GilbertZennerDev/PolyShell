"use strict";
var __defProp = Object.defineProperty;
var __getOwnPropDesc = Object.getOwnPropertyDescriptor;
var __getOwnPropNames = Object.getOwnPropertyNames;
var __hasOwnProp = Object.prototype.hasOwnProperty;
var __export = (target, all) => {
  for (var name in all)
    __defProp(target, name, { get: all[name], enumerable: true });
};
var __copyProps = (to, from, except, desc) => {
  if (from && typeof from === "object" || typeof from === "function") {
    for (let key of __getOwnPropNames(from))
      if (!__hasOwnProp.call(to, key) && key !== except)
        __defProp(to, key, { get: () => from[key], enumerable: !(desc = __getOwnPropDesc(from, key)) || desc.enumerable });
  }
  return to;
};
var __toCommonJS = (mod) => __copyProps(__defProp({}, "__esModule", { value: true }), mod);

var translator_exports = {};
__export(translator_exports, {
  knownCommands: () => knownCommands,
  translateLine: () => translateLine
});
module.exports = __toCommonJS(translator_exports);
function psQuote(value) {
  if (value.startsWith("$")) return value;
  return `"${value.replace(/"/g, '""')}"`;
}
function shQuote(value) {
  if (value.startsWith("$")) return value;
  if (!/[\s'"|&;()<>$]/.test(value)) return value;
  return `'${value.replace(/'/g, "'\\''")}'`;
}
function joinQuotedPS(args, start = 0) {
  return args.slice(start).map(psQuote).join(" ");
}
function joinQuotedSh(args, start = 0) {
  return args.slice(start).map(shQuote).join(" ");
}
function splitFlags(args) {
  const flags = [];
  const operands = [];
  for (const a of args) {
    if (a.length > 1 && a[0] === "-" && a !== "-") flags.push(a);
    else operands.push(a);
  }
  return { flags, operands };
}
function hasFlag(pa, shortName, longName = "") {
  for (const f of pa.flags) {
    if (f === shortName || longName && f === longName) return true;
    if (shortName.length === 2 && f.length > 1 && f[0] === "-" && f[1] !== "-") {
      if (f.includes(shortName[1])) return true;
    }
  }
  return false;
}
function hasPSFlag(args, name) {
  const lname = name.toLowerCase();
  return args.some((a) => a.toLowerCase() === lname);
}
function psParamValue(args, name) {
  const lname = name.toLowerCase();
  for (let i = 0; i < args.length; i++) {
    if (args[i].toLowerCase() === lname && i + 1 < args.length) return args[i + 1];
  }
  return "";
}
function tr_ls(args) {
  const pa = splitFlags(args);
  const all = hasFlag(pa, "-a", "--all");
  const longFmt = hasFlag(pa, "-l");
  const recurse = hasFlag(pa, "-R", "--recursive");
  let out = "Get-ChildItem";
  if (all) out += " -Force";
  if (recurse) out += " -Recurse";
  for (const op of pa.operands) out += " " + psQuote(op);
  if (longFmt) out += " | Format-Table -AutoSize";
  return out;
}
var tr_cat = (args) => "Get-Content " + joinQuotedPS(args);
function tr_rm(args) {
  const pa = splitFlags(args);
  const recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
  const force = hasFlag(pa, "-f") || hasFlag(pa, "--force");
  let out = "Remove-Item";
  if (recurse) out += " -Recurse";
  if (force) out += " -Force";
  for (const op of pa.operands) out += " " + psQuote(op);
  return out;
}
function tr_cp(args) {
  const pa = splitFlags(args);
  const recurse = hasFlag(pa, "-r") || hasFlag(pa, "-R") || hasFlag(pa, "--recursive");
  let out = "Copy-Item";
  if (recurse) out += " -Recurse";
  for (const op of pa.operands) out += " " + psQuote(op);
  return out;
}
var tr_mv = (args) => "Move-Item " + joinQuotedPS(args);
function tr_mkdir(args) {
  const pa = splitFlags(args);
  let out = "New-Item -ItemType Directory -Force";
  for (const op of pa.operands) out += " " + psQuote(op);
  return out;
}
var tr_rmdir = (args) => "Remove-Item -Recurse -Force " + joinQuotedPS(args);
function tr_touch(args) {
  return args.map(
    (a) => `if (Test-Path ${psQuote(a)}) { (Get-Item ${psQuote(a)}).LastWriteTime = Get-Date } else { New-Item -ItemType File ${psQuote(
      a
    )} | Out-Null }`
  ).join("; ");
}
function tr_grep(args) {
  const pa = splitFlags(args);
  const ignoreCase = hasFlag(pa, "-i", "--ignore-case");
  const invert = hasFlag(pa, "-v", "--invert-match");
  if (pa.operands.length === 0) return "Select-String" + (ignoreCase ? " -CaseSensitive:$false" : "");
  const pattern = pa.operands[0];
  let out = "Select-String -Pattern " + psQuote(pattern);
  if (invert) out += " -NotMatch";
  if (!ignoreCase) out += " -CaseSensitive";
  if (pa.operands.length > 1) {
    out += " -Path " + pa.operands.slice(1).map(psQuote).join(",");
  }
  return out;
}
function tr_find(args) {
  let path = ".";
  let namePattern = "*";
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-name" && i + 1 < args.length) namePattern = args[i + 1];
    else if (args[i][0] !== "-") path = args[i];
  }
  return `Get-ChildItem -Path ${psQuote(path)} -Recurse -Filter ${psQuote(namePattern)}`;
}
var tr_ps = () => "Get-Process";
function tr_kill(args) {
  let out = "Stop-Process";
  for (const a of args) {
    if (a.startsWith("-9") || a === "-KILL" || a === "-SIGKILL") out += " -Force";
    else if (a[0] !== "-") out += " -Id " + psQuote(a);
  }
  return out;
}
var tr_pwd = () => "Get-Location";
var tr_echo = (args) => "Write-Output " + joinQuotedPS(args);
function tr_head(args) {
  const pa = splitFlags(args);
  let n = 10;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-n" && i + 1 < args.length) n = parseInt(args[i + 1], 10);
    else if (args[i].startsWith("-") && args[i].length > 1 && /\d/.test(args[i][1])) n = parseInt(args[i].slice(1), 10);
  }
  let out = "Get-Content";
  for (const op of pa.operands) out += " " + psQuote(op);
  out += " -TotalCount " + n;
  return out;
}
function tr_tail(args) {
  const pa = splitFlags(args);
  let n = 10;
  const follow = hasFlag(pa, "-f", "--follow");
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-n" && i + 1 < args.length) n = parseInt(args[i + 1], 10);
    else if (args[i].startsWith("-") && args[i].length > 1 && /\d/.test(args[i][1])) n = parseInt(args[i].slice(1), 10);
  }
  let out = "Get-Content";
  for (const op of pa.operands) out += " " + psQuote(op);
  out += " -Tail " + n;
  if (follow) out += " -Wait";
  return out;
}
function tr_wc(args) {
  const pa = splitFlags(args);
  const lines = hasFlag(pa, "-l", "--lines");
  const words = hasFlag(pa, "-w", "--words");
  let out = "Get-Content";
  for (const op of pa.operands) out += " " + psQuote(op);
  out += " | Measure-Object";
  if (lines) out += " -Line";
  else if (words) out += " -Word";
  else out += " -Line -Word -Character";
  return out;
}
var tr_clear = () => "Clear-Host";
var tr_which = (args) => "Get-Command " + joinQuotedPS(args) + " | Select-Object -ExpandProperty Source";
function tr_export(args) {
  const parts = [];
  for (const a of args) {
    const eq = a.indexOf("=");
    if (eq === -1) continue;
    const key = a.slice(0, eq);
    const val = a.slice(eq + 1).replace(/"/g, '""');
    parts.push(`$env:${key} = "${val}"`);
  }
  return parts.join("; ");
}
var tr_env = () => "Get-ChildItem Env:";
var tr_du = (args) => {
  const path = args.length === 0 ? "." : args[args.length - 1];
  return "Get-ChildItem " + psQuote(path) + " -Recurse | Measure-Object -Property Length -Sum";
};
var tr_df = () => "Get-PSDrive -PSProvider FileSystem";
var tr_whoami = () => "whoami";
var tr_hostname = () => "$env:COMPUTERNAME";
var tr_date = () => "Get-Date";
var tr_sleep = (args) => "Start-Sleep -Seconds " + joinQuotedPS(args);
var tr_chmod = () => "# chmod has no direct Windows equivalent; skipped";
var tr_history = () => "Get-History";
function tr_alias(args) {
  if (args.length === 0) return "Get-Alias";
  const parts = [];
  for (const a of args) {
    const eq = a.indexOf("=");
    if (eq !== -1) parts.push(`Set-Alias ${psQuote(a.slice(0, eq))} ${psQuote(a.slice(eq + 1))}`);
  }
  return parts.join("; ");
}
var tr_cd = (args) => args.length === 0 ? "Set-Location $HOME" : "Set-Location " + joinQuotedPS(args);
function tr_tar(args) {
  let extract = false;
  let create = false;
  let archive = "";
  const files = [];
  for (let i = 0; i < args.length; i++) {
    const flags = args[i].startsWith("-") ? args[i].slice(1) : args[i];
    const isFlagBundle = flags.length > 0 && /^[xctvzjJf]+$/.test(flags);
    if (isFlagBundle) {
      for (const c of flags) {
        if (c === "x") extract = true;
        else if (c === "c") create = true;
        else if (c === "f" && i + 1 < args.length) archive = args[++i];
      }
    } else {
      files.push(args[i]);
    }
  }
  if (extract && archive) return "Expand-Archive -Path " + psQuote(archive) + " -DestinationPath .";
  if (create && archive)
    return "Compress-Archive -Path " + files.map(psQuote).join(",") + " -DestinationPath " + psQuote(archive);
  return "tar " + joinQuotedPS(args);
}
function tr_curl(args) {
  let url = "";
  let outFile = "";
  for (let i = 0; i < args.length; i++) {
    if ((args[i] === "-o" || args[i] === "--output") && i + 1 < args.length) outFile = args[++i];
    else if (args[i] && args[i][0] !== "-") url = args[i];
  }
  let out = "Invoke-WebRequest -Uri " + psQuote(url);
  if (outFile) out += " -OutFile " + psQuote(outFile);
  return out;
}
function tr_wget(args) {
  let url = "";
  let outFile = "";
  for (let i = 0; i < args.length; i++) {
    if ((args[i] === "-O" || args[i] === "--output-document") && i + 1 < args.length) outFile = args[++i];
    else if (args[i] && args[i][0] !== "-") url = args[i];
  }
  if (!outFile && url) {
    const pos = url.lastIndexOf("/");
    outFile = pos === -1 ? url : url.slice(pos + 1);
  }
  return "Invoke-WebRequest -Uri " + psQuote(url) + " -OutFile " + psQuote(outFile);
}
var tr_top = () => "Get-Process | Sort-Object CPU -Descending";
function tr_sort(args) {
  const pa = splitFlags(args);
  const reverse = hasFlag(pa, "-r", "--reverse");
  const unique = hasFlag(pa, "-u", "--unique");
  let out = "";
  if (pa.operands.length > 0) out += "Get-Content " + joinQuotedPS(pa.operands) + " | ";
  out += "Sort-Object";
  if (reverse) out += " -Descending";
  if (unique) out += " -Unique";
  return out;
}
function tr_uniq(args) {
  if (args.length === 0) return "Get-Unique";
  return "Get-Content " + joinQuotedPS(args) + " | Get-Unique";
}
function tr_diff(args) {
  const pa = splitFlags(args);
  if (pa.operands.length < 2) return "Compare-Object " + joinQuotedPS(args);
  return `Compare-Object (Get-Content ${psQuote(pa.operands[0])}) (Get-Content ${psQuote(pa.operands[1])})`;
}
function tr_ln(args) {
  const pa = splitFlags(args);
  const symbolic = hasFlag(pa, "-s", "--symbolic");
  const itemType = symbolic ? "SymbolicLink" : "HardLink";
  if (pa.operands.length < 2) return `New-Item -ItemType ${itemType} ` + joinQuotedPS(args);
  return `New-Item -ItemType ${itemType} -Path ${psQuote(pa.operands[1])} -Target ${psQuote(pa.operands[0])}`;
}
function tr_tee(args) {
  const pa = splitFlags(args);
  const append = hasFlag(pa, "-a", "--append");
  let out = "Tee-Object";
  if (pa.operands.length > 0) out += " -FilePath " + psQuote(pa.operands[0]);
  if (append) out += " -Append";
  return out;
}
var tr_basename = (args) => args.length === 0 ? "Split-Path -Leaf" : "Split-Path -Leaf " + psQuote(args[0]);
var tr_dirname = (args) => args.length === 0 ? "Split-Path -Parent" : "Split-Path -Parent " + psQuote(args[0]);
var tr_id = () => "whoami /all";
var tr_uptime = () => "(Get-CimInstance Win32_OperatingSystem).LastBootUpTime";
var tr_uname = () => "$PSVersionTable.OS";
var tr_nproc = () => "(Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors";
var tr_type = (args) => "Get-Command " + joinQuotedPS(args);
var tr_man = (args) => "Get-Help " + joinQuotedPS(args);
function tr_killall(args) {
  const pa = splitFlags(args);
  const force = hasFlag(pa, "-9") || hasFlag(pa, "-KILL");
  let out = "Stop-Process -Name";
  for (const op of pa.operands) out += " " + psQuote(op);
  if (force) out += " -Force";
  return out;
}
function tr_read(args) {
  if (args.length === 0) return "$REPLY = Read-Host";
  return args.map((a) => `$${a} = Read-Host`).join("; ");
}
var bashToPowerShellTable = {
  ls: tr_ls,
  dir: tr_ls,
  cat: tr_cat,
  rm: tr_rm,
  cp: tr_cp,
  mv: tr_mv,
  mkdir: tr_mkdir,
  rmdir: tr_rmdir,
  touch: tr_touch,
  grep: tr_grep,
  find: tr_find,
  ps: tr_ps,
  kill: tr_kill,
  pwd: tr_pwd,
  echo: tr_echo,
  head: tr_head,
  tail: tr_tail,
  wc: tr_wc,
  clear: tr_clear,
  cls: tr_clear,
  which: tr_which,
  export: tr_export,
  env: tr_env,
  du: tr_du,
  df: tr_df,
  whoami: tr_whoami,
  hostname: tr_hostname,
  date: tr_date,
  sleep: tr_sleep,
  chmod: tr_chmod,
  history: tr_history,
  alias: tr_alias,
  cd: tr_cd,
  tar: tr_tar,
  curl: tr_curl,
  wget: tr_wget,
  top: tr_top,
  sort: tr_sort,
  uniq: tr_uniq,
  diff: tr_diff,
  ln: tr_ln,
  tee: tr_tee,
  basename: tr_basename,
  dirname: tr_dirname,
  id: tr_id,
  uptime: tr_uptime,
  uname: tr_uname,
  nproc: tr_nproc,
  type: tr_type,
  man: tr_man,
  killall: tr_killall,
  read: tr_read
};
function rtr_get_childitem(args) {
  if (args.some((a) => a.toLowerCase() === "env:")) return "env";
  const recurse = hasPSFlag(args, "-Recurse");
  const force = hasPSFlag(args, "-Force");
  const filter = psParamValue(args, "-Filter");
  if (filter) {
    const path = psParamValue(args, "-Path");
    return `find ${path ? shQuote(path) : "."} -name ${shQuote(filter)}`;
  }
  let out = "ls";
  if (force) out += " -a";
  if (recurse) out += " -R";
  for (const a of args) {
    if (!a || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
}
function rtr_get_content(args) {
  const totalCount = psParamValue(args, "-TotalCount");
  const tail = psParamValue(args, "-Tail");
  const follow = hasPSFlag(args, "-Wait");
  const paths = [];
  for (let i = 0; i < args.length; i++) {
    const lower = args[i].toLowerCase();
    if (lower === "-totalcount" || lower === "-tail") {
      i++;
      continue;
    }
    if (!args[i] || args[i][0] === "-") continue;
    paths.push(args[i]);
  }
  let out;
  if (totalCount) out = "head -n " + totalCount;
  else if (tail) out = "tail -n " + tail + (follow ? " -f" : "");
  else out = "cat";
  for (const p of paths) out += " " + shQuote(p);
  return out;
}
function rtr_remove_item(args) {
  const recurse = hasPSFlag(args, "-Recurse");
  const force = hasPSFlag(args, "-Force");
  let out = "rm";
  if (recurse) out += " -r";
  if (force) out += " -f";
  for (const a of args) {
    if (!a || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
}
function rtr_copy_item(args) {
  const recurse = hasPSFlag(args, "-Recurse");
  let out = "cp";
  if (recurse) out += " -r";
  for (const a of args) {
    if (!a || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
}
var rtr_move_item = (args) => "mv " + joinQuotedSh(args);
function rtr_new_item(args) {
  const itemType = psParamValue(args, "-ItemType");
  const target = psParamValue(args, "-Target");
  const paths = [];
  for (let i = 0; i < args.length; i++) {
    const lower = args[i].toLowerCase();
    if (lower === "-itemtype" || lower === "-target") {
      i++;
      continue;
    }
    if (!args[i] || args[i][0] === "-") continue;
    paths.push(args[i]);
  }
  const lowerType = itemType.toLowerCase();
  if (lowerType === "symboliclink" || lowerType === "hardlink") {
    let out2 = "ln";
    if (lowerType === "symboliclink") out2 += " -s";
    if (target) out2 += " " + shQuote(target);
    for (const p of paths) out2 += " " + shQuote(p);
    return out2;
  }
  let out = lowerType === "directory" ? "mkdir" : "touch";
  for (const p of paths) out += " " + shQuote(p);
  return out;
}
function rtr_select_string(args) {
  const pattern = psParamValue(args, "-Pattern");
  const invert = hasPSFlag(args, "-NotMatch");
  const caseSensitive = hasPSFlag(args, "-CaseSensitive");
  const pathArg = psParamValue(args, "-Path");
  let out = "grep";
  if (!caseSensitive) out += " -i";
  if (invert) out += " -v";
  if (pattern) out += " " + shQuote(pattern);
  if (pathArg) {
    for (const item of pathArg.split(",")) out += " " + shQuote(item);
  }
  return out;
}
var rtr_get_process = () => "ps";
function rtr_stop_process(args) {
  const force = hasPSFlag(args, "-Force");
  const id = psParamValue(args, "-Id");
  const name = psParamValue(args, "-Name");
  if (name) return "killall" + (force ? " -9" : "") + " " + shQuote(name);
  let out = "kill";
  if (force) out += " -9";
  if (id) out += " " + shQuote(id);
  return out;
}
var rtr_get_location = () => "pwd";
var rtr_write_output = (args) => "echo " + joinQuotedSh(args);
var rtr_measure_object = () => "wc";
var rtr_clear_host = () => "clear";
var rtr_get_command = (args) => "which " + joinQuotedSh(args);
var rtr_get_psdrive = () => "df";
var rtr_whoami = () => "whoami";
var rtr_get_date = () => "date";
function rtr_start_sleep(args) {
  const seconds = psParamValue(args, "-Seconds");
  return "sleep " + (seconds || joinQuotedSh(args));
}
var rtr_get_history = () => "history";
var rtr_get_alias = () => "alias";
function rtr_set_alias(args) {
  if (args.length < 2) return "alias " + joinQuotedSh(args);
  return `alias ${args[0]}=${shQuote(args[1])}`;
}
var rtr_set_location = (args) => "cd " + joinQuotedSh(args);
function rtr_sort_object(args) {
  const desc = hasPSFlag(args, "-Descending");
  const unique = hasPSFlag(args, "-Unique");
  let out = "sort";
  if (desc) out += " -r";
  if (unique) out += " -u";
  return out;
}
var rtr_get_unique = () => "uniq";
var rtr_compare_object = () => "diff";
function rtr_tee_object(args) {
  const file = psParamValue(args, "-FilePath");
  const append = hasPSFlag(args, "-Append");
  let out = "tee";
  if (append) out += " -a";
  if (file) out += " " + shQuote(file);
  return out;
}
function rtr_split_path(args) {
  const leaf = hasPSFlag(args, "-Leaf");
  let out = leaf ? "basename" : "dirname";
  for (const a of args) {
    if (!a || a[0] === "-") continue;
    out += " " + shQuote(a);
  }
  return out;
}
var rtr_get_help = (args) => "man " + joinQuotedSh(args);
var rtr_read_host = () => "read";
function rtr_invoke_webrequest(args) {
  const uri = psParamValue(args, "-Uri");
  const outFile = psParamValue(args, "-OutFile");
  let out = "curl";
  if (outFile) out += " -o " + shQuote(outFile);
  if (uri) out += " " + shQuote(uri);
  return out;
}
var rtr_expand_archive = (args) => "tar -xf " + shQuote(psParamValue(args, "-Path"));
function rtr_compress_archive(args) {
  const dest = psParamValue(args, "-DestinationPath");
  const path = psParamValue(args, "-Path");
  let out = "tar -cf " + shQuote(dest);
  if (path) out += " " + shQuote(path);
  return out;
}
var powerShellToBashTable = {
  "get-childitem": rtr_get_childitem,
  dir: rtr_get_childitem,
  gci: rtr_get_childitem,
  "get-content": rtr_get_content,
  gc: rtr_get_content,
  "remove-item": rtr_remove_item,
  ri: rtr_remove_item,
  "copy-item": rtr_copy_item,
  "move-item": rtr_move_item,
  "new-item": rtr_new_item,
  "select-string": rtr_select_string,
  sls: rtr_select_string,
  "get-process": rtr_get_process,
  gps: rtr_get_process,
  "stop-process": rtr_stop_process,
  kill: rtr_stop_process,
  "get-location": rtr_get_location,
  pwd: rtr_get_location,
  "write-output": rtr_write_output,
  echo: rtr_write_output,
  "measure-object": rtr_measure_object,
  "clear-host": rtr_clear_host,
  cls: rtr_clear_host,
  clear: rtr_clear_host,
  "get-command": rtr_get_command,
  gcm: rtr_get_command,
  "get-psdrive": rtr_get_psdrive,
  whoami: rtr_whoami,
  "get-date": rtr_get_date,
  "start-sleep": rtr_start_sleep,
  sleep: rtr_start_sleep,
  "get-history": rtr_get_history,
  "get-alias": rtr_get_alias,
  "set-alias": rtr_set_alias,
  "set-location": rtr_set_location,
  sl: rtr_set_location,
  cd: rtr_set_location,
  "sort-object": rtr_sort_object,
  "get-unique": rtr_get_unique,
  "compare-object": rtr_compare_object,
  "tee-object": rtr_tee_object,
  "split-path": rtr_split_path,
  "get-help": rtr_get_help,
  "read-host": rtr_read_host,
  "invoke-webrequest": rtr_invoke_webrequest,
  iwr: rtr_invoke_webrequest,
  "expand-archive": rtr_expand_archive,
  "compress-archive": rtr_compress_archive
};
function translateSimpleCommand(name, args, dir) {
  if (dir === "bashToPs") {
    const fn2 = bashToPowerShellTable[name];
    if (fn2) return fn2(args);
    return [name, ...args.map(psQuote)].join(" ");
  }
  const fn = powerShellToBashTable[name.toLowerCase()];
  if (fn) return fn(args);
  return [name, ...args.map(shQuote)].join(" ");
}
function knownCommands(dir) {
  return Object.keys(dir === "bashToPs" ? bashToPowerShellTable : powerShellToBashTable);
}
function tokenize(line) {
  const tokens = [];
  let word = "";
  let inWord = false;
  let quote = "";
  const flushWord = () => {
    if (inWord) {
      tokens.push({ type: "word", text: word });
      word = "";
      inWord = false;
    }
  };
  for (let i = 0; i < line.length; i++) {
    const c = line[i];
    if (quote) {
      if (c === quote) quote = "";
      else {
        word += c;
        inWord = true;
      }
      continue;
    }
    if (c === "'" || c === '"') {
      quote = c;
      inWord = true;
      continue;
    }
    if (/\s/.test(c)) {
      flushWord();
      continue;
    }
    if (c === "|") {
      flushWord();
      if (line[i + 1] === "|") {
        tokens.push({ type: "or", text: "||" });
        i++;
      } else {
        tokens.push({ type: "pipe", text: "|" });
      }
      continue;
    }
    if (c === "-" && line[i + 1] === ">") {
      flushWord();
      tokens.push({ type: "pipe", text: "|" });
      i++;
      continue;
    }
    if (c === "&") {
      flushWord();
      if (line[i + 1] === "&") {
        tokens.push({ type: "and", text: "&&" });
        i++;
      }
      continue;
    }
    if (c === ";") {
      flushWord();
      tokens.push({ type: "semi", text: ";" });
      continue;
    }
    if (c === ">") {
      flushWord();
      if (line[i + 1] === ">") {
        tokens.push({ type: "redirAppend", text: ">>" });
        i++;
      } else {
        tokens.push({ type: "redirOut", text: ">" });
      }
      continue;
    }
    if (c === "<") {
      flushWord();
      tokens.push({ type: "redirIn", text: "<" });
      continue;
    }
    word += c;
    inWord = true;
  }
  flushWord();
  return tokens;
}
function expandBashEnvVars(word) {
  let result = "";
  for (let i = 0; i < word.length; i++) {
    if (word[i] === "$" && i + 1 < word.length && (/[A-Za-z]/.test(word[i + 1]) || word[i + 1] === "{")) {
      let start = i + 1;
      const braced = word[start] === "{";
      if (braced) start++;
      let j = start;
      while (j < word.length && /[A-Za-z0-9_]/.test(word[j])) j++;
      const name = word.slice(start, j);
      if (name) {
        result += "$env:" + name;
        i = braced && word[j] === "}" ? j : j - 1;
        continue;
      }
    }
    result += word[i];
  }
  return result;
}
function expandPowerShellEnvVars(word) {
  const prefix = "$env:";
  let result = "";
  let i = 0;
  while (i < word.length) {
    if (word.slice(i, i + prefix.length).toLowerCase() === prefix) {
      let j = i + prefix.length;
      const start = j;
      while (j < word.length && /[A-Za-z0-9_]/.test(word[j])) j++;
      const name = word.slice(start, j);
      if (name) {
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
function expandEnvVars(word, dir) {
  return dir === "bashToPs" ? expandBashEnvVars(word) : expandPowerShellEnvVars(word);
}
function tryTranslateEnvAssignment(stage) {
  if (stage.words.length < 3) return "";
  const lhs = stage.words[0];
  if (lhs.length < 2 || lhs[0] !== "$") return "";
  if (stage.words[1] !== "=") return "";
  const name = lhs.slice(1);
  return ["export " + name + "=" + stage.words[2], ...stage.words.slice(3)].join(" ");
}
function translateStage(stage, dir) {
  if (stage.words.length === 0) return "";
  let translated = "";
  if (dir === "psToBash") translated = tryTranslateEnvAssignment(stage);
  if (!translated) {
    const [name, ...args] = stage.words;
    translated = translateSimpleCommand(name, args, dir);
  }
  if (stage.redirectOp) {
    if (stage.redirectOp === "<") {
      const catCmd = dir === "bashToPs" ? "Get-Content " + stage.redirectTarget : "cat " + stage.redirectTarget;
      translated = catCmd + " | " + translated;
    } else {
      translated += " " + stage.redirectOp + " " + stage.redirectTarget;
    }
  }
  return translated;
}
function translateSegment(tokens, dir) {
  const stages = [];
  let current = { words: [], redirectOp: "", redirectTarget: "" };
  let i = 0;
  while (i < tokens.length) {
    const t = tokens[i];
    if (t.type === "word") {
      current.words.push(expandEnvVars(t.text, dir));
      i++;
    } else if (t.type === "pipe") {
      stages.push(current);
      current = { words: [], redirectOp: "", redirectTarget: "" };
      i++;
    } else if (t.type === "redirOut" || t.type === "redirAppend" || t.type === "redirIn") {
      current.redirectOp = t.text;
      if (tokens[i + 1]?.type === "word") {
        current.redirectTarget = expandEnvVars(tokens[i + 1].text, dir);
        i += 2;
      } else {
        i++;
      }
    } else {
      i++;
    }
  }
  stages.push(current);
  return stages.map((s) => translateStage(s, dir)).join(" | ");
}
function translateLine(line, dir) {
  const tokens = tokenize(line);
  if (tokens.length === 0) return "";
  const results = [];
  let segment = [];
  let pendingOp = "";
  const flushSegment = () => {
    if (segment.length === 0) return;
    const translated = translateSegment(segment, dir);
    results.push(pendingOp ? `${pendingOp} ${translated}` : translated);
    segment = [];
  };
  for (const t of tokens) {
    if (t.type === "semi" || t.type === "and" || t.type === "or") {
      flushSegment();
      pendingOp = t.type === "semi" ? ";" : t.text;
    } else {
      segment.push(t);
    }
  }
  flushSegment();
  return results.join(" ").trimStart();
}
0 && (module.exports = {
  knownCommands,
  translateLine
});
