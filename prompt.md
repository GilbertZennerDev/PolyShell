# PolyShell – Projektauftrag

Baue eine C++ Kommandozeilen-Shell für Windows, die als interaktive REPL läuft und Bash-Syntax entgegennimmt, intern nach PowerShell übersetzt und dort ausführt.

## Kernanforderungen

1. **Übersetzungsrichtung:** Fokus liegt auf Bash → PowerShell (Rückrichtung PowerShell → Bash ist nicht Teil dieser Version).
2. **Übersetzungsmethode:** Regelbasierter Parser mit fester Mapping-Tabelle (kein LLM, keine externe API zur Laufzeit) — deterministisch, schnell, offline.
3. **Ausführung:** Eigene interaktive Shell (REPL), die man wie `bash` oder `cmd` startet. Sie liest Bash-Befehle ein, übersetzt sie und führt das PowerShell-Äquivalent aus (z.B. über Aufruf der PowerShell-Engine bzw. `powershell.exe` im Hintergrund, sodass Zustand wie aktuelles Arbeitsverzeichnis und Umgebungsvariablen zwischen Befehlen erhalten bleiben).
4. **Modus:** Seit 2026-10-27 Auto-Erkennung: Jede Zeile wird per Score als Bash, PowerShell oder neutral erkannt (src/SyntaxDetect.cpp, Web-Port web/src/lib/detect.ts, gemeinsames Korpus tests/detect_corpus.json) und nur übersetzt, wenn sie für die Host-Shell fremd ist. `--to=bash|powershell` fixiert die Richtung wie früher, `--auto` erzwingt Auto.
5. **MVP-Funktionsumfang:**
   - Häufige Bash-Befehle und deren PowerShell-Äquivalente (z.B. `ls` → `Get-ChildItem`, `cat` → `Get-Content`, `rm` → `Remove-Item`, `cp` → `Copy-Item`, `mv` → `Move-Item`, `grep` → `Select-String`, `find`, `ps`, `kill`, `chmod`-ähnliche Befehle, etc.) inkl. gängiger Flags.
   - Pipes (`|`), Redirects (`>`, `>>`, `<`), Verkettung (`&&`, `||`, `;`).
   - Umgebungsvariablen (`$VAR` → `$env:VAR`).
   - Kontrollstrukturen (if/for/while, Funktionen, Subshells) sind **nicht** Teil des MVP.
6. **Fallback-Verhalten:** Gibt es für einen Bash-Befehl kein Mapping, wird der Befehl unverändert an `powershell.exe` durchgereicht, statt einen Fehler zu werfen.
7. **C/C++ Compiler-Integration (seit 2026-11-27):**
   - Eingebauter `cc` / `compile` Befehl zum Kompilieren von C/C++-Code.
   - Automatische Compiler-Erkennung: g++, clang++, MSVC (cl.exe).
   - Syntax: `cc file.cpp` oder `compile file.cpp -o exe -std=c++17`
   - Auto-Compiler-Download bei Bedarf (Windows: scoop/winget, Linux: apt/brew).
8. **Ziel:** Der Benutzer soll gewohnte, auch komplexere Linux-Befehle (mit Pipes/Redirects/Verkettung) in der Windows-Konsole eintippen können, und sie laufen transparent im Hintergrund über PowerShell.
