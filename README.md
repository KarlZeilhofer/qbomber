# QBomber

**2 bis 64 Spieler · Linux, Windows und Browser · Kein Account**

Spiele lokal gegen Bots oder gemeinsam im LAN. Für eine LAN-Party genügt eine Installation beim Host. Alle anderen können per Browser mitspielen. Ein Nickname reicht.

[Windows x64 · ZIP](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.8.0/QBomber-0.8.0-Windows.zip) · [Linux AMD64 · DEB](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.8.0/qbomber_0.8.0_amd64.deb) · [Linux x64 · ZIP](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.8.0/QBomber-0.8.0-Linux.zip) · [Prüfsummen](https://github.com/KarlZeilhofer/qbomber/releases/download/v0.8.0/SHA256SUMS)

![Hauptmenü mit Nickname und Spielmodi](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/v0.8.0/docs/menu.jpg)

## Schnellstart

- **Windows** – ZIP vollständig entpacken und `qbomber.exe` starten.
- **Linux** – DEB installieren und QBomber im Startmenü öffnen. Alternativ das Linux-ZIP entpacken und im Spielordner `./qbomber` starten. Die Linux-Pakete wurden für Ubuntu 24.04 auf AMD64 gebaut.
- **Browser** – Den Link des Hosts auf einem Rechner mit Tastatur öffnen. Die Seite läuft im LAN und benötigt keine Internetverbindung.

Behalte beim Entpacken den gesamten Ordner. Der Host benötigt die Dateien beider Plattformen für die Downloads.

Für eine schnelle Solorunde einen Nickname eingeben, **Lokal gegen Bots** wählen und **Runde starten**. Standardmäßig spielst du gegen drei Bots. Im **Training** kannst du die Steuerung und alle Gegenstände ausprobieren.

## LAN-Party starten

1. **Host auf Linux oder Windows** – Nickname eingeben, **LAN-Spiel hosten** wählen, die maximale Spielerzahl festlegen und **Lobby öffnen**.
2. **Link teilen** – In der Lobby **Link kopieren** wählen und die Adresse an die Mitspieler weitergeben.
3. **Gäste im Browser** – Link öffnen, **Im Browser spielen** wählen, Nickname eingeben und **LAN-Spiel beitreten** bestätigen. Die Verbindung führt direkt zum Host.
4. **Gäste mit installiertem Spiel** – **LAN-Spiel beitreten** wählen und den Host aus der Liste auswählen. Falls er fehlt, die IPv4-Adresse aus **IP kopieren** verwenden.
5. **Runde starten** – Gäste wählen **Bereit**. Der Host legt bei Bedarf die Gesamtzahl und die Bot-Stufe fest und startet die Runde.

![Die Seite des LAN-Hosts mit Browserstart und Downloads](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/v0.8.0/docs/lan.jpg)

**Gesamtzahl mit Bots** zählt alle Figuren. Bei fünf Menschen und einem Ziel von acht fügt das Spiel drei Bots hinzu. Die Stufen heißen **Locker**, **Normal** und **Hart**. Wer während einer Runde beitritt, spielt ab der nächsten mit.

Die Webseite startet mit der LAN-Lobby, bleibt während der Runden erreichbar und endet beim Verlassen der Sitzung. Lokale Bot-Spiele starten keinen Server. Im Browser kannst du einer LAN-Partie beitreten, trainieren oder gegen Bots spielen. Zum Hosten brauchst du die Desktop-Version.

### Bewegung im LAN

Die eigene Figur reagiert lokal auf die Steuerung. Eine frisch gelegte Bombe erscheint bis zur Bestätigung mit einem mintfarbenen Rahmen. Der Host entscheidet über Platzierung, Treffer und Ausscheiden. Bei Verzögerungen gleicht das Spiel kleine Positionsunterschiede schrittweise aus. Andere Figuren bewegen sich zwischen den vom Host gemeldeten Positionen.

## Steuerung

| Taste | Im Spiel |
| --- | --- |
| Pfeiltasten | Frei bewegen, auch diagonal |
| Strg links | Bombe auf dem aktuellen Feld legen |
| Umschalt links | Mit Fernzünder die älteste eigene Bombe zünden |
| Tab halten | Spielstand, Ping, Kills, Selbsttreffer und Siege anzeigen |
| Bild auf / ab oder Mausrad | Im Spielstand blättern |
| Leertaste | Beim Zuschauen die Figur wechseln |
| R | Training neu starten |
| Esc | Rundenmenü öffnen |
| F11 | In der Desktop-Version Vollbild wechseln |

Im Menü navigierst du mit den **Pfeiltasten** oder **Tab** und **Umschalt+Tab**. **Enter** bestätigt den Nickname und setzt den Fokus auf die erste Spieloption. Erst ein weiteres Enter öffnet sie. **Esc** markiert die Zurück- oder Verlassen-Schaltfläche. Erneutes Esc lässt den Fokus dort. **Enter** bestätigt.

Im Training steuern die Pfeiltasten die Figur. Für die Menüauswahl verwendest du dort Tab. Unter **Einstellungen** kannst du die Tasten neu belegen, die Lautstärke ändern und Effekte reduzieren.

![Training mit Tastaturbelegung und sechs Gegenständen](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/v0.8.0/docs/training.jpg)

## Arena und Gegenstände

Unter **Spieloptionen** in der Lobby kannst du lokal oder als LAN-Host einstellen, ob ausgeschiedene Spieler ihre Ausrüstung auf freien Feldern in der Nähe verlieren. Das ist standardmäßig aktiv. Die Tunnelquote ist in 5-Prozent-Schritten von 0 bis 25 % einstellbar (Standard 25 %). Das Spiel multipliziert die Quote mit der Spielerzahl inklusive Bots und rundet auf ganze Tunnelpaare auf. Bei 0 % gibt es keine Tunnel.

Jede Runde beginnt auf einer neuen Zufallskarte. Ein Ring zieht sich um deine Figur zusammen. Du kannst dich sofort bewegen. Wurmlöcher verbinden gleiche Buchstaben und Farben. Eine Bombe am Ausgang blockiert den Eingang. Feuer endet am ersten Gegenstand und zerstört ihn. Die Gasbombe bleibt dabei erhalten.

| Gegenstand | Wirkung |
| --- | --- |
| Bombenlimit | Eine weitere Bombe gleichzeitig legen |
| Tempo | Schneller laufen |
| Reichweite | Längere Feuerstrahlen |
| Fernzünder | Neue normale Bomben zünden nach 5 statt 2,5 Sekunden. Du kannst die älteste vorzeitig zünden. |
| Bombenkick | Eine Bombe durch gerades Anlaufen bis zum nächsten Hindernis schieben |
| Bombensprung | Eine Bombe über eine Kiste oder Mauer auf ein freies Feld werfen |
| Gasbombe | Einmal pro Runde. Nach dem Aufnehmen mit der nächsten Bombenaktion legen. |

Beim Legen der Gasbombe beginnt eine fünfsekündige Fanfare aus Trompeten und Hörnern. Gas breitet sich kreisförmig bis zu drei Felder vom Zentrum aus. Es durchdringt Kisten und Mauern. Nach fünf Sekunden explodiert die Wolke, zerstört Kisten und lässt Mauern stehen. Die Gasbombe bleibt am Ablageort und lässt sich weder per Fernzünder noch durch andere Explosionen vorzeitig zünden.

Mit beiden Schubfähigkeiten gleitet die Bombe nach dem Sprung weiter. Besitzer und Zündzeit bleiben erhalten.

![Rundenstart mit 64 Figuren und Markierung des eigenen Spielers](https://raw.githubusercontent.com/KarlZeilhofer/qbomber/v0.8.0/docs/arena.jpg)

Wenn der letzte Mensch ausscheidet, endet die Runde nach der Sterbeanimation. Der Spielstand erscheint automatisch. Der Host kann **Revanche** oder **Zur Lobby** wählen. Kills, Selbsttreffer und Siege bleiben bei einer Revanche erhalten. Bei Kettenreaktionen zählt der Besitzer der jeweiligen Bombe.

## Wenn der Beitritt scheitert

Alle Rechner müssen sich im selben erreichbaren IPv4-Netz befinden. Verwende möglichst dieselbe Spielversion. Prüfe bei mehreren Netzwerkkarten, ob die angezeigte Adresse zum LAN der Mitspieler gehört.

| Port am Host | Zweck |
| --- | --- |
| TCP 8000–8010 | Webseite, Downloads und WebSocket. Nur den im Link angezeigten Port freigeben. |
| TCP 27640 | Desktop-Verbindung und Spielzustände bei fehlendem UDP |
| UDP 27640 | Laufende Spielzustände für Desktop-Gäste |
| UDP 27641 | Automatische Spielsuche im LAN |

Verwende das Spiel in einem vertrauenswürdigen LAN. HTTP und WebSocket sind unverschlüsselt. Eine Portweiterleitung ins Internet ist nicht erforderlich.

Die Browserfassung wurde mit Chromium und einem Linux-Host sowie einem Windows-Host unter Wine getestet. Ein Lasttest mit 64 gleichzeitigen Browsern steht aus.

## Bauen

Der Linux-Build erstellt standardmäßig die Web-Version, das Windows-ZIP und das Linux-DEB zusammen. Dafür zuerst den MinGW-Build wie unten konfigurieren und Emscripten aktivieren.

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

`-DQBOMBER_BUILD_GAME=OFF` baut die Simulation und Netzwerktests ohne SDL. QBomber läuft auch ohne Audiogerät.

### LAN-Paket mit Browser, Linux und Windows

Zuerst `build-win` für Windows wie oben konfigurieren. Unter Linux mit aktiviertem Emscripten SDK (getestet mit 7.0.5), Python 3 und MinGW-w64 erzeugt `packaging/update-downloads.sh` das vollständige LAN-Paket in `dist/`. CMake lädt CivetWeb und zlib beim Konfigurieren. Auch `cmake --build build` aktualisiert alle drei Versionen. Der Browser lädt die Ressourcen mit der Versionsnummer im URL-Parameter. Nach einem Versionswechsel das Host-Spiel neu starten, damit die laufende Lobby und ihre Downloads dieselbe Version verwenden.

Die beiden Pakete enthalten jeweils beide Plattformprogramme und die gemeinsamen Spielressourcen. Der Host erstellt die Downloads bei der ersten Anfrage aus einer festen Dateiliste und hält sie bis zum Ende der Sitzung im Speicher. Beim Weitergeben die Ordnerstruktur vollständig erhalten.

## Lizenz

QBomber steht unter der [MIT-Lizenz](LICENSE). Herausgeber ist Karl Zeilhofer · zeilhofer@gmail.com.

Die Pakete enthalten die Lizenztexte für Lato (`assets/Lato-LICENSE.txt`), SDL2 (`assets/SDL2-LICENSE.txt`), CivetWeb (`CivetWeb-LICENSE.md`) und zlib (`web/zlib-LICENSE.txt`).
