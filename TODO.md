Write a shell in c++ that translates the input commands to a target shell
e.g. bash -> powershell
"" -> ""

## Idee: Command-Erklärung (Explain)
- Eingegebene Commands per Copy-Paste einfügen können.
- PolyShell erklärt jeden eingefügten Command auf Englisch (was macht er, was bedeuten die Flags, was passiert bei Pipes/Redirects).
- Offen: regelbasiert aus der Mapping-Tabelle (offline, deterministisch) oder optional per LLM; Eingabe in der REPL (z. B. `explain <command>`).

## Wird bewusst nicht übersetzt (gut genug reicht)
- Bash: `trap`, `getopts`, Funktionen mit Spezialsyntax, Process Substitution `<(...)`, `select`-Schleifen.
- PowerShell: `Compare-Object`, `Where-Object`/`ForEach-Object` mit komplexen Scriptblocks, `Get-Service` → Bash, .NET-Aufrufe, Klassen/Module.
- `Test-Path` wird zu `test -e` (Exit-Code statt True/False-Ausgabe).
- Paketmanager (apt/brew/winget): erledigt 2026-11-09 (winget→brew auf macOS, Namenstabelle Git.Git→git usw.; brew-Pfad nur per Test geprüft, kein Mac).
- Web-Version archiviert (2026-11-15), liegt in C:DevWebApps_archivePolyShell-web.
- macOS/zsh-Pfad ist ungetestet (kein Mac).
- `/dev/null` als bloßes Argument (z. B. `cat /dev/null`) wird unter Windows noch nicht auf `$null` abgebildet.
