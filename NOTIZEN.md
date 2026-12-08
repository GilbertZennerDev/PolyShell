# PolyShell Notizen (Stand 2026-12-08)

## Eigenes Fenster (Option A: Dear ImGui + SDL2)
- Quelle: gui\main_gui.cpp, Ziel `polyshell-gui` in CMakeLists.txt (Schalter POLYSHELL_GUI, standardmäßig AUS).
- Bauen (in C:\Dev\WebApps\PolyShell):
  - cmake -S . -B build-gui -DPOLYSHELL_GUI=ON
  - cmake --build build-gui --config Release --target polyshell-gui
- Start: C:\Dev\WebApps\PolyShell\build-gui\Release\polyshell-gui.exe
- Kann: Terminals als Raster (Ctrl+Shift+T neu, x schließt), Seitenleiste mit Vorschlägen aus next (Klick füllt Eingabezeile), clear/cls.
- Geprüft: baut, startet, startet pwsh. NICHT getestet: Eingabe/Ausgabe/Klicks im Fenster.
- Lücken: keine Farben (ANSI entfernt), keine Pfeil-hoch-History, keine Aliase/autoclear/Umlaut-Behandlung, keine interaktiven Programme (vim).
- Gilbert diktiert noch weitere Wünsche; vorher nicht groß weiterbauen. Entscheidung steht in decisions.html.

## Code-Verkleinerung
- src\Util.h: gemeinsame trim/trimBlanks/toLower. src insgesamt ~13.971 Zeilen, kein toter Code gefunden.
- Rest-Potenzial nur ~300-500 Zeilen (splitWords/join/psQuoteLocal, main() aufteilen). Tabellen-Umbau von CommandMap.cpp lohnt nicht.

## Neu
- autoclear N / autoclear off (Config-Schlüssel clear_after).
- scripts\quine.ps1: macht aus C++-Code ein Quine (getestet mit g++).
