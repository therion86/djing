# Änderungen

Jede Version braucht hier einen Abschnitt. Sein Text erscheint im Release auf GitHub.

## 1.5.0

**Neu**
- Historie je Abend statt je Tag: Jeder Programmstart beginnt eine neue Liste. Nur wirklich gespielte Songs zählen, Vorhören nicht. Djing behält sie 60 Tage
- Historie und Playlists als Textdatei speichern, eine Zeile je Song: Interpret - Titel
- Playlist exportieren (ohne Songs) und auf einem anderen PC importieren: Djing sucht die Songs in der dortigen Bibliothek, auch wenn sie woanders liegen, und fragt nach, wenn etwas nicht eindeutig ist
- Playlist exportieren (USB): kopiert die Songs in einen Ordner mit dem Namen der Playlist, auf Wunsch mit Videos. Der Ordner lässt sich am anderen PC als Playlist importieren
- BPM auch für live eingespielte Songs mit leicht schwankendem Tempo, die bisher ohne BPM blieben. Djing analysiert Songs ohne BPM nach dem Update einmal neu
- Playlists: Reihenfolge per Ziehen ändern, einen Abend als Playlist übernehmen
- Titel, Interpret, Album und Genre direkt in der Liste ändern (Doppelklick, Rechtsklick oder F2), gespeichert in der Musikdatei: MP3, M4A, FLAC, WAV, AIFF, OGG, WMA
- Bibliothek: Haken **✓** für heute schon gespielte Songs, Spalte **#** mit der Stelle in Playlist und Historie
- Tags in WAV und AIFF werden gelesen
- Traktor Kontrol S4 MK3 ohne Traktor nutzbar: Decks A bis D, Mixer, Effekte, Pads mit vier Modi, Drehgeber, Jogwheels, LEDs und Pegel. Noch nicht von Hand am Gerät geprüft; Motoren und Displays bleiben aus
- Hot Cues lassen sich auch per Controller löschen
- Licht nach Sound: Effekte folgen wahlweise dem Takt oder der Lautstärke von Bass, Mitten, Höhen oder Gesamtmix. Bass, Mitten und Höhen reagieren auf einzelne Schläge und passen sich dem Song an. Vier fertige Effekte: Bass-Puls, Pegelanzeige, Höhen-Blitzen, Bass-Farbe
- Lichteffekte mit der Maus zeichnen: Punkte in der Verlaufskurve ziehen, Zwischenpunkte per Doppelklick, Zeitleiste für Dauer und Überblendung
- Ansicht *Parallel*: Wellenformen der Decks über die ganze Breite direkt untereinander im selben Zeitmaßstab, für Übergänge (Strg+0)
- Tasten für die Decks: Q W E R und A S D F für Cue, Play, einen Takt vor und zurück, Strg+Q und Strg+A laden den gewählten Song (auch Umschalt+Pfeil)
- Tasten frei belegbar unter *Einstellungen → Tastatur*, auch für Sync, Loops, Pitch Bend und Hot Cues auf allen vier Decks
- Farben der Wellenformen wählbar: Deckfarbe, Lautstärke oder Frequenzen
- Bibliothek: Lupe in den Spalten Titel und Interpret, ein Klick sucht direkt danach
- Musikvideos passen sich selbst an den Song an: Djing vergleicht die Tonspuren und gleicht Einsatz, Tempo und zusätzliche Szenen aus. Ansicht zum Prüfen und Nachstellen mit Bild und beiden Tonspuren
- Ein auf das Deck gezogenes Video bleibt dem Song fest zugeordnet
- Bibliothek: Spalte **V** ganz vorne zeigt Songs mit Video, hell = fest zugeordnet, blass = über den Dateinamen gefunden
- Seite *Verbindung*: Bei sACN gibt es keine Node-Suche mehr, sie wird dort nicht gebraucht

**Geändert**
- Doppelklick in der Bibliothek lädt keinen Song mehr, er ändert das Feld. Laden: ziehen, Strg+Q für Deck A, Strg+A für Deck B, Eingabetaste oder Rechtsklick
- Strg+A wählt in der Songliste nicht mehr alles aus
- Markierter Text in Eingabefeldern ist jetzt lesbar
- *Gespielt* und *Zuletzt* zählen nur noch Songs, die im Master zu hören waren
- CUE halten spielt immer, auch wenn der Druck den Cue-Punkt gerade erst gesetzt hat
- Behoben: Per Tastatur oder Controller gehaltene Tasten (CUE, Hot Cues, Loop Roll, Pitch Bend) wurden sofort wieder losgelassen
- Laden per Controller auf ein laufendes Deck ist gesperrt
- Djing sendet Lichtdaten durchgehend mit 40 Bildern/s statt nur bei Änderungen

**Geprüft:** Lichtausgabe über sACN am grandMA3 onPC 4Port Node (Mode 2) mit einer LED-Lampe.

**Bekanntes Problem:** Über Art-Net ging die Lampe an diesem Node alle 2 bis 3 Sekunden aus und an. Dort sACN benutzen.

## 1.4.1

Erste Version als Release auf GitHub. Windows 10 oder 11 (64 Bit), Zip entpacken und `Djing.exe` starten, keine Installation.

**Neu seit 1.0.0**
- Lichtsteuerung über Art-Net und sACN mit Patch, Import von GDTF und grandMA2
- Gruppen, Presets, Cues und acht Abspieler
- 16 fertige Effekte im Takt der Musik
- Licht zum Song: Cues starten an festen Stellen
- Frei gestaltbare Layouts und Macros

**Behoben**
- Umlaute in OGG-Tags waren falsch, wenn Windows die OGG-Erweiterung fehlt

**Noch nicht geprüft:** Die Lichtsteuerung lief bisher an keinem echten Node und keiner echten Lampe.

Djing steht unter der GNU AGPLv3. Benutzen und Weitergeben ist kostenlos.

Windows warnt beim ersten Start möglicherweise vor einer unbekannten App, weil das Programm nicht signiert ist.

## 1.4.0

Nicht veröffentlicht, der Bau auf GitHub fand den OGG-Fehler.
