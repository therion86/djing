# Djing – Hinweise für Claude

Native DJ- und VJ-Software für Windows (C++20, JUCE 9, Media Foundation, Direct3D 11), für den persönlichen Gebrauch. Bedienlogik wie Traktor Pro 3, Videoteil wie Resolume Arena, eigenes dunkles Design.

**Zuerst lesen:** `docs/UEBERGABE.md` (Stand und nächste Schritte), dann `docs/STATUS.md` (was geht, was geprüft ist) und `docs/ARCHITEKTUR.md` (Technik).

## Regeln des Auftraggebers

- Auf Deutsch antworten, kurz. Rückfragen nur, wenn die Entscheidung zwingend nötig ist.
- Nur kostenlose Mittel, keine systemweiten Installationen durch Claude. Abhängigkeiten liegen im Projekt (`external/`, geladen von `scripts/build.ps1`).
- Native Desktop-Anwendung, kein Browser. Kein Cloud-Zwang.
- In Phasen arbeiten. Nach jeder Phase bauen und testen, technische Entscheidungen dokumentieren.
- Keine Mockups und keine simulierten Funktionen. Fertiges und Fehlendes klar kennzeichnen.
- Nie Hardware-Unterstützung behaupten, die nicht am echten Gerät geprüft ist.
- Funktionierende Teile nicht unnötig ändern.
- Audio hat immer Vorrang: keine Datei-, Video-, Netzwerk- oder langen Arbeiten im Audio-Thread.
- Musik- und Videodateien nie ohne ausdrückliche Zustimmung verändern.
- `%APPDATA%\Djing` enthält echte Benutzerdaten. Zum Testen immer `--data-dir <Ordner>` verwenden.

## Bauen und testen

    powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Test

Weitere Schalter: `-Run`, `-TestsOnly`, `-Config Debug`, `-Clean`, `-Asan`. Paket: `scripts\package.ps1`.

## Konventionen

- Jede bedienbare Funktion ist ein Eintrag in der ControlRegistry (`src/core/ControlCatalog.cpp`). Oberfläche, MIDI und Tests nutzen denselben Weg.
- Texte mit Umlauten im Code mit `T8("…")`. Oberfläche und Kommentare auf Deutsch.
- Neue Quelldateien in `CMakeLists.txt` eintragen, Tests nach `tests/`.
- Djing und JUCE stehen unter AGPLv3 (`LICENSE`): Der Quellcode jeder weitergegebenen Fassung muss offen sein. Neue Abhängigkeiten müssen dazu passen.
