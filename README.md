# Djing

Native DJ- und VJ-Software für Windows (C++20, JUCE 9).

**Stand: Version 1.5.0, Phasen 1 bis 12 umgesetzt.** Vier Decks mit Beat-Sync, Hot Cues, Loops, Key Lock und Effekten sowie eine Musikbibliothek mit BPM- und Tonart-Analyse und Steuerung per MIDI- und HID-Controller. Dazu Videos, die den Songs folgen, eine Clip-Matrix mit drei Layern und eine Videoausgabe auf dem zweiten Bildschirm. Neu: Lichtsteuerung über Art-Net und sACN mit Patch, Import von GDTF und grandMA2, Gruppen, Presets, Cues, Abspieler, Effekten nach Takt oder Sound (Lichteffekte), Licht zum Song, frei gestaltbaren Layouts und Macros. Am echten Gerät geprüft ist davon die Ausgabe über sACN mit einem MA-Node und einer Lampe.

## Starten

`Djing.exe` aus `dist/Djing-1.5.0/` starten. Sie braucht keine Installation und lässt sich auf einen anderen PC mit Windows 10 oder 11 (64 Bit) kopieren.
Bedienung: [docs/ANLEITUNG.md](docs/ANLEITUNG.md). Geprüfte Geräte und Grenzen: [docs/STATUS.md](docs/STATUS.md).

## Bauen

In VS Code: `Strg+Umschalt+B` baut, *Aufgabe ausführen → Djing: Bauen und starten* startet.

Im Terminal:

    powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Run

| Option | Wirkung |
|---|---|
| `-Run` | nach dem Bauen starten |
| `-Test` | Unit-Tests und Oberflächentest ausführen |
| `-Config Debug` | Debug-Build |
| `-Clean` | Build-Ordner vorher löschen |
| `-Asan` | Build zur Suche nach Speicherfehlern (`build/asan`) |

`scripts\package.ps1 [-Test]` baut die Weitergabe-Version samt Zip nach `dist/`.

### Release auf GitHub

1. Version in `CMakeLists.txt` erhöhen, in `CHANGELOG.md` einen Abschnitt dafür schreiben, committen und pushen.
2. `scripts\release.ps1` starten. Es prüft alles und setzt den Tag, z. B. `v1.5.0`; mit `-Check` prüft es nur.
3. GitHub baut das Paket, testet es (ohne die Bildtests, dort gibt es keine Grafikkarte) und legt einen **Entwurf** an.
4. Unter *Releases* den Entwurf ansehen und veröffentlichen.

Das Skript lädt JUCE und Signalsmith Stretch beim ersten Mal nach `external/` und lädt die MSVC-Umgebung nur für den eigenen Prozess.
Es installiert nichts im System. Ergebnis: `build/release/Djing_artefacts/Release/Djing.exe`
(statisch gelinkt, ohne weitere Dateien lauffähig).

Zum Debuggen mit F5 wird die kostenlose VS-Code-Erweiterung *C/C++* (`ms-vscode.cpptools`) benötigt.

## Daten

Einstellungen, Bibliothek (`library.db`, tägliche Sicherung `.bak`), Controller-Belegungen (`controllers/`), Licht-Patch und Lichtshow (`licht.json`), Lampentypen (`lampen/`), Bilder der Layouts (`bilder/`), Vorschaubilder (`thumbs/`), Absturzberichte (`crash/`) und Log (`djing.log`) liegen in `%APPDATA%\Djing`. Mit `--data-dir <Ordner>` lässt sich ein anderer Ort wählen,
mit `--track-a <Datei>` bis `--track-d <Datei>` werden beim Start Tracks geladen.
Solange Djing läuft, merkt sich `sitzung.json` geladene Tracks und Positionen, um sie nach einem Absturz wiederherzustellen.

## Lizenz

Djing steht unter der [GNU AGPLv3](LICENSE), wie JUCE, auf dem es aufbaut. Benutzen, ändern und weitergeben ist kostenlos. Wer eine veränderte Fassung weitergibt, muss ihren Quellcode unter derselben Lizenz offenlegen.

Signalsmith Stretch und Signalsmith Linear (MIT) liefern den Key Lock. SQLite kommt aus Windows (`winsqlite3`).
