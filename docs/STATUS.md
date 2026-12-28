# Funktionsstatus

Verbindlich ist die Ansicht *Einstellungen → Funktionsstatus*: Sie wird zur Laufzeit aus der ControlRegistry erzeugt.

| Phase | Inhalt | Stand |
|---|---|---|
| 1 | Projektstruktur, Build, Hauptfenster, Oberfläche | **fertig** |
| 2 | Audio-Engine, zwei Decks, Mixer, Soundkarten, Kopfhörer-Cue | **fertig**, Hörprobe an echten Kopfhörerausgängen offen |
| 3 | BPM, Beatgrid, Sync, Cues, Loops, Effekte, Bibliothek | **fertig** |
| 4 | Controller-Erkennung, MIDI Learn, Mapping-Editor | **fertig**, Handprobe an Kontrol Z1 und S4 MK3 offen; andere Geräte nur über MIDI Learn |
| 5 | Vier Decks (Audio), Mehrkanal, Internal/External Mixing | **fertig**, External Mixing noch nicht an einem DJ-Mixer geprüft |
| 6 | Video-Engine, Song-Video-Verknüpfung, Clip-Matrix | **fertig**, längerer Live-Einsatz und viele echte Videodateien offen |
| 7 | Projektionsmapping | **fertig**, auf zwei Monitoren geprüft; Probe mit echten Projektoren offen |
| 8 | Optimierung, Stabilitäts- und Hardwaretests, Paket | **fertig**, längerer echter Auftritt offen |
| 9 | Licht: Art-Net, sACN, Patch, Lampenbibliothek mit GDTF | **fertig**, sACN an Node und Lampe geprüft, Art-Net dort gestört |
| 10 | Licht: Gruppen, Presets, Cues, Abspieler | **fertig**, noch an keiner Lampe geprüft |
| 11 | Licht: Effekte im Takt, Licht zum Song | **fertig**, noch an keiner Lampe geprüft |
| 12 | Licht: Layouts und Macros (statt 2D-Bühnenansicht) | **fertig**, noch an keiner Lampe geprüft |

## Erste Lichtprobe am Gerät (25.12.2026, zweiter PC)

| Geprüft | Ergebnis |
|---|---|
| grandMA3 onPC 4Port Node (Software 3.9.60.89) in Mode 2, sACN Multicast, XLR A, eine RGBW-LED-Lampe im 5-Kanal-Modus mit dem mitgelieferten Lampentyp | läuft durchgehend, vom Auftraggeber bestätigt |
| Derselbe Node über Art-Net | Dimmer und Farbe kommen an, die Lampe geht aber alle 2 bis 3 s aus und an. Auch mit 40 statt gut einem Paket je Sekunde. **Ursache unbekannt** |
| Suche nach Art-Net-Geräten | Node gefunden (Universen 0 bis 3), aber erst mit PC-Adresse 10.x und Maske 255.0.0.0 |
| Derselbe Aufbau mit grandMA2 onPC, vermutlich über MA-Net2 | läuft, damit sind Kabel, Adapter und Lampe in Ordnung |
| Node im grandMA3-Modus | keine Webseite, keine Antwort auf die Suche |

`DjingTests.exe --nodes` zeigt Netzwerkanschlüsse und gefundene Art-Net-Geräte, verändert nichts.

## Verlaufskurve der Lichteffekte (1.5.0)

Punkte ziehen, Zwischenpunkt per Doppelklick, Überblendungen und Schrittgrenzen in der Zeitleiste. Geprüft: Rechnung der Punkte, Doppelklick und Ziehen mit simulierter Maus, Darstellung ab 1060 × 736. **Nicht geprüft:** Rechtsklick-Menü und Zeitleiste von Hand, Wirkung an der echten Lampe. **Fehlt:** Kurvenform je Punkt, 2D-Bahn für Pan/Tilt.

## Licht nach Sound (1.5.0)

| Geprüft (25.12.2026, zweiter PC) | Ergebnis |
|---|---|
| Pegel mit künstlicher Bassdrum bei 44,1, 48 und 96 kHz: jeder Schlag bei 125 BPM, leiser Song, Stille, stehendes Audiogerät | bestanden |
| Blitzgrenze bei acht Schlägen je Sekunde | höchstens drei Anstiege je Sekunde |
| Laufendes Deck bis zum Licht, ohne Soundkarte | bestanden |
| Acht echte Songs aus den 80ern, gerechnet ohne Lampe | "99 Luftballons" mit Schlagzeug etwa 16 Bass-Schläge je 10 s (96 BPM), "Another One Bites the Dust" 18 (110 BPM), "Teardrops" 22 (133 BPM); bei "Der Kommissar" und AC/DC unregelmäßiger |
| Vorhandene Show bekommt die vier neuen Effekte nur auf freie Plätze | bestanden |

**Nicht geprüft:** Eindruck an der echten Lampe mit der neuen Schlagerkennung, Verzögerung zwischen Ton und Licht (sie wird bei Sound nicht ausgeglichen), Betrieb mit externem Mixer.

## Video an den Song anpassen (1.5.0)

Djing findet Einsatz, Tempo und Schnitte selbst, dazu eine Ansicht zum Prüfen und Verschieben. Getestet mit künstlicher Musik (Vorspann, 1,66 % anderes Tempo, zusätzliche Szene, Rauschen, falsches Lied, Stille) und mit einem echten Musikvideo (Falco, Jeanny): In zwei Albumfassungen zu 100 % gefunden, Tempo 1,66 % langsamer als die CD, zwei kleine Schnitte; ein anderes Lied wurde abgelehnt. **Nicht geprüft:** weitere echte Videos, Schnitte mit großen Sprüngen bei hochauflösendem Material.

## Historie je Abend, Export, Playlist-Reihenfolge (1.5.0)

Automatisch getestet: Unterscheidung von Vorhören und Spielen, ein Abend je Start, Fortsetzen nach einem Absturz, Löschen nach 60 Tagen, Text für den Export, Umsortieren, Umstellung älterer Datenbanken, Anzeige in der Oberfläche. **Nicht von Hand bestätigt:** ein echter Abend, der Speicherdialog, Ziehen in der Playlist mit der Maus.

Grenzen:
- Bei External Mixing kennt Djing die Fader des Mischpults nicht. Dort zählt ein Song nach 90 Sekunden Laufzeit, auch beim Vorhören.
- Wer mit offenem Fader über den Master vorhört, erzeugt ebenfalls Einträge.
- Einträge von vor 1.5.0 stammen aus der alten Zählung (30 Sekunden Laufzeit, auch Vorhören).
- Wird ein Song aus der Bibliothek entfernt, verschwindet er auch aus der Historie.

## Tags in Dateien schreiben, schon gespielt (1.5.0)

| Geprüft (28.12.2026, Haupt-PC) | Ergebnis |
|---|---|
| Testdateien MP3 (ID3 2.2, 2.3, 2.4, nur ID3v1, ohne Tags), M4A, FLAC, WAV, AIFF, OGG, WMA | geschrieben, Ton Sample für Sample gleich |
| Kopien von 119 echten Songs, fast nur MP3 | alle geschrieben; Cover, Kommentare und übrige Felder laut ffprobe unverändert |
| Beschädigte Tags, schreibgeschützte Datei | abgelehnt, Datei unverändert |
| Playlist exportieren und importieren: andere Pfade, gleiche Dateinamen, Rückfrage, Cues, Videos, zweiter Export | automatisch bestanden, mit zwei Bibliotheken auf einem PC |
| Ändern in der Zelle und Dialog mit F2, bis in Datei und geladenes Deck; Haken und Nummer | automatisch bestanden |

**Nicht geprüft:** Playlist-Export auf einen echten USB-Stick und Import an einem zweiten PC; ob Traktor seine eigenen Daten in geänderten Dateien weiter findet (die Felder bleiben erhalten), rohe AAC-Dateien (`.aac`).

Grenzen: nur ein Song auf einmal; Djing schreibt nicht, solange der Song gerade geladen wird; WAV und AIFF über 1,5 GB lehnt es ab.

## Decktasten, Lupe, Wellenfarben (1.5.0)

Q W E R und A S D F für Cue, Play, Takt vor und zurück; Lupe in den Spalten Titel und Interpret; Farben der Wellenformen nach Deck, Lautstärke oder Frequenzen (`ui.wave.colours`). Tasten änderbar unter *Einstellungen → Tastatur* (`KeyMap`, gespeichert als `keys.<Control-ID>`). Automatisch getestet. CUE halten per Tastatur ist vom Benutzer bestätigt. **Nicht von Hand bestätigt:** Halten von CUE, Hot Cues, Loop Roll und Pitch Bend am S4 MK3.

## Ansicht Parallel: Wellenformen untereinander (1.5.0)

Laufende Wellenformen über die ganze Breite statt in den Decks, für zwei bis vier Decks, gemeinsamer Zeitmaßstab und Zoom, abschaltbar (`ui.show.waves`). Die Decks behalten die Übersicht des ganzen Songs. Reicht die Fensterhöhe nicht, zeigt jedes Deck wieder seine eigene Wellenform. Geprüft mit Testsongs ohne Soundkarte: Layout in 256 Ansichten von 1024 × 640 bis 3840 × 2160, Pitch, stehendes Deck, Tastenkürzel. **Nicht geprüft:** im echten Set, Rechenlast über längere Zeit.

## Phase 12 im Detail

Auf Wunsch statt der 2D-Bühnenansicht: frei gestaltbare Layouts und Macros.
Funktioniert: 8 Layouts mit Lampen, Tasten, Fadern, Bildern und Text (je bis zu 1000 Elemente); Verschieben, Größe, Raster, Reihe/Spalte/Raster/Kreis, Ebenen, Farben, Rückgängig; getrenntes Bedienen und Bearbeiten; Lampen mit aktueller Farbe und Helligkeit einschließlich Master und Blackout; Auswahl per Rahmen in Zugrichtung;
16 Macros mit bis zu 64 Schritten und Pausen; Umschalten der Layouts und Starten der Macros über die ControlRegistry, damit auch per MIDI Learn.

| Geprüft (24.12.2026, zweiter PC) | Ergebnis |
|---|---|
| Anordnen von 200 Lampen, freie Plätze, Zugrichtung, entfernte Lampen, Bildkopie, Neustart, fehlerhafte Datei | bestanden |
| Macros: Reihenfolge, Pausen, Abbruch, Werte, SPEICHERN während eines Macros (gestellte Uhr) | bestanden |
| Beide Seiten im Lichtfenster: aufbauen, ziehen, rückgängig, bedienen, Taste mit Layoutwechsel, bei 1060 × 736 und 1240 × 816 | bestanden |

**Nicht geprüft:** echte Lampen, MIDI-Controller, die Auswahlmenüs und der Dateidialog von Hand, Belastungstest mit offenem Layout.

Grenzen:
- Die Fläche hat das Format 16:9 und passt sich dem Fenster an, kein Zoom. Bilder liegen immer hinter Lampen und Tasten.
- Farbräder und Gobos zeigt das Layout nicht, solche Lampen erscheinen weiß. Die Anzeige wird bei laufenden Effekten etwa zehnmal je Sekunde erneuert.
- Macros lassen sich nicht durch Mitschneiden aufnehmen und kennen keine Bedingungen oder Wiederholungen.
- Das zuletzt gezeigte Layout wird erst mit der nächsten gespeicherten Änderung gemerkt.
- Djing löscht nicht mehr benutzte Bilder im Ordner `bilder` nicht.

## Phase 11 im Detail

Funktioniert: 24 Effekt-Plätze, 16 davon mit fertigen Effekten belegt; je bis zu 32 Schritte mit Breite und Übergang, Verteilung, Gruppen, Blöcke, Flügel, vier Laufrichtungen, drei Kurven; Dimmer, Farbe, Position und Strahl;
Position relativ oder absolut; Speichern in Presets und Cues; Änderungen wirken überall; Live-Vorschau; Takt vom Tempo-Master, von Hand oder getippt, Tempofaktor ¼ bis 4; Licht zum Song mit beliebig vielen Einsätzen.

| Geprüft (24.12.2026, zweiter PC) | Ergebnis |
|---|---|
| Verlauf, Verteilung, alle 16 Vorgaben, Speichern, Neustart, Blitzgrenze (Rechentest) | bestanden |
| Effekte als Art-Net-Pakete über den eigenen PC (127.0.0.1) | bestanden |
| Laufendes Deck bis zum Licht (Testsong mit 125 BPM, ohne Soundkarte): Takt, Sprung vor und zurück, Einsätze, Weiterlaufen nach dem Stopp | Abweichung unter 0,06 Schlägen, Einsätze richtig |
| Musikbibliothek ohne Lichteinsätze (Stand 1.2.0) wird erweitert, der Track bleibt erhalten (Testdatenbank) | bestanden |
| 200 Lampen mit Effekt auf drei Farben | 0,086 ms je Bild von 25 ms |
| Seite *Effekte* und Fenster *Licht zum Song* über die echten Bedienelemente | bestanden |

**Nicht geprüft:** echte Lampen und Node (Aussehen der Effekte, Verzögerung zwischen Ton und Licht), Bedienung über einen MIDI-Controller, Belastungstest mit laufenden Lichteffekten.

Grenzen:
- Schritte kennen keine eigene Beschleunigung, nur Übergang und eine Kurve für den ganzen Effekt.
- Alle Effekte teilen einen Takt; das Tempo unterscheidet sich über die Dauer in Schlägen.
- Je Kanal läuft nur ein Effekt.
- Ist das Beatgrid eines Songs falsch, liegt auch das Licht daneben.
- Springt man vor den ersten Lichteinsatz eines Songs zurück, bleibt das Licht stehen.
- Ohne Strobe-Freigabe gilt die Grenze von drei Blitzen je Sekunde für jede Lampe einzeln, nicht für alle zusammen.

## Phase 10 im Detail

Funktioniert: 16 Gruppen, 32 Presets (alles oder nur Dimmer, Farbe, Position, Strahl), 8 Abspieler mit je bis zu 500 Cues; Fade, automatisches Weiterschalten, Wiederholen, Go, Zurück, Aus, Flash und Fader;
Cues benennen, ordnen, ersetzen, ergänzen, löschen und zum Bearbeiten laden; ein geändertes Preset ändert alle Cues, die es benutzen; Speichern in `licht.json`. Alle Tasten und Fader sind Einträge der ControlRegistry.

| Geprüft (24.12.2026, zweiter PC) | Ergebnis |
|---|---|
| Speichern, Abrufen, Überblenden, Zusammenspiel zweier Abspieler, Flash, Folgen, Lampenwechsel, Neustart (Rechentest mit gestellter Uhr) | bestanden |
| Überblendung als Art-Net-Pakete über den eigenen PC (127.0.0.1), Fader und Blackout währenddessen | bestanden |
| Seite *Show* über die echten Tasten samt Rückfrage beim Überschreiben, bei 1060 × 736 und 1240 × 816 | bestanden |

**Nicht geprüft:** echte Lampen und Node, Bedienung über einen MIDI-Controller, Belastungstest mit laufenden Abspielern, die Dialoge *Umbenennen* und *Löschen*.

Grenzen:
- Eine Zeit je Cue; keine getrennten Zeiten für Helligkeit und Farbe, keine Verzögerung.
- Bewegungen im Dunkeln werden nicht vorgezogen: Startet ein Cue eine dunkle Lampe an neuer Stelle, sieht man die Fahrt.
- Automatische Folgen schalten höchstens alle 0,2 s weiter, damit sie die Strobosperre nicht umgehen. *Flash* und schnelles Go von Hand begrenzt Djing nicht.
- Wird während einer Überblendung ein Preset, ein Cue-Inhalt oder der Patch geändert, springt sie ans Ende.

## Phase 9 im Detail

Funktioniert: Ausgabe über Art-Net (Broadcast oder an eine IP) und sACN (Multicast oder an eine IP) mit bis zu 32 Universen; Wahl des Netzwerkanschlusses; Suche nach Art-Net-Geräten;
Patch mit automatischer Adressvergabe, Mehrfachauswahl, Warnung bei Überschneidung, Pan/Tilt-Umkehr; Import von GDTF und grandMA2 (`.xml`, `.xmlp`) samt Suche in der Bibliothek einer installierten grandMA2 onPC; eigene Lampen Kanal für Kanal; acht allgemeine Lampentypen;
Steuern der gewählten Lampen über Farbfeld, Positionsfeld, 18 Regler und alle Einzelkanäle; Master, Blackout, Strobosperre, *Finden*. Regler und Tasten sind per MIDI Learn belegbar (im Lichtfenster nicht eigens getestet).

| Geprüft (24.12.2026, zweiter PC) | Ergebnis |
|---|---|
| Aufbau der Pakete Byte für Byte (Art-Net, sACN) | wie im Test aus den Protokollbeschreibungen abgeleitet |
| Senden, Blackout, Wiederholung, Abmelden über den eigenen PC (127.0.0.1) | bestanden |
| Dimmer, 16 Bit, Umkehr, CMY, Strobosperre, GDTF mit Pixeln, defekte Dateien, Neustart | bestanden |
| Bibliothek von grandMA2 onPC 3.9.61 | 36 691 von 36 856 Dateien gelesen; 165 brauchen mehrere Startadressen und werden abgelehnt; Blackout rechnerisch bei allen dunkel |

**Nicht geprüft:** mehrere Lampen und Universen am echten Node, echte GDTF-Dateien von Herstellern (nur eine selbst geschriebene Testdatei), Belastungstest mit Lichtausgabe.

Grenzen:
- Handwerte gelten bis zum Beenden, gespeichert wird über Presets und Cues.
- Pixel einer Leiste lassen sich nur einzeln über die Kanalliste, sonst gemeinsam steuern.
- dot2-Dateien sind nicht geprüft. grandMA3-XML wird nicht gelesen, Djing verweist auf den GDTF-Export.
- GDTF-Modi mit mehreren Startadressen werden nicht unterstützt, Djing meldet sie.
- Eingebaute Blitz- und Automatikprogramme einer Lampe erkennt die Strobosperre nur, wenn der Kanal als Strobe gekennzeichnet ist.

## Phase 8 im Detail

Neu: Wiederherstellung von Tracks und Positionen nach einem Absturz, Absturzbericht in `crash/`, Rückfrage beim Beenden mit laufender Musik, kein Ruhezustand
während der Wiedergabe, flüssigerer Start der Videoausgabe, Programmsymbol, Paket ohne Installation.

Behoben:
- Videos in MP4 und MOV liefen je nach Datei zwei Bilder (66 ms) zu spät.
- Bei MKV und WebM fehlte jedes zweite Bild.
- Unlesbare Dateien verbrauchten bei jedem Versuch Windows-Handles. Djing öffnet sie jetzt erst wieder, wenn sie sich geändert haben.

### Belastungstest

`Djing.exe --data-dir <Ordner> --stress <Testordner> <Minuten> [Monitor]` bedient das Programm zufällig: 316 Bedienelemente, Laden, Springen, Clips, Mapping,
Bibliothek, Ausgabe an/aus, simulierter Verlust der Grafikkarte, Neuöffnen der Soundkarte. Der Testordner enthält `musik` und `videos`; das Ergebnis steht dort in `belastung.txt`.

Ergebnis der 60-Minuten-Probe des Pakets: steht noch aus (erster Versuch durch Remotedesktop verfälscht). Frühere Läufe über 9 und 6 Minuten (15 907 und 10 690 Aktionen): 0 Aussetzer im Ton, kein Absturz.

Dazu: Build mit AddressSanitizer (Unit-Tests und 6 Minuten Belastung mit 5 604 Aktionen ohne Speicherfehler), statische Analyse ohne ernste Funde.

### Videoformate

Geprüft auf diesem PC (Windows 11, GTX 1060) mit nummerierten Bildern, 15 Sprünge je Datei. „Springen“ ist die mittlere Zeit, bis das neue Bild steht.

| Format | Ergebnis | Springen |
|---|---|---|
| MP4/MOV mit H.264, auch 60 Bilder/s, hochkant, seltene Schlüsselbilder | bildgenau | 30–75 ms |
| MP4 mit HEVC | bildgenau | 135 ms |
| MKV mit H.264 | bildgenau | 50 ms |
| WebM mit VP9 / VP8 | bildgenau | 15 / 175 ms |
| AVI mit MJPEG / MPEG-4 | bildgenau | 10 / 25 ms |
| WMV | bildgenau | 470 ms |
| MKV mit HEVC 10 Bit | bildgenau, aber träge | 870 ms |
| MP4 mit AV1 | läuft, nach Sprüngen teils einige Bilder daneben | 110 ms |
| H.264 in 10 Bit oder 4:4:4, ProRes | nicht abspielbar, Djing meldet es | – |
| MPG, TS | werden nicht angeboten, Windows springt darin ungenau | – |

### Nicht geprüft

Ein echter Auftritt über mehrere Stunden, andere PCs und Grafikkarten (AMD, Intel), Abziehen von Soundkarte oder Monitor im Betrieb, echter DJ-Mixer mit 6 bis 8 Kanälen, echte Projektoren.

## Phase 1 im Detail

Funktioniert: Zwei-/Vier-Deck-Ansicht, Ein-/Ausblenden von Mixer, Effekten, Bibliothek und Video, ziehbare
Trennleisten, Vollbild, Skalierung 80–150 %, Tastenkürzel, automatisches Speichern und Wiederherstellen
(auch nach beschädigter Datei), Log, Messung von CPU-Last und Speicher.

## Phase 2 im Detail

Funktioniert: zwei Decks mit Play/Cue, Springen, farbiger Wellenform und Übersicht; Gain, Dreiband-EQ mit Kills,
Filter, Fader, Crossfader mit Kurve, Master, Limiter mit einstellbarer Schwelle, Pegel und Clip-Anzeige;
Kopfhörer-Cue mit Cue-Mix auf eigenem Ausgangspaar; Auswahl von Treiber, Gerät, Abtastrate und Puffer; Testton;
Erkennung getrennter Geräte und automatisches Wiederverbinden; Aussetzer- und Lastmessung.

Grenzen: Tracks liegen vollständig im Speicher, etwa 20 MB pro Minute.

## Phase 3 im Detail

Funktioniert: BPM-, Beatgrid- und Tonarterkennung mit Handkorrektur; Beat-Sync mit automatischem Tempo-Master; Pitch, Pitch Bend,
Key Lock; acht Hot Cues; manuelle und automatische Loops, Loop Roll, Beat Jump, Quantize, Slip; Scratchen mit der Maus;
Delay, Echo, Reverb, Flanger, Phaser, Filter, Beat Repeat, Gater in zwei Einheiten; Bibliothek mit Import, Tags, Cover, Suche,
Sortierung, Playlists, Favoriten, Historie, Kommentaren, Tags und Erkennung verschobener oder fehlender Dateien.

Grenzen:
- Ein Track hat genau ein festes Tempo. Live eingespielte Musik mit schwankendem Tempo bekommt das mittlere Tempo; das Grid passt am Anfang und läuft danach auseinander, SYNC hält dort nur das Tempo ungefähr.
- Halbes, doppeltes oder punktiert gezähltes Tempo kommt vor. Korrektur über GRID (/2, x2, TAP). Musik ohne durchgehenden Takt (Filmmusik, Balladen) bleibt ohne BPM.
- BPM-Erkennung ist mit 14 synthetischen Beats (85 bis 174 BPM) und zwei echten Tracks geprüft, nicht mit einer großen Sammlung. Die Tonart ist eine Schätzung.

## Phase 4 im Detail

Funktioniert: Erkennung von MIDI- und HID-Controllern, An- und Abstecken im Betrieb (Suche alle zwei Sekunden), mehrere Geräte gleichzeitig;
MIDI Learn per Klick auf das Bedienelement; Editor für Tasten (umschalten, halten, Wert setzen), Regler, 14-Bit-Regler und Endlosregler, Shift-Ebene,
Umkehrung, Soft Takeover, Empfindlichkeit, LED-Werte, Motorfader, Mehrfachbelegung; Jogwheel (Scratchen, Anschieben, Suchen im Stand);
Import und Export; automatisches Speichern und Laden je Gerät; eigene Geräteprofile als JSON.

| Gerät | Stand |
|---|---|
| Traktor Kontrol Z1 (HID) | Profil vorhanden. Am echten Gerät geprüft: Erkennung, Übernahme der Reglerstellungen, LED-Befehle werden angenommen. **Nicht von Hand bestätigt:** Tasten, Leuchten der richtigen LED, Pegelanzeige, Abstecken |
| Traktor Kontrol S4 MK3 (HID) | Profil vorhanden. Am echten Gerät geprüft: Erkennung, Auslesen, Übernahme der Reglerstellungen beim Verbinden. Mit simulierten Berichten getestet: Tasten, Deck-Umschaltung, Pad-Modi, Drehgeber, Jogwheel, LEDs. **Nicht von Hand bestätigt:** jede einzelne Taste, Richtung der Tempofader und Räder, Farben der LEDs, Pegelanzeige, Leuchtring. **Fehlt:** Motoren, Displays, Schalter der Crossfader-Kurve, Tasten Reverse, Stems, TT, Jog, Grid, Stern, Preview und die FX-Auswahl im Mixer |
| Andere MIDI-Controller | nur über MIDI Learn, bisher ausschließlich mit simulierten Signalen getestet |
| Andere HID-Controller, z. B. Traktor Kontrol S4 MK2 | werden angezeigt, sind ohne Profil aber nicht nutzbar |

Jogwheel, Motorfader und 14-Bit-Regler sind mit simulierten Signalen getestet, nicht an Hardware.
Mitgelieferte Profile für Pioneer DJ, AlphaTheta, Denon DJ, Numark, Hercules, Roland, Behringer und Reloop gibt es noch nicht.

## Phase 5 im Detail

Funktioniert: vier Decks mit allen Funktionen (Sync, Key Lock, Loops, Cues, Effekte); Crossfader-Seite je Kanal (links, rechts, keine);
Booth mit eigener Lautstärke und Limiter; Internal Mixing (Master, Kopfhörer, Booth) und External Mixing (Deck A bis D einzeln), jedes Signal auf
jedes Ausgangspaar; Umverteilen ohne Unterbrechung der Musik; Testton je Ausgang; Liste der Ein- und Ausgänge; benannte Audio-Setups.

External Mixing gibt das Deck nach Gain, EQ, Filter und Effekten aus. Fader, Crossfader, Limiter und Vorhören liegen beim Hardware-Mixer.

Rechenzeit mit vier Decks, Key Lock, Sync und Effekten: im Mittel 0,16 ms von 1,33 ms (64er Puffer, Ryzen 5 3600).

**Nicht an Hardware geprüft:** Ausgabe auf 6 oder 8 Kanälen (Pioneer DJM, Kontrol S4 MK2). Getestet ist die Kanalverteilung mit simulierten 8 Ausgängen.

## Phase 7 im Detail

Funktioniert: bis zu sechs Ausgänge, je einer pro Bildschirm, mit eigenem Vollbildfenster; Auflösung und Bildrate je Ausgang (außer Hauptbildschirm), beim Ausschalten wieder wie vorher;
bis zu 32 Flächen (Slices) je Ausgang mit Ausschnitt, Drehung, Spiegelung, Corner Pinning mit Perspektive, Keystone und Warp-Gitter bis 9 × 9 Punkte; bis zu 16 Masken je Ausgang,
verdeckend oder freistellend, mit weicher Kante; Edge Blending mit Gamma, Helligkeits- und Farbabgleich; Bild automatisch über mehrere Projektoren verteilen; Größe des Videobilds bis 5760 × 1080;
sechs Testbilder; Presets, auch per MIDI umschaltbar; Editor mit Maus, Pfeiltasten, Einrasten und Rückgängig.

| Geprüft | Ergebnis |
|---|---|
| Zwei Monitore (1920 × 1080 und 1080 × 1920), 4 Songvideos und 3 Clips in 1080p | 60 Bilder/s, kein verspätetes Bild |
| Programm mit 4 Decks und Key Lock, Fläche mit Warping und Maske, Editor offen | 60 Bilder/s, 0 Aussetzer im Ton |
| Bildrate eines Monitors 60 → 50 Hz und zurück | umgestellt, nach dem Beenden wieder 60 Hz |
| Summe zweier weicher Kanten (gerechnet, Gamma 2,2) | höchstens 2 % Abweichung |

Nicht geprüft: echte Projektoren (Edge Blending, Farbabgleich, Blenden-Gamma nach Augenmaß), andere Auflösung statt nur anderer Bildrate, mehr als zwei Ausgänge, Abziehen eines Monitors.

Grenzen:

- Alle Ausgänge zeigen dasselbe gemischte Bild oder Ausschnitte davon, keine getrennten Programme.
- Der schnellste Bildschirm gibt den Takt vor. Ohne gemeinsamen Takt (Genlock) können zwei Projektoren um ein Bild versetzt sein.
- Masken gelten für den ganzen Ausgang, nicht für einzelne Flächen.

## Phase 6 im Detail

Funktioniert: automatische und eigene Zuordnung von Videos zu Songs (mehrere je Song, Einsatzpunkt, Ausschnitt, Schleife); Video folgt Position, Pitch, Loops,
Cues und Beat Jumps; automatischer Wechsel alle 16 bis 128 Beats; Übersteuern je Deck; Ersatzbild oder Schwarz; Clip-Matrix 3 × 8 mit Vorschaubildern,
Clips im eigenen Tempo oder auf Beats gerechnet; je Ebene Deckkraft, 7 Mischmodi, Größe, Position, Drehung, Farbe, 11 Effekte, 4 Masken; 5 Übergänge;
Video-Crossfader mit Kopplung; Blackout, Stroboskop (beim Start immer aus), Master; Titel im Bild; Vorschau und Live-Bild; Ausgabe auf einem wählbaren Monitor;
Rechnen in 720p bis 4K; Hardware-Dekodierung mit CPU als Ersatz; Ausgleich der Audio-Latenz; Anzeige von GPU-Last und Bildrate. Videos laufen immer stumm.

Gemessen (Ryzen 5 3600, GTX 1060, Ausgabe 1920 × 1080 bei 60 Hz):

| Fall | Ergebnis |
|---|---|
| Programm mit 4 Decks, Key Lock, 4 Songvideos in 1080p, Titel im Bild | 60 Bilder/s, 0 Aussetzer im Ton |
| Messwerkzeug: 4 Songvideos und 3 Clips in 1080p, Clips im Betrieb gestartet | 60 Bilder/s, kein verspätetes Bild |
| dasselbe mit 3 Clips in 4K | 47 bis 60 Bilder/s, beim Start eines Clips 1 bis 4 verspätete Bilder |
| erste Sekunden nach dem Einschalten | in der zweiten Sekunde 43, danach 60 Bilder/s |
| Bildgenauigkeit des Dekoders | jedes geprüfte Bild richtig, auch rückwärts, in Schleifen und bei 125 % Tempo |

Grenzen:
- Das Video zu einem Song erscheint nur bei laufender Ausgabe oder sichtbarer Video-Sektion; sonst ruht die Engine.
- Nach einem Sprung im Song steht das Bild, bis die neue Stelle dekodiert ist: mit den Testvideos 15 bis 110 ms, bei Dateien mit seltenen Schlüsselbildern länger.
- Welche Formate gehen, steht unter Phase 8. Manche hängen von den Codecs ab, die in Windows vorhanden sind.
- Nicht getestet: Abziehen des Ausgabemonitors, die Synchronität am Beamer mit Kamera oder Messgerät, Betrieb über Stunden.

## Erweiterung: Musikordner

Funktioniert: Ordner angeben, Djing liest sie ein und gleicht sie bei jedem Start im Hintergrund ab: neue, geänderte, verschobene, gelöschte und
wieder aufgetauchte Dateien. Cues, Grids, Notizen und Favoriten bleiben erhalten. Aus der Bibliothek entfernte Tracks kommen nicht von selbst zurück.
Verknüpfte Ordner und Dateien, die nur in der Cloud liegen, werden übersprungen.

Gemessen (SSD): 30 000 Dateien in 1 500 Ordnern in 0,19 s abgeglichen; erstes Einlesen derselben Testdateien etwa 6 ms je Datei. Festplatten nach dem Kaltstart sind nicht gemessen.

Grenzen: Änderungen während des Betriebs erkennt erst *Jetzt prüfen* oder der nächste Start. Ändert sich eine Datei, behält Djing das vorhandene Grid;
wurde der Ton selbst ersetzt, hilft *Neu analysieren*.

## Erweiterung: Titelanzeige auf dem zweiten Bildschirm

Funktioniert: Vollbild auf wählbarem Monitor (quer und hochkant), Bild oder stummes Video in Dauerschleife, Interpret/Titel/Cover mit
Überblendung, Position, Größe, Farbe, Abdunkelung; automatische Auswahl des hörbaren Decks nach Fader und Crossfader;
Handauswahl je Deck (TITEL). Alle vier Decks werden berücksichtigt. Bei External Mixing sind die Fader des Hardware-Mixers unbekannt: Der Titel wechselt dann, wenn der laufende Track endet, oder per TITEL.
Live geprüft mit H.264-Video auf einem 1920 × 1080-Monitor (0 Aussetzer im Ton); Hochformat nur als gerendertes Bild.

Grenzen: Videoformate hängen von den Codecs in Windows ab, MP4 mit H.264 ist die sichere Wahl. Abziehen des Monitors im Betrieb ist nicht getestet.
Liegt die Videoausgabe auf demselben Bildschirm, erscheint der Titel stattdessen im Videobild.

## Tests

- `DjingTests`: Registry, Einstellungen, Layout, Wiedergabe, Cue-Logik, Mixer-Frequenzgang, Limiter, alle Dateiformate,
  Laden während der Wiedergabe (ohne Speicheranforderung im Audio-Thread), Analyse, Sync, Loops, Cues, Effekte,
  Controller (MIDI, HID-Berichte, Anlernen, Soft Takeover, LEDs, Jogwheel, Speichern),
  Bibliothek (Import, Neustart, verschobene Dateien, beschädigte Datenbank, 30 000 Tracks, Musikordner, Originaldateien unverändert), Audio-Setups
- Licht: Berechnung der DMX-Werte, GDTF und grandMA2, Pakete, Patch, Gruppen, Presets, Cues, Überblendungen, Effekte, Takt, Licht zum Song, Layouts, Macros, Bedienung über die Registry, Senden an den eigenen PC
- Video: Dekoder auf GPU und CPU mit nummerierten Bildern, Compositor pixelgenau, Zeitrechnung, Engine mit laufendem Audio, Zuordnung und Speichern
- `DjingTests --write-video <Datei> <Breite> <Höhe> <Bilder/s> <Sekunden>` erzeugt ein Testvideo, `DjingTests --video-load <Songvideo> <Clip> <Monitor[,Monitor] oder -> <Sekunden>` misst die Bildrate unter Last
- `DjingTests --ohne-bild`: alles außer den Bildtests, für GitHub
- `DjingTests --list-devices` und `DjingTests --device-test <Treiber> <Gerät> [--loopback] [--silent]`: Test am echten Gerät
- `DjingTests --video-formats <Ordner>`: prüft Bildgenauigkeit und Sprungzeiten umgewandelter Testvideos; `DjingTests --leaks <Ordner>`: Handles je Vorgang
- `DjingTests --fixtures <Ordner>`: liest alle GDTF- und MA-Dateien eines Ordners, meldet abgelehnte und prüft den Blackout
- `DjingTests --tags <Ordner>`: schreibt Tags in Kopien aller Songs eines Ordners (Unterordner `geschrieben`) und prüft sie
- `DjingTests --library <Ordner>`: misst Einlesen und Abgleich eines echten Ordners mit temporärer Datenbank
- `DjingTests --controllers [--leds] <Sekunden>`: zeigt angeschlossene Controller und jede Bewegung; `--leds` schaltet die LEDs nacheinander ein
- `DjingTests --controllers --raw <Hersteller> <Produkt> <Sekunden>`: zeigt die Rohdaten eines HID-Geräts, z. B. `17cc 1720`, ohne etwas zu senden
- `DjingTests --sound <Textdatei>`: misst an echten Songs (ein Pfad je Zeile, nur lesend), welche Schläge das Licht nach Sound erkennt
- `Djing.exe --selftest <Ordner>`: 128 Ansichten von 1024×640 bis 3840×2160; prüft Überlappung, Lage und
  abgeschnittene Tastentexte und speichert Screenshots; bedient außerdem Wellenform, Hot Cues, Suche, Doppelklick und Ziehen aus der Bibliothek

## Gerätetests (24.12.2026)

| Weg | Ergebnis |
|---|---|
| WASAPI Shared und Low Latency, virtuelles Kabel, Loopback | Signal unverfälscht, 0 Unterbrechungen, Tempo exakt |
| WASAPI Exclusive, USB Audio CODEC (stumm) | Tempo exakt, 0 Aussetzer |
| WASAPI Exclusive, VB-Audio Cable B | Treiber taktet mit ca. 64 % Tempo; Djing warnt davor |
| ASIO, Traktor Kontrol S4 MK2 ohne Gerät | saubere Fehlermeldung |
| ASIO, Traktor Kontrol Z1 (stumm, 4 Ausgänge, 48 kHz, 256 Samples) | Tempo exakt, 11,7 ms, 0 Aussetzer |
| Traktor Kontrol Z1 als Controller in der laufenden App | verbunden, Stellungen übernommen, 0 Aussetzer im Ton |
| WASAPI: HD Audio, Monitor MF27C1, CABLE Input, Line 1 (stumm) | Tempo exakt, 0 Aussetzer |
| ASIO, Voicemeeter Virtual ASIO | öffnet mit 8 Ausgängen, taktet aber mit 56 % Tempo, nicht brauchbar |
| ASIO, Generic Low Latency; Traktor Audio 10 ohne Gerät | lassen sich nicht öffnen, saubere Fehlermeldung |
| **Hörprobe Kopfhörer-Cue an Ausgängen 3/4, Abziehen im Betrieb** | **noch nicht an Hardware getestet** |
