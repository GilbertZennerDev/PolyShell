# PolyShell Notizen (Stand 2026-12-08)

## Eigenes Fenster (Option A: Dear ImGui + SDL2)
- Design (2026-12-14): Nachtfarben mit Blau-Violett-Pink-Verlauf, Karten-Terminals mit Statuspunkt und Chips, Befehlszeilen mit Farbband, Karten-Sidebar. Screenshot-Modus: `polyshell-gui --screenshot=PFAD.bmp` (mit SDL_VIDEODRIVER=dummy, SDL_RENDER_DRIVER=software, per Start-Process -Wait), Prüfung über Qwen.
- Quelle: gui\main_gui.cpp, Ziel `polyshell-gui` in CMakeLists.txt (Schalter POLYSHELL_GUI, standardmäßig AUS).
- Bauen (in C:\Dev\WebApps\PolyShell):
  - cmake -S . -B build-gui -DPOLYSHELL_GUI=ON
  - cmake --build build-gui --config Release --target polyshell-gui
- Start: C:\Dev\WebApps\PolyShell\build-gui\Release\polyshell-gui.exe
- Kann (Stand 2026-12-14): Raster mit mehreren Terminals (Strg+Shift+T neu, Strg+Shift+W/x zu), Farben aus ANSI, Verlauf mit Pfeil hoch/runter, Tab-Vervollständigung, Strg+C, Eingaben während "läuft" werden eingereiht, Kopieren der Ausgabe, Git-Zweig, Seitenleiste mit next, Consolas + Pfeil-Glyphen.
- Zeilenlogik wie in der Konsole (Phrasen, ↳-Zeile, cd/go, Bereinigung, clear) steckt in src\LineRouter.cpp. Sitzung ohne SDL: src\TerminalSession.cpp.
- Tests: gui_core (Router, Farben, Verlauf, Tab), session (echte PowerShell, ohne Fenster), gui_selftest (echtes Fenster, Dummy-Treiber; nur mit POLYSHELL_GUI=ON).
- Noch nicht im fertigen Fenster: Aliase, autoclear, explain/next/theme/help als Befehle (nur in der Konsole), Textauswahl mit der Maus (nur "Kopieren" für alles), cd mit Smart-Suche. Aussehen nur per Qwen prüfen, noch nicht geschehen.
- Entscheidung steht in decisions.html (2026-12-14).

## Code-Verkleinerung
- src\Util.h: gemeinsame trim/trimBlanks/toLower. src insgesamt ~13.971 Zeilen, kein toter Code gefunden.
- Rest-Potenzial nur ~300-500 Zeilen (splitWords/join/psQuoteLocal, main() aufteilen). Tabellen-Umbau von CommandMap.cpp lohnt nicht.

## Neu
- autoclear N / autoclear off (Config-Schlüssel clear_after).
- scripts\quine.ps1: macht aus C++-Code ein Quine (getestet mit g++).

## Gedankenkarte (2026-12-14)
- Gegen das Alleinsein im Terminal: Strg+M oder Knopf in der Seitenleiste wechselt zwischen "Terminals" und "Gedankenkarte". Hybrid: Ziel in der Mitte, jeder getippte Befehl hängt sich selbst als Ast an den aktiven Knoten (mit Terminal-Nummer und Ergebnis-Punkt grün/rot).
- Knoten: umbenennen (Doppelklick), abhaken, ein-/zuklappen, per Ziehen verschieben, löschen, "In Terminal" holt einen Befehl zurück ins Eingabefeld.
- Eingabezeile der Karte in Klartext (Potato-Prinzip, ohne LLM): Reihenfolge Aktion, Ziel, Parameter; Wörter wie unter/under/zu/to; ganze Floskeln zuerst (help, list, was ist offen); ein normaler Satz wird eine Notiz. Englisch und Deutsch. Code: src\MapCommands.h.
- Daten: src\MindMap.h (Baum, Layout, Speichern). Gespeichert in %APPDATA%\PolyShell\mindmap.txt (alle 2 s und beim Beenden), nicht im Test-/Screenshot-Modus.
- Tests: mindmap, mapcmd, gui_selftest prüft zusätzlich, dass der Befehl auf der Karte landet. 20/20 grün.
- Screenshot der Karte: polyshell-gui --screenshot=X.bmp --map (mit Demo-Inhalt). Qwen sieht Knoten, Linien, Leiste, Seitenleiste.
- Bekannt: bei mehreren Befehlen in der Warteschlange bekommt nur der letzte das Ergebnis. Karte gilt für alle Terminals gemeinsam.

## Alltags-Komfort im Fenster (2026-12-14)
10 kleine Verbesserungen in gui/main_gui.cpp:
1. Schriftgröße: Strg+Mausrad, Strg +/-, Strg+0 (wird in %APPDATA%\PolyShell\gui.txt gemerkt)
2. Strg+L leert das Terminal
3. Terminal wechseln: Alt+1..9, Strg+Tab (Shift = rückwärts)
4. Willkommens-Hinweis im leeren Terminal
5. Fenstertitel zeigt Ordner des aktiven Terminals (und "läuft")
6. Chip in der Kopfzeile: "fertig in x s" (ab 0,5 s) oder rot "Fehler (Code n)"
7. Esc löscht die Eingabe (in der Karte: zurück zu den Terminals)
8. Beim Schließen mit laufendem Befehl kommt eine Rückfrage
9. Klick auf eine getippte Zeile setzt sie wieder in die Eingabe
10. F1 zeigt alle Tastenkürzel (Test-Flag: --help-window mit --screenshot)

**Befehl `gui` (2026-12-14):** im PolyShell-Terminal `gui` (oder `window`) tippen, dann öffnet sich polyshell-gui losgelöst im aktuellen Ordner (Flag `--dir=PFAD`). Gesucht wird neben der polyshell-Exe, dann in build-gui\Release usw. Gefunden nichts: Hinweis mit dem cmake-Befehl.

## Eigene Befehle im Fenster (2026-12-14)
- Das Fenster schickt PolyShell-eigene Befehle (cd --reindex, cd NAME mit Zahlenwahl, cd --alias, go, lorem, pw, history, help, theme, explain, ...) an `polyshell.exe --once="ZEILE" --once-cwd=DATEI`.
- Die Datei sagt der Sitzung den neuen Ordner. `cd -` und `!!` macht die Sitzung selbst.
- Test: tests/session_test.cpp geht alle eigenen Befehle durch, tests/gui_core_test.cpp prueft isOwnCommand. Exe wird per POLYSHELL_EXE oder neben dem Fenster gesucht.
