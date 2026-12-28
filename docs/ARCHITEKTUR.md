# Architektur

## Technologieentscheidungen

| Thema | Wahl | Grund |
|---|---|---|
| Sprache | C++20, MSVC 14.42 | Vorhanden; kein Garbage Collector, daher planbarer Audio-Thread. C# (.NET 8) wäre ebenfalls verfügbar gewesen. |
| Framework | JUCE 9.0.7, fester Commit | ASIO, WASAPI, MIDI, Audio-Decoder und UI aus einer Quelle; ASIO-Header liegen bei |
| Build | CMake + Ninja aus den vorhandenen Build Tools | keine Installation nötig |
| Einstellungen | JSON, atomar ersetzt, mit `.bak` | lesbar, übersteht Abstürze |
| Bibliothek | SQLite aus Windows (`winsqlite3`), WAL | lokale Datenbank ohne Server und ohne weitere Abhängigkeit |
| Tags und Cover | Windows-Eigenschaftensystem; MP3, WAV, AIFF und OGG schreibt `TagWriter` | siehe *Tags schreiben* |
| Key Lock | Signalsmith Stretch 1.4.0 (MIT) | gute Qualität, kostenlos, nur Header |
| Video | Media Foundation + Direct3D 11 | Hardware-Dekodierung ohne Zusatzbibliothek; eigene Shader (HLSL), von Windows übersetzt |
| HID (geplant) | Windows-HID-API | dokumentiert, im SDK enthalten |

## Zentrales Prinzip: ControlRegistry

Jedes Bedienelement hat eine stabile ID (`deck.1.play`, `mixer.crossfader`). Oberfläche, MIDI/HID und Engines
sprechen nur über die Registry miteinander. MIDI Learn muss später nur eine ID einem Signal zuordnen.

- `get()`/`set()` sind lock-frei und aus dem Audio-Thread erlaubt.
- Listener laufen nur auf dem UI-Thread (`dispatchChanges()`, einmal pro Bildaufbau).
- `markImplemented()` ruft nur das Modul auf, das die Funktion ausführt. Alles andere bleibt in der UI deaktiviert.
- Taster haben zusätzlich einen Zähler (`pressCount()`). So geht kein Druck verloren, der kürzer als ein Audioblock ist.

## Audio-Engine

- **Tracks** werden vollständig dekodiert und in festen Blöcken gehalten. Der Lade-Thread hängt an, der Audio-Thread liest
  sperrfrei bis `framesReady()`. Deshalb ist ein Track nach der ersten dekodierten Sekunde spielbar.
- **Besitzübergabe:** Neue Tracks gehen per atomarem Zeiger an den Audio-Thread, alte kommen genauso zurück und werden im
  UI-Thread freigegeben.
- **Dekoder:** MP3/AAC/M4A/WMA über Media Foundation, da JUCE kein AAC liest und MP3-Längen teils schätzt. Rest über JUCE.
- **Signalweg:** Deck → Gain → EQ (Linkwitz-Riley, 250/2500 Hz) → Filter → Fader → Crossfader → Master → Limiter.
  Vorgehört wird vor dem Fader. Das Cue-Signal wird wie der Limiter verzögert, damit beide synchron bleiben.
- **Geräte:** Djing wechselt nie selbst das Gerät. Ausfälle erkennt es daran, dass keine Callbacks mehr kommen.
  Danach stehen die Decks auf Stopp, damit beim Wiederverbinden nichts unerwartet losspielt.

## Beat-Sync und Bibliothek

- **Ablauf je Block:** Alle Decks werten ihre Bedienung aus, dann wird der Tempo-Master bestimmt, dann gleichen sich synchronisierte
  Decks ab, dann wird gerechnet. So beziehen sich alle auf denselben Zeitpunkt.
- **Veränderliche Track-Daten** (Grid, Cues, Tonart) sind einzelne Atomics mit Revisionszähler. Der Loader speichert bei jeder neuen
  Revision im UI-Thread; der Audio-Thread berührt die Datenbank nie.
- **Verschobene Dateien** erkennt ein Fingerabdruck aus Dateigröße und 64 KB aus der Mitte. Cues und Grid bleiben erhalten.
- **Analyse** läuft mit niedriger Priorität, eine Datei nach der anderen. Handkorrekturen überschreibt sie nie.
- **Tempo:** Autokorrelation für das grobe, Spektrum der Anschläge über den ganzen Song für das genaue Tempo. Bleibt der Song dabei nicht im Takt (von Hand gespielt), zählt das mittlere Tempo, wenn mindestens drei Viertel der 20-Sekunden-Abschnitte unabhängig dasselbe ergeben. Punktierte Zählweise wird daran erkannt, dass sich die Musik erst nach 16/3 statt nach 4 Schlägen wiederholt.
- **Beschädigte Datenbank:** Die Datei wird umbenannt aufgehoben, danach gilt die letzte Tagessicherung.

## Titelanzeige

Ein eigener Thread besitzt Fenster, Direct3D-Gerät und Video (Media Foundation Media Engine, Hardware-Dekodierung, stumm erzwungen).
Die Oberfläche übergibt nur Kopien von Text und Aussehen. Audio- und UI-Thread warten nie auf das Bild. Fehlt der gewählte Monitor,
wartet die Anzeige, statt den Arbeitsbildschirm zu verdecken.

## Video-Engine

`VideoManager` (Message-Thread) sammelt Clips, Zuordnungen und Einstellungen und übergibt der `VideoEngine` jeweils eine unveränderliche `VideoScene`.
Die Engine rechnet auf einem eigenen Thread mit eigenem Direct3D-Gerät und liest Decks und Controls nur mit. Der Audio-Thread kennt sie nicht und wartet nie auf sie.
Ist weder die Ausgabe an noch die Video-Sektion sichtbar, gibt sie das Grafikgerät ganz frei.

- **Zeit statt Wiedergabe:** `ClipPlayer` spielt nicht ab, sondern liefert das Bild zu einer verlangten Zeit. Die Zeit kommt aus der Deckposition, abzüglich Audio-Latenz.
  Pitch, Scratchen, Loops und Sprünge brauchen dadurch keinen eigenen Code. Die Media Engine von Windows kann das nicht bildgenau, deshalb der Source Reader.
- **Ein Dekoder-Thread je Video** (unter normaler Priorität) hält acht Bilder voraus auf der Grafikkarte. Fehlt eines, bleibt das letzte stehen; der Render-Thread wartet nie.
- **Loops:** Bei aktivem Loop wartet ein zweiter Dekoder am Loop-Anfang, der Rücksprung ist nur ein Tausch. Vor einem automatischen Videowechsel öffnet das nächste Video vier Beats früher.
- **Compositor:** Je Ebene ein Durchlauf eines Shaders, der Übergang, Lage, Effekt, Farbe, Maske und Mischmodus zusammen rechnet.
- **Beat-Uhr** für Clips und Effekte: läuft gleichmäßig und rastet auf das Master-Deck ein.
- **Zuordnung** (`track_videos`): kein Eintrag = automatische Suche, leerer Pfad = bewusst kein Video. Automatische Funde werden nicht gespeichert, damit neue Dateien sofort gelten.
- **V in der Bibliothek:** `VideoManager::findMatches` sucht im Hintergrund zu allen Tracks passende Videonamen (jeder Ordner wird einmal gelesen) und meldet sie an `MusicLibrary::setFoundVideos`. Nur im Speicher, erneut bei geänderter Trackzahl oder neuem Videoordner. Feste Zuordnungen stehen in `track_videos`.
- **Abgleich der Tonspuren** (`AudioAlign`): Fingerabdrücke nach Haitsma und Kalker (32 Bit je 10 ms, 300 bis 2000 Hz). Zuerst das grobe Tempo zwischen 0,92 und 1,08 an zwölf Stellen, dann die beste Stelle je 8-Sekunden-Fenster;
  aus der Steigung folgt das genaue Tempo, ein Viterbi-Weg mit Strafe je Sprung liefert die Schnitte. Ergebnis je Song und Video in `video_fits`, Handeinstellungen in `track_videos`; diese gehen vor. Eigener Thread mit niedriger Priorität.
- **Schnitte:** Drei Sekunden vor einem Schnitt öffnet ein zweiter Dekoder an der neuen Stelle, der Wechsel ist ein Tausch wie bei Loops.

## Projektionsmapping

Ein `Mapping` ist ein reiner Datensatz (Ausgänge, Flächen, Masken), der mit der `VideoScene` übergeben und als JSON gespeichert wird. Presets sind Kopien davon.

- **Koordinaten** sind Anteile von Bild und Ausgang; ein Mapping übersteht daher eine andere Auflösung.
- **Fläche:** Gitterverformung (Catmull-Rom oder gerade) innerhalb der Fläche, danach Homographie auf die vier Ecken. Beides rechnet die CPU nur bei Änderungen in ein Netz aus 32 × 32 Feldern; die Grafikkarte interpoliert perspektivisch richtig (w-Koordinate).
- **Masken** werden bei Änderungen in halber Auflösung in eine Textur gezeichnet und weichgezeichnet.
- **Weiche Kanten** sind im Licht gerechnet: Zwei gespiegelte Rampen ergeben nach dem Gamma des Projektors zusammen 1.
- **Mehrere Ausgänge** teilen sich Thread und Grafikgerät. Nur der schnellste Bildschirm wartet auf den Bildwechsel, die anderen erhalten das neueste Bild ohne Warten.
- **Bildmodus:** Djing stellt Bildschirme nur vorübergehend um (`CDS_FULLSCREEN`); auch nach einem Absturz gilt wieder die Windows-Einstellung. Der Hauptbildschirm ist ausgenommen.
- **Editor:** Der Hintergrund ist das vom selben Renderer gerechnete Bild des Ausgangs, nur kleiner.

## Licht

`LightManager` (Message-Thread) besitzt Patch, Lampenbibliothek und Auswahl und übergibt `DmxOutput` nach jeder Änderung eine unveränderliche `LightScene`.
`DmxOutput` rechnet und sendet auf eigenem Thread mit 40 Bildern/s. Der Audio-Thread kennt ihn nicht.

- **Wege ins Netz:** Art-Net 4 und sACN (E1.31) selbst geschrieben, je ein Paketformat, daher keine Zusatzbibliothek. Winsock direkt, weil JUCE den Netzwerkanschluss für Multicast nicht wählen lässt.
- **Sendetakt:** Alle belegten Universen durchgehend mit 40 Bildern/s, auch ohne Änderung (bis 1.4.1 nur alle 800 ms, was die Standards erlauben).
- **Sicherheit:** Master, Blackout, Ausgabe und Strobosperre liest der Sende-Thread direkt aus der Registry. Ausgabe und Stroboskop sind beim Start aus. Beim Ausschalten und Beenden dunkelt er ab, ohne Moving Heads zu bewegen; sACN meldet sich ab.
- **Lampe:** Ein Modus ist eine Liste von Kanälen mit Funktionsbereichen (GDTF-Attribute). Gespeichert ist je Kanal der DMX-Rohwert, erst `render()` rechnet Master, Blackout und Umkehrung ein. Lampen ohne Dimmerkanal dimmt Djing über die Farben.
- **Strobosperre:** Werte in einem Bereich mit "Strobe" im Attribut werden durch den offenen Shutter ersetzt. Blitzprogramme in Bereichen ohne diese Kennzeichnung (z. B. "Auto") erkennt Djing nicht.
- **GDTF:** Die Original-Datei liegt im Datenordner unter `lampen/` und wird bei jedem Start gelesen, spätere Verbesserungen am Import gelten daher sofort. Gelesen werden Modi, Kanäle, Pixel (Geometrie-Verweise); nicht 3D-Modelle, Gobo-Bilder, Abhängigkeiten zwischen Kanälen und Modi mit mehreren Startadressen.
- **grandMA2:** `.xml` und `.xmlp` (dasselbe XML, gzip mit kurzem Kopf). MA-Attribute werden in GDTF-Namen übersetzt; Farben mit umgekehrtem Bereich sind CMY. Hängt eine Funktion vom Wert eines anderen Kanals ab, gilt die Fassung zu dessen Standardwert. Die Bibliothek von MA wird nur gelesen und nur einzeln in den Datenordner kopiert; sie gehört nicht ins Repository oder Paket.
- **Teile ohne Dimmerkanal** (z. B. Pixel neben einem gedimmten Weiß) dimmt Djing über ihre Farben (`softDimmed`). Bei Blackout gehen alle Farben und Dimmer auf dunkel.
- **Bedienung:** Die Menge der Controls ist fest, die der Lampen nicht. Deshalb wirken `light.sel.*` auf die ausgewählten Lampen; nach einem Wechsel der Auswahl zeigen die Regler die erste Lampe, ohne etwas zu verändern.
- **Herkunft der Werte:** Jeder Kanal hat einen Ruhewert, darüber liegen die laufenden Abspieler, ganz oben die Handwerte. `Touch` merkt sich je Kanal, woher der Wert kommt. Wer eine Farbe oder Pan/Tilt anfasst, übernimmt alle Farb- bzw. Positionskanäle, damit ein Cue nicht nur den Rotanteil enthält.
- **Abspieler mischen:** Bei der Helligkeit gewinnt der höchste Wert, sonst der zuletzt gestartete Abspieler. Der Fader dimmt nur. Beim Ausschalten halten Farbe und Position, bis es dunkel ist.
- **Überblenden:** `LightManager` löst einen Cue in eine unveränderliche `Layer` auf (Kanal, Start, Ziel). Der Sende-Thread rechnet daraus jedes Bild und liest Fader und Flash direkt aus der Registry, Überblendungen laufen also auch bei blockierter Oberfläche. Automatisches Weiterschalten macht der Message-Thread. Räder, Shutter und Programme springen, weil Zwischenwerte fremde Farben oder Blitze zeigen.
- **Cues** bauen aufeinander auf: Ein Wert gilt, bis ein späterer Cue ihn ändert. Gespeichert wird je Lampe unter `Channel::key` mit Werten von 0 bis 1, dadurch überstehen Cues einen Wechsel des Lampenmodus.
- **Presets:** Ein Cue speichert Wert und Preset-Nummer. Beim Überschreiben eines Presets werden alle abgeleiteten Werte nachgezogen; der Sende-Thread kennt keine Presets.
- **Effekt** (`Phaser.h`; im Code und in Dateien heißen Effekte weiter `phaser` und Abspieler `executor`, damit gespeicherte Shows und Belegungen gelten; für Benutzer immer „Effekt“ und „Abspieler“): Schritte mit Bedienwerten statt DMX-Werten, daher passt ein Effekt auf jede Lampe. Handwerte, Presets und Cues speichern nur Grundwert, Platz und Stellung der Lampe (`Fx`). `makeWave` rechnet das je Kanal in eine unveränderliche `Wave` um, der Sende-Thread wertet sie je Bild aus. Er braucht dafür weder Oberfläche noch Sperren außer der kurzen in `Tempo`.
- **Blitzgrenze:** `Wave::at` halbiert ohne Strobe-Freigabe das Tempo, bis höchstens drei Blitze je Sekunde bleiben. Halbieren hält das Licht auf dem Beat.
- **Takt:** `LightSync` liest alle 25 ms Position und Tempo des tonangebenden Decks, zieht die Audio-Latenz ab und stellt `Tempo` nach. Dazwischen rechnet der Sende-Thread selbst weiter. Der Audio-Thread ist unbeteiligt, er veröffentlicht nur wie bisher seine Position.
- **Verlaufskurve** (`ui/CurveEditor.h`): bearbeitet dieselben Schritte wie die Regler (Breite, Übergang, Werte) und zeichnet mit derselben Rechnung wie die Ausgabe. Bewusst als allgemeiner Keyframe-Editor mit eigener Zeitleiste gestaltet, nicht nach dem Vorbild eines Lichtpults. Eine kurze Websuche (25.12.2026) ergab keinen Patenthinweis, das ist keine rechtliche Prüfung.
- **Sound** (`audio/SoundLevels.h`): Der Audio-Thread misst am fertigen Mix (ohne die Decks einzeln zu kennen) alle 10 ms die Lautstärke von vier Bereichen mit vier einfachen Filtern und veröffentlicht die Ergebnisse als Atomics, ohne Sperren und Speicher. Bei Bass, Mitten und Höhen zählt der Anstieg innerhalb von 60 ms, gemessen an den kräftigsten Anstiegen der letzten Sekunden (2,5 s Halbwertszeit); ein durchgehender Basston verdeckt die Kick damit nicht. Der frühere Vergleich der reinen Lautstärke mit dem lautesten Wert ließ das Licht bei echten Songs stehen. Ohne Schläge folgen Bass und Mitten nach einer Sekunde gedämpft dem Gesamtpegel, der zwischen leisester und lautester Stelle der letzten Sekunden in dB gerechnet wird. Je Pegel gibt es eine freie und eine ruhige Fassung; die ruhige beginnt höchstens alle 0,34 s einen Anstieg und gilt ohne Strobe-Freigabe. `Tempo::at` legt sie dem Takt bei, `Wave::at` benutzt bei `Drive` ungleich `beat` den Pegel statt der Taktposition. Steht das Audiogerät, sind alle Pegel null. Bei externem Mixer zählt die Summe der Decks, weil Djing die Fader dort nicht kennt.
- **Licht zum Song:** Einsätze liegen in der Tabelle `track_lights` (Datenbank-Version 4) und verweisen auf die feste `Cue::id`, nicht auf die Nummer; Umsortieren schadet also nicht. `SongFollower` leitet den Zustand allein aus der Songposition ab, Sprünge brauchen keinen Sonderfall.
- **Layouts** (`Layout.h`): Reine Daten auf einer gedachten Fläche von 1600 × 900. Tasten speichern nur eine Control-ID, deshalb passt jede vorhandene und künftige Funktion ohne Sonderfall darauf. Die Seite zeichnet Lampen selbst statt als eigene Komponenten und erneuert nur Lampen, deren Farbe sich geändert hat; verdeckt rechnet sie nichts.
- **Macros** sind Listen aus Control-ID, Wert und Pause. `advanceMacros` läuft im Timer des `LightManager` und verteilt nach jedem Schritt die Änderungen der Registry, sonst gälte deren feste Reihenfolge statt der des Macros. Während eines Schritts ist SPEICHERN wirkungslos, damit ein Macro nie etwas überschreibt. Strobe-Freigaben sind ausgeschlossen, Pausen unter 0,2 s auch.

## Threads (Ziel)

| Thread | Darf | Darf nicht |
|---|---|---|
| Audio (Treiber-Callback) | vorbereitete Puffer mischen, Atomics lesen | Speicher anfordern, sperren, Dateien lesen, Video |
| Laden/Analyse | dekodieren, BPM, Wellenformen, Datenbank | Audio-Thread blockieren |
| Video/Render | Audio-Position lesen und folgen, Fenster der Ausgabe | Audio bremsen |
| Licht | Szene rechnen, Netzwerkpakete senden | Audio oder Oberfläche warten lassen |
| UI | Registry bedienen | lange Arbeit |

Controller-Eingaben laufen direkt vom Geräte-Thread in die atomaren Werte der ControlRegistry und warten nicht auf die Oberfläche.
LEDs und Motorfader führt der UI-Thread mit 30 Hz nach und sendet nur Änderungen.

HID statt MIDI beim Kontrol Z1: So sind 12-Bit-Regler und LEDs ohne Umschalten des Geräts oder Traktor nutzbar. Das Gerät wird geteilt geöffnet.
Beim Verbinden gelten die physischen Reglerstellungen sofort, danach verhindert Soft Takeover Sprünge.

Ein Profil kann mehrere Ein- und Ausgabeberichte, Drehgeber, Räder und Schalter beschreiben. Drehgeber und Räder sind umlaufende Zähler, der erste Stand ist nur der Ausgangspunkt.
Zuordnungen kennen zwei Zusätze: `follow` leitet Deck 1/2 auf 3/4 um, solange `controller.deck.left` bzw. `.right` an ist (Loslassen gilt dem ursprünglichen Deck);
`when`/`is` beschränkt sie auf einen Pad-Modus (`controller.pads.left` bzw. `.right`). Beides wird mit der Belegung gespeichert.
Das Profil des Kontrol S4 MK3 steht als Code in `KontrolS4Mk3.cpp`, weil beide Seiten gleich belegt, aber verschieden verdrahtet sind.

Abgleich der Musikordner: Windows liefert Größe und Datum bereits mit der Verzeichnisliste (`FindFirstFileEx`, große Blöcke). Djing vergleicht sie mit
der Datenbank und öffnet nur Dateien, die neu sind oder abweichen. Ordner werden parallel gelesen, Tags mit vier Threads, die Analyse mit bis zu vier
Hintergrund-Threads. Verschobene Dateien erkennt ein Fingerabdruck aus Größe und 64 KB Inhalt. Das USN-Journal wäre noch schneller, braucht aber Administratorrechte.

## Historie

`TrackLoader` fragt fünfmal je Sekunde `audienceLevel` ab (Fader mal Crossfader, dieselbe Rechnung wie die Titelanzeige). `PlayedDetector` summiert die hörbare Zeit; nach einer Minute Stille beginnt er neu, damit ein kurzes Versehen den Beginn nicht verfälscht.
Tabelle `sessions` (Datenbank-Version 6): ein Abend, angelegt mit dem ersten gespielten Song. `tracks.last_played` steht getrennt, damit *Zuletzt* das Löschen alter Abende übersteht.

## Tags schreiben

`Metadata::write` ändert eine Kopie neben dem Original, liest sie zurück, vergleicht den dekodierten Ton und tauscht dann mit `ReplaceFile`. Danach übernimmt die Datenbank Größe, Datum und Fingerabdruck, damit der Ordnerabgleich die Datei nicht für fremd geändert hält.
M4A, FLAC und WMA schreibt das Eigenschaftensystem von Windows. MP3 nicht: Dort kürzte es im Test Kommentare und eigene Felder anderer Programme. `TagWriter` schreibt deshalb MP3, WAV, AIFF und OGG Vorbis selbst, kopiert unbekannte Felder unverändert und lehnt unklare Dateien ab.

## Playlists mitnehmen

`PlaylistFile` ist eine M3U8. Cues, Grid, Fingerabdruck, Datei- und Ordnername stehen als JSON in Zeilen mit `#DJING`, die andere Player als Kommentar überlesen sollten. Pfade sind relativ; der Import kopiert nichts von außerhalb des Ordners der Liste. `PlaylistTransfer.cpp` ordnet zu: Fingerabdruck, Interpret + Titel + Länge (2 s), Dateiname + Länge, Ordner darüber, sonst Auswahl im Dialog. Kopien entstehen unter einem Hilfsnamen und überschreiben nie eine fremde Datei. Alles läuft im Hintergrund auf dem Thread der Bibliothek.

## Stabilität

- **SessionGuard** schreibt alle zwei Sekunden `sitzung.json` (Decks, Positionen) und löscht sie beim sauberen Beenden. Liegt sie beim Start noch da, werden die Tracks pausiert geladen. Bei einem Absturz entsteht ein Minidump, die letzten fünf bleiben.
- **StressTest** bedient das echte Programm über dieselbe ControlRegistry wie Oberfläche und Controller und vergleicht den Verbrauch des ersten mit dem des letzten Drittels.
- **Unlesbare Dateien:** Media Foundation verliert je Fehlversuch zwei Handles. `MediaFoundationScope` merkt sich solche Dateien bis zu einer Änderung.
- **Zeitstempel:** Windows ignoriert den Startversatz in MP4 (Edit List). `ClipPlayer` rechnet ab dem ersten Bild. Bei MKV/WebM meldet Windows die halbe Bildrate, deshalb ist die Bildratenwandlung abgeschaltet (`MF_XVP_DISABLE_FRC`).
- **Shader** übersetzt der Render-Thread beim Start (`VideoCompositor::warmUp`), nicht beim ersten Bild.
- `--crash-test` löst zur Prüfung einen Absturz aus, nur zusammen mit `--data-dir`.

## Module

| Ordner / Modul | Aufgabe | Stand |
|---|---|---|
| `src/core` | ControlRegistry, Control-Katalog | vorhanden |
| `src/settings` SettingsManager | Persistenz | vorhanden |
| `src/diagnostics` PerformanceMonitor, GpuMonitor | CPU, Speicher, Grafikkarte | vorhanden |
| `src/ui` UserInterface | Fenster, Panels, Layout, Theme | vorhanden |
| `src/app` | Start, Dienste, Selbsttest | vorhanden |
| `src/audio` AudioDevices | AudioDeviceManager: Geräte, Format, Ausgangspaare | vorhanden |
| `src/audio` AudioEngine, DeckEngine, MixerEngine | Echtzeit-Wiedergabe und Mischung | vier Decks |
| `src/audio` TrackLoader, AudioDecoder, WaveformEngine | Dekodierung und Analyse im Hintergrund | vorhanden |
| `src/audio` TrackAnalyzer, KeyLock, EffectsEngine | Tempo, Grid, Tonart; Tonhöhe halten; acht Effekte | vorhanden |
| `src/library` DatabaseManager, MetadataReader, FolderScanner, MusicLibrary | Datenbank, Tags, Ordnerabgleich, Bibliothek | vorhanden |
| `src/controllers` ControllerManager, HidDevice | Gerätesuche, Verbindung, LEDs, Anlernen, Mapping-Dateien | vorhanden |
| `src/controllers` Mapping, ControllerProfile | Signale in Bedienwerte übersetzen; Geräteprofile (JSON) | vorhanden |
| `src/video` OutputRenderer, OutputWindow, NowPlaying | Titelanzeige auf zweitem Bildschirm | vorhanden |
| `src/video` ClipPlayer, VideoCompositor, VideoSync, VideoEngine, VideoManager | Dekoder, Bildmischung, Zeitrechnung, Render-Thread, Verwaltung | vorhanden |
| `src/video` ProjectionMapping, MappingRenderer | Flächen, Masken und Ausgänge als Daten; Zeichnen auf der Grafikkarte | vorhanden |
| `src/ui` MappingEditor | Bearbeiten mit der Maus | vorhanden |
| `src/light` Fixture, Gdtf, MaFixture, Playback, Phaser, DmxOutput, LightManager (dazu LightShow.cpp, LightLayouts.cpp), Layout, LightSync | Lampenmodell, Import von GDTF und grandMA2, Presets, Cues und Überblendung, Effekte, Takt und Licht zum Song, Art-Net/sACN, Patch und Auswahl | vorhanden |
| `src/ui` LightWindow, LightShowPage, PhaserPage, LayoutPage, MacroPage, ControlMenu, SongLightEditor, LightUi | Lichtfenster, Licht zum Song | vorhanden |

Künftige Module werden erst mit ihrer Implementierung angelegt; es gibt keine leeren Platzhalterklassen.
