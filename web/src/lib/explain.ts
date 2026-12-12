
export interface ExplainLine {
  part: string;
  text: string;
}

const COMMANDS: Record<string, string> = {
  ls: "lists the files in a folder",
  cd: "moves into another folder",
  pwd: "shows the folder you are in",
  mkdir: "creates a folder",
  rm: "deletes files or folders",
  cp: "copies files or folders",
  mv: "moves or renames a file",
  touch: "creates an empty file (or updates its time)",
  cat: "prints the content of a file",
  head: "shows the first lines of a file",
  tail: "shows the last lines of a file",
  grep: "searches for text and prints matching lines",
  find: "searches for files by name, age or size",
  echo: "prints text",
  export: "sets an environment variable",
  ps: "lists running programs",
  kill: "stops a program by its number",
  killall: "stops programs by name",
  which: "shows where a command lives",
  du: "shows how much space files use",
  df: "shows free disk space",
  sort: "sorts lines",
  uniq: "removes repeated neighbouring lines",
  wc: "counts lines, words or bytes",
  curl: "downloads from or talks to a web address",
  wget: "downloads a file",
  tar: "packs or unpacks archives",
  ln: "creates a link to a file",
  chmod: "changes who may read/write/run a file",
  sleep: "waits some seconds",
  clear: "clears the screen",
  whoami: "shows your user name",
  apt: "installs or removes software (Linux)",
  "apt-get": "installs or removes software (Linux)",
  brew: "installs or removes software (macOS)",
  winget: "installs or removes software (Windows)",
  sudo: "runs the next command with admin rights",
  "get-childitem": "lists the files in a folder",
  "set-location": "moves into another folder",
  "get-location": "shows the folder you are in",
  "new-item": "creates a file or folder",
  "remove-item": "deletes files or folders",
  "copy-item": "copies files or folders",
  "move-item": "moves or renames a file",
  "get-content": "prints the content of a file",
  "select-string": "searches for text and prints matching lines",
  "write-output": "prints text",
  "get-process": "lists running programs",
  "stop-process": "stops a program",
  "sort-object": "sorts the results",
  "select-object": "picks fields or the first/last results",
  "where-object": "keeps only results that match a condition",
  "foreach-object": "does something for every result",
  "measure-object": "counts or sums the results",
  "get-command": "shows where a command lives",
  "start-sleep": "waits some seconds",
  "clear-host": "clears the screen",
};

const FLAGS: Record<string, Record<string, string>> = {
  ls: { "-l": "long list with details", "-a": "include hidden files", "-h": "human sizes (KB, MB)", "-t": "newest first", "-S": "biggest first", "-r": "reverse the order", "-R": "go into sub-folders too" },
  rm: { "-r": "including sub-folders", "-R": "including sub-folders", "-f": "never ask, ignore missing files", "-rf": "including sub-folders, never ask", "-fr": "including sub-folders, never ask" },
  cp: { "-r": "including sub-folders", "-R": "including sub-folders" },
  mkdir: { "-p": "also creates missing parent folders" },
  grep: { "-i": "ignore upper/lower case", "-r": "search in all files below", "-n": "show line numbers", "-v": "show lines that do NOT match", "-w": "whole words only", "-o": "print only the matching part", "-l": "print only the file names", "-F": "plain text, not a pattern", "-E": "extended pattern" },
  find: { "-name": "file name must match", "-type": "only files (f) or folders (d)", "-maxdepth": "go at most this many levels deep", "-mtime": "changed N days ago", "-mmin": "changed N minutes ago", "-size": "file size filter" },
  head: { "-n": "number of lines" },
  tail: { "-n": "number of lines", "-f": "keep watching for new lines" },
  sort: { "-n": "sort as numbers", "-r": "reverse the order", "-u": "drop duplicates" },
  du: { "-s": "only the total", "-h": "human sizes (KB, MB)", "-d": "how many levels deep" },
  kill: { "-9": "force-stop, cannot be ignored" },
  killall: { "-9": "force-stop, cannot be ignored" },
  tar: { "-x": "unpack", "-c": "pack", "-z": "gzip compressed", "-f": "the archive file name follows", "-v": "show each file", "-xzf": "unpack a gzip archive", "-czf": "pack into a gzip archive" },
  ln: { "-s": "soft (symbolic) link" },
  curl: { "-o": "save into this file", "-O": "save under the remote name", "-L": "follow redirects", "-s": "quiet" },
  uniq: { "-c": "count repeats" },
  wc: { "-l": "count lines", "-w": "count words", "-c": "count bytes" },
};

const OPERATORS: Record<string, string> = {
  "|": "pipe: sends the output on as input to the next command",
  "->": "pipe (PolyShell arrow): sends the output on to the next command",
  "&&": "and then: runs the next command only if this one worked",
  "||": "or else: runs the next command only if this one failed",
  ";": "then: runs the next command afterwards",
  ">": "writes the output into a file (replaces it)",
  ">>": "adds the output to the end of a file",
  "<": "reads input from a file",
};

export type Lang = "en" | "de";

const DE_COMMANDS: Record<string, string> = {
  ls: "zeigt die Dateien in einem Ordner",
  cd: "wechselt in einen anderen Ordner",
  pwd: "zeigt, in welchem Ordner du bist",
  mkdir: "legt einen Ordner an",
  rm: "löscht Dateien oder Ordner",
  cp: "kopiert Dateien oder Ordner",
  mv: "verschiebt oder benennt eine Datei um",
  touch: "legt eine leere Datei an (oder setzt die Zeit neu)",
  cat: "gibt den Inhalt einer Datei aus",
  head: "zeigt die ersten Zeilen einer Datei",
  tail: "zeigt die letzten Zeilen einer Datei",
  grep: "sucht Text und zeigt die passenden Zeilen",
  find: "sucht Dateien nach Name, Alter oder Größe",
  echo: "gibt Text aus",
  export: "setzt eine Umgebungsvariable",
  ps: "zeigt laufende Programme",
  kill: "beendet ein Programm über seine Nummer",
  killall: "beendet Programme über ihren Namen",
  which: "zeigt, wo ein Befehl liegt",
  du: "zeigt, wie viel Platz Dateien brauchen",
  df: "zeigt den freien Speicherplatz",
  sort: "sortiert Zeilen",
  uniq: "entfernt doppelte Nachbarzeilen",
  wc: "zählt Zeilen, Wörter oder Bytes",
  curl: "lädt von einer Webadresse oder spricht mit ihr",
  wget: "lädt eine Datei herunter",
  tar: "packt Archive ein oder aus",
  ln: "legt einen Link auf eine Datei an",
  chmod: "ändert, wer eine Datei lesen/schreiben/starten darf",
  sleep: "wartet ein paar Sekunden",
  clear: "leert den Bildschirm",
  whoami: "zeigt deinen Benutzernamen",
  apt: "installiert oder entfernt Programme (Linux)",
  "apt-get": "installiert oder entfernt Programme (Linux)",
  brew: "installiert oder entfernt Programme (macOS)",
  winget: "installiert oder entfernt Programme (Windows)",
  sudo: "führt den nächsten Befehl mit Admin-Rechten aus",
  "get-childitem": "zeigt die Dateien in einem Ordner",
  "set-location": "wechselt in einen anderen Ordner",
  "get-location": "zeigt, in welchem Ordner du bist",
  "new-item": "legt eine Datei oder einen Ordner an",
  "remove-item": "löscht Dateien oder Ordner",
  "copy-item": "kopiert Dateien oder Ordner",
  "move-item": "verschiebt oder benennt eine Datei um",
  "get-content": "gibt den Inhalt einer Datei aus",
  "select-string": "sucht Text und zeigt die passenden Zeilen",
  "write-output": "gibt Text aus",
  "get-process": "zeigt laufende Programme",
  "stop-process": "beendet ein Programm",
  "sort-object": "sortiert die Ergebnisse",
  "select-object": "wählt Felder oder die ersten/letzten Ergebnisse",
  "where-object": "behält nur Ergebnisse, die eine Bedingung erfüllen",
  "foreach-object": "macht etwas für jedes Ergebnis",
  "measure-object": "zählt oder summiert die Ergebnisse",
  "get-command": "zeigt, wo ein Befehl liegt",
  "start-sleep": "wartet ein paar Sekunden",
  "clear-host": "leert den Bildschirm",
};

const DE_FLAGS: Record<string, Record<string, string>> = {
  ls: { "-l": "lange Liste mit Details", "-a": "auch versteckte Dateien", "-h": "lesbare Größen (KB, MB)", "-t": "neueste zuerst", "-S": "größte zuerst", "-r": "umgekehrte Reihenfolge", "-R": "auch Unterordner" },
  rm: { "-r": "samt Unterordnern", "-R": "samt Unterordnern", "-f": "nie fragen, fehlende Dateien ignorieren", "-rf": "samt Unterordnern, nie fragen", "-fr": "samt Unterordnern, nie fragen" },
  cp: { "-r": "samt Unterordnern", "-R": "samt Unterordnern" },
  mkdir: { "-p": "legt auch fehlende Elternordner an" },
  grep: { "-i": "Groß-/Kleinschreibung egal", "-r": "in allen Dateien darunter suchen", "-n": "Zeilennummern zeigen", "-v": "Zeilen zeigen, die NICHT passen", "-w": "nur ganze Wörter", "-o": "nur den passenden Teil ausgeben", "-l": "nur die Dateinamen ausgeben", "-F": "einfacher Text, kein Muster", "-E": "erweitertes Muster" },
  find: { "-name": "Dateiname muss passen", "-type": "nur Dateien (f) oder Ordner (d)", "-maxdepth": "höchstens so viele Ebenen tief", "-mtime": "vor N Tagen geändert", "-mmin": "vor N Minuten geändert", "-size": "Filter nach Dateigröße" },
  head: { "-n": "Anzahl der Zeilen" },
  tail: { "-n": "Anzahl der Zeilen", "-f": "weiter auf neue Zeilen warten" },
  sort: { "-n": "als Zahlen sortieren", "-r": "umgekehrte Reihenfolge", "-u": "Doppelte weglassen" },
  du: { "-s": "nur die Summe", "-h": "lesbare Größen (KB, MB)", "-d": "wie viele Ebenen tief" },
  kill: { "-9": "mit Gewalt beenden, nicht zu ignorieren" },
  killall: { "-9": "mit Gewalt beenden, nicht zu ignorieren" },
  tar: { "-x": "auspacken", "-c": "einpacken", "-z": "gzip-komprimiert", "-f": "der Archivname folgt", "-v": "jede Datei zeigen", "-xzf": "ein gzip-Archiv auspacken", "-czf": "in ein gzip-Archiv packen" },
  ln: { "-s": "weicher (symbolischer) Link" },
  curl: { "-o": "in diese Datei speichern", "-O": "unter dem Namen von dort speichern", "-L": "Weiterleitungen folgen", "-s": "leise" },
  uniq: { "-c": "Wiederholungen zählen" },
  wc: { "-l": "Zeilen zählen", "-w": "Wörter zählen", "-c": "Bytes zählen" },
};

const DE_OPERATORS: Record<string, string> = {
  "|": "Pipe: schickt die Ausgabe als Eingabe an den nächsten Befehl",
  "->": "Pipe (PolyShell-Pfeil): schickt die Ausgabe an den nächsten Befehl",
  "&&": "und dann: startet den nächsten Befehl nur, wenn dieser klappte",
  "||": "sonst: startet den nächsten Befehl nur, wenn dieser scheiterte",
  ";": "danach: startet anschließend den nächsten Befehl",
  ">": "schreibt die Ausgabe in eine Datei (ersetzt sie)",
  ">>": "hängt die Ausgabe ans Ende einer Datei an",
  "<": "liest die Eingabe aus einer Datei",
};

function tokenize(line: string): string[] {
  const out: string[] = [];
  const re = /"(?:[^"\\]|\\.)*"|'[^']*'|->|&&|\|\||>>|[|;<>]|[^\s|;<>&]+/g;
  let m: RegExpExecArray | null;
  while ((m = re.exec(line)) !== null) out.push(m[0]);
  return out;
}

function describeArg(cmd: string, tok: string, lang: Lang): string {
  const de = lang === "de";
  const table = (de ? DE_FLAGS : FLAGS)[cmd] ?? {};
  if (table[tok]) return table[tok];
  if (/^-[A-Za-z]{2,}$/.test(tok)) {
    const parts = [...tok.slice(1)].map((c) => table["-" + c]).filter(Boolean);
    if (parts.length) return parts.join(", ");
  }
  if (/^\$env:/i.test(tok)) return (de ? "die Umgebungsvariable " : "the environment variable ") + tok.slice(5);
  if (/^\$[A-Za-z_]/.test(tok)) return (de ? "die Variable " : "the variable ") + tok.slice(1);
  if (/^https?:\/\//.test(tok)) return de ? "eine Webadresse" : "a web address";
  if (/^-?\d+$/.test(tok)) return (de ? "die Zahl " : "the number ") + tok;
  if (tok.startsWith("-")) return de ? "eine Option" : "an option";
  if (/^["'].*["']$/.test(tok)) return (de ? "der Text " : "the text ") + tok;
  return (de ? "ein Argument: " : "an argument: ") + tok;
}

export function explain(input: string, lang: Lang = "en"): ExplainLine[] {
  const de = lang === "de";
  const commands = de ? DE_COMMANDS : COMMANDS;
  const operators = de ? DE_OPERATORS : OPERATORS;
  const lines: ExplainLine[] = [];
  for (const row of input.split(/\r?\n/)) {
    if (/^\s*#/.test(row)) {
      lines.push({ part: row.trim(), text: de ? "ein Kommentar (wird nicht ausgeführt)" : "a comment (not executed)" });
      continue;
    }
    let atStart = true;
    let cmd = "";
    for (const tok of tokenize(row)) {
      if (operators[tok]) {
        lines.push({ part: tok, text: operators[tok] });
        if (["|", "->", "&&", "||", ";"].includes(tok)) atStart = true;
        continue;
      }
      if (atStart) {
        cmd = tok.toLowerCase();
        lines.push({ part: tok, text: commands[cmd] ?? (de ? "ein Befehl (noch keine Beschreibung)" : "a command (no description yet)") });
        atStart = false;
      } else {
        lines.push({ part: tok, text: describeArg(cmd, tok, lang) });
      }
    }
  }
  return lines;
}

export function shareLink(input: string, dir: "bashToPs" | "psToBash" | "auto"): string {
  const p = new URLSearchParams({ d: dir, q: input });
  return `${location.origin}${location.pathname}#${p.toString()}`;
}

export function readShared(): { input: string; dir: "bashToPs" | "psToBash" | "auto" } | null {
  try {
    const p = new URLSearchParams(location.hash.replace(/^#/, ""));
    const q = p.get("q");
    if (q === null) return null;
    const d = p.get("d");
    return { input: q, dir: d === "bashToPs" || d === "psToBash" ? d : "auto" };
  } catch {
    return null;
  }
}
