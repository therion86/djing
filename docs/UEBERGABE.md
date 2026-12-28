# Übergabe

Stand: 25.12.2026, Version 1.5.0.

## Startprompt für einen neuen Chat

> Lies CLAUDE.md, docs/UEBERGABE.md, docs/STATUS.md und docs/ARCHITEKTUR.md. Baue das Projekt mit `scripts\build.ps1 -Test` und sag mir kurz, ob alles läuft. Danach geht es mit der Handprobe des Traktor Kontrol S4 MK3 weiter.

## Stand

- Phasen 1 bis 12 sind umgesetzt. Einzelheiten und offene Hardwareproben stehen in `STATUS.md`.
- Release-Build: auf dem zweiten PC (RTX 3050 Laptop und Intel Iris Xe) bestehen alle Tests, solange der Prozessor vollen Takt hat. Einer schwankt, auch ohne Phase 9, und scheiterte in drei der ersten vier vollen Läufe: *Titelanzeige: "zu wenige Bilder"*. In diesen Läufen lagen mit Zurücklesen des Bildes rund 200 ms zwischen zwei Bildern, ohne Zurücklesen lief das Video mit etwa 30 Bildern/s. Am selben Tag scheiterten in acht Läufen zeitkritische Videotests (Titelanzeige, *ClipPlayer: Laufende Wiedergabe in Schleife*, Video-Engine), während der Prozessor gedrosselt lief (Audio-Rechenzeit doppelt so hoch wie sonst). Dazwischen, bei vollem Takt, bestanden der Stand vor Phase 10 und der neue Stand je zweimal mit gleichen Messwerten. Wahrscheinliche Ursache ist die Drosselung des PCs. Der alte Stand wurde unter Drosselung nicht gemessen. Erste Prüfung: Netzteil, Energiemodus, Lüfter. Das Paket für 1.4.1 ist gebaut, der Oberflächentest damit besteht. Releases laufen über `scripts\release.ps1` und GitHub Actions (siehe README), dort noch nicht erprobt.
- **Neu am 26.12.2026 am Haupt-PC:** Historie je Abend, Export als Text, Reihenfolge der Playlists. Am 28.12.2026: Tags in Dateien schreiben, Haken für gespielte Songs, Spalte #. Alle Tests im Release-Build bestanden, beim ersten Lauf störte ein nebenher laufendes Spiel die Videotests.
- **Noch offen aus Phase 8, nur direkt am Haupt-PC ohne Remotedesktop:**
  - 60-Minuten-Belastungsprobe des Pakets wiederholen. Beim ersten Versuch war eine Remotedesktop-Verbindung aktiv, sie verändert Monitore und Ton und bremst das Bild (Pausen bis 15 s). Bis Minute 11 kein Absturz, kein gemeldeter Aussetzer; als Nachweis zählt das nicht. Das Ergebnis gehört in `STATUS.md`, Abschnitt *Belastungstest*.
  - Debug-Tests wiederholen (`scripts\build.ps1 -Config Debug -Test`). Zuletzt scheiterte ein Test mit „zu wenige Bilder“ (Bildrate der Video-Engine), während Belastungsprobe und Remotedesktop liefen. Ob das die Ursache war, ist nicht bestätigt.

## Zweiter PC einrichten

1. Git und die *Visual Studio Build Tools* mit „Desktopentwicklung mit C++“ (enthält CMake und Ninja) müssen vorhanden sein.
2. Repository klonen, `scripts\build.ps1 -Test` ausführen. Beim ersten Mal lädt das Skript JUCE und Signalsmith nach `external/`.

Nicht im Repository: `external/`, `build/`, `dist/`, Testvideos sowie die Einstellungen und die Bibliothek aus `%APPDATA%\Djing`.
Nur am Haupt-PC möglich: Tests mit Traktor Kontrol Z1, zwei Ausgabemonitoren und dem Licht-Node.

Vor dem Gerätewechsel immer committen und pushen, am anderen Gerät zuerst pullen.

## Als Nächstes: Lichtsteuerung

Wunsch: einfache Oberfläche und schöne Steuerung, integriert in Djing.
Vorhanden: grandMA3 4Port Node, Anschluss über LAN. Die Lampen pflegt der Auftraggeber selbst ein, Modelle sind für die Entwicklung nicht nötig.

Vorgeschlagene Aufteilung, vom Auftraggeber noch nicht im Einzelnen bestätigt:

| Phase | Inhalt |
|---|---|
| 9 | Ausgabe über Art-Net und sACN, Patch, Gerätebibliothek (GDTF) – **umgesetzt** |
| 10 | Gruppen, Presets, Cues, Abspieler – **umgesetzt** |
| 11 | Fertige und eigene Effekte im Takt, Licht zum Song – **umgesetzt** |
| 12 | Layouts (Lampen, Tasten, Bilder frei anordnen) und Macros; ersetzt auf Wunsch des Auftraggebers die 2D-Bühnenansicht – **umgesetzt** |

**Probe an der Hardware:** Node und eine Lampe laufen über sACN (Ergebnisse in `STATUS.md`). Offen sind mehrere Lampen, Cues, Effekte und Licht nach Sound am echten Gerät sowie die Störung über Art-Net.

**Nächster Schritt, Traktor Kontrol S4 MK3:** Profil fertig (`KontrolS4Mk3.cpp`), Reglerstellungen stimmen mit dem Gerät überein. Offen ist die Handprobe mit dem Auftraggeber: jede Taste und LED, Richtung von Tempofader und Jogwheel, Farben, Pegel, Leuchtring. Rohdaten zeigt `DjingTests --controllers --raw 17cc 1720 <Sekunden>`.

Festlegungen:
- Art-Net/sACN senden, das MA-eigene Netzprotokoll nicht nachbauen. Der Node muss dafür in Mode 2 stehen, am Gerät bestätigt.
- Eigener Thread für die Ausgabe. Audio behält Vorrang.
- Stroboskop ist beim Start immer aus, Blackout immer erreichbar.
- Alle Lichtfunktionen über die ControlRegistry, damit MIDI Learn sofort geht.
