# QBomber

Herausgeber · zeilhofer@gmail.com

QBomber ist ein eigenständiges C++-Bombenarenaspiel für Linux und Windows. Lokal gegen Bots oder im IPv4-LAN, mit Nickname und ohne Account.

![QBomber im Hauptmenü](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/main/docs/menu.jpg)

## Download

[Windows x64 (ZIP)](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.7.0/QBomber-0.7.0-Windows.zip) · [Linux AMD64 (DEB)](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.7.0/qbomber_0.7.0_amd64.deb) · [Linux x64 (ZIP)](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.7.0/QBomber-0.7.0-Linux.zip)

Unter Windows das ZIP vollständig entpacken und `qbomber.exe` starten. Unter Linux das DEB-Paket installieren oder die ZIP-Datei entpacken und `./qbomber` starten. Bei der ZIP-Version müssen das Programm und der Ordner `assets` nebeneinander liegen.

## Schnellstart

Die vier **Pfeiltasten** bewegen die Auswahl in die jeweilige Richtung. **Tab** springt zum nächsten aktiven Element, **Umschalt+Tab** zum vorherigen. **Enter** bestätigt, **Esc** geht zurück. Links und rechts wechseln innerhalb einer Zeile oder zwischen den beiden Bereichen. Oben und unten behalten nach Möglichkeit die Spalte bei. Bei langen LAN-Listen blätterst du mit **Bild auf/ab**.

- Im **Training** kannst du dich frei bewegen, Gegenstände ausprobieren und mit **R** neu starten. Hier navigierst du mit **Tab** und **Umschalt+Tab**, da die Pfeiltasten die Figur steuern.
- **Strg+A** markiert die Eingabe, **Strg+V** fügt einen Namen oder eine LAN-Adresse ein. Unter **Einstellungen** kannst du Animationen und Partikel reduzieren.
- **Lokal gegen Bots** öffnet eine lokale Lobby für eine Person. Standardmäßig füllen drei Bots die Runde auf vier Figuren auf.
- **LAN-Spiel hosten** öffnet eine LAN-Lobby. Der Host wählt die Kapazität und kann Bots bis zu einer gewünschten Gesamtzahl auffüllen lassen.
- **LAN-Spiel beitreten** sucht Hosts im LAN. Falls die Suche blockiert ist, die in der Host-Lobby angezeigte IPv4-Adresse direkt eingeben. Die Firewall des Hosts muss TCP 27640 erlauben. UDP 27641 dient der LAN-Suche. UDP 27640 ermöglicht flüssige Spielzustände, mit TCP als Rückfall.
- Mit den **Pfeiltasten** frei bewegen, auch diagonal. Die Bombe wird mit **Strg links** mittig im Feld abgelegt, in dem deine Figur steht. **Shift links** zündet die älteste eigene Bombe, sobald der Fernzünder eingesammelt wurde. Beim Zuschauen wechselt die **Leertaste** die Figur.
- **Tab gedrückt halten** zeigt die Statistik der aktuellen Lobby. Nach der Sterbeanimation am Rundenende erscheint sie automatisch für alle. Mit **Bild auf/ab** oder dem Mausrad blätterst du durch die Liste. Der Ping misst die Verbindung zum Host. Kills, Selbsttreffer und Siege bleiben bei einer Revanche erhalten. Bei Kettenreaktionen zählt der Besitzer der jeweiligen Bombe. Nur ein alleiniger Rundensieger erhält einen Sieg.
- **Bombenkick** lässt eine Bombe beim geraden Anlaufen bis zum nächsten Hindernis gleiten. **Kistensprung** schubst eine Bombe über eine direkt dahinter stehende Kiste auf ein freies Feld. Mit beiden Items gleitet sie nach dem Sprung weiter. Zündzeit, Besitzer und Fernzünder bleiben erhalten.
- Jede Runde erhält eine neue Zufallskarte. Wurmlöcher verbinden gleiche Buchstaben und Farben (**A–A**, **B–B**, je nach Kartengröße bis **F–F**). Beim Betreten springst du zum anderen Ende. Eine Bombe am Ausgang blockiert den Eingang. Items zeigen beim Aufsammeln ihre Wirkung. Feuer zerstört das erste Item im Weg und endet auf dessen Feld.
- QBomber startet im randlosen Vollbild. **F11** schaltet in den Fenstermodus und wieder zurück. **Esc** öffnet während der Runde das Menü.

Sobald der letzte Mensch ausscheidet, endet die Runde nach der Sterbeanimation. Mit **Enter** startet der Host die Revanche.

Die Statuszeile zeigt die Bildrate und bei LAN-Gästen die Antwortzeit zum Host in Millisekunden.

Die LAN-Lobby füllt freie Plätze erst beim Rundenstart mit Bots. Gäste in laufenden Runden steigen bei der nächsten Runde ein. Eine Revanche verwendet die aktuelle Besetzung. Der Host wählt die Bot-Stufe **Locker**, **Normal** oder **Hart**. Alle Teilnehmer einer LAN-Runde benötigen dieselbe Protokollversion.

![Lokale Runde mit drei Bots](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/main/docs/arena.jpg)

## Bauen

Nach einem nativen Linux-Build erzeugt `sh build/deb.sh dist` das Debian-Paket mit Startmenüeintrag. Die Paketabhängigkeiten sind für den Release-Build auf Ubuntu 24.04 ausgelegt.

Linux benötigt CMake, einen C++20-Compiler und die SDL2-Entwicklungspakete (auf Debian/Ubuntu `libsdl2-dev`). Windows unterstützt MSVC und MinGW-w64. CMake verwendet eine vorhandene SDL2-Installation oder lädt den festgelegten SDL2-Quellstand.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -C Release -B dist
```

Das Windows-ZIP entpacken und `qbomber.exe` starten. Der Ordner `assets` muss neben dem Programm liegen.

Für einen Cross-Build unter Linux mit einer vorhandenen x64-`SDL2.dll` und SDL2-Headern:

```sh
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/windows-mingw.cmake \
  -DCMAKE_BUILD_TYPE=Release -DQBOMBER_SDL_DLL=/pfad/SDL2.dll \
  -DQBOMBER_SDL_HEADERS=/pfad/zu/SDL2-headern
cmake --build build-win
cpack --config build-win/CPackConfig.cmake -B dist
```

`-DQBOMBER_BUILD_GAME=OFF` baut die Simulation und Netzwerktests ohne SDL. Die Pakete enthalten ein ruhiges Orchesterthema für das Menü, die Rundenmusik und sieben Soundeffekte. Jede Runde beginnt sofort mit aktiver Steuerung und neu gestarteter Orchestermusik. Zum Spielstand erklingt eine kurze Fanfare. Danach läuft die Menümusik weiter. Eine sofortige Revanche beendet die Fanfare. Die Audioassets werden beim Paketbau geprüft. QBomber läuft auch ohne Audiogerät.

## Lizenz

QBomber steht unter der [MIT-Lizenz](LICENSE). Für die folgenden Drittkomponenten gelten die jeweils beigefügten Lizenzen.

Die Lato-Schrift steht unter der SIL Open Font License. Siehe `assets/Lato-LICENSE.txt`. SDL2 wird unter der zlib-Lizenz verwendet. Siehe `assets/SDL2-LICENSE.txt`.
