#include "ControlCatalog.h"
#include "Text.h"

namespace dj
{
void registerAllControls (ControlRegistry& r)
{
    using K = ControlKind;
    const auto add = [&r] (juce::String id, juce::String name, K kind, int phase, double min = 0.0, double max = 1.0, double def = 0.0)
    {
        r.add ({ std::move (id), std::move (name), kind, min, max, def, phase });
    };

    for (int d = 0; d < numDecks; ++d)
    {
        const auto prefix = "Deck " + deckLetter (d) + ": ";
        const auto deck = [&] (const char* id, const char* name, K kind, int phase, double min = 0.0, double max = 1.0, double def = 0.0)
        {
            add (deckId (d, id), prefix + T8 (name), kind, d < 2 ? phase : juce::jmax (5, phase), min, max, def);
        };

        deck ("play", "Play/Pause", K::toggle, 2);
        deck ("cue", "Cue", K::trigger, 2);
        deck ("sync", "Beat-Sync", K::toggle, 3);
        deck ("keylock", "Key Lock", K::toggle, 3);
        deck ("quantize", "Quantize", K::toggle, 3);
        deck ("slip", "Slip Mode", K::toggle, 3);
        deck ("pitch", "Pitch", K::continuous, 3, -1.0, 1.0);
        deck ("bend.down", "Pitch Bend -", K::trigger, 3);
        deck ("bend.up", "Pitch Bend +", K::trigger, 3);
        deck ("loop.in", "Loop In", K::trigger, 3);
        deck ("loop.out", "Loop Out", K::trigger, 3);
        deck ("loop.half", "Loop halbieren", K::trigger, 3);
        deck ("loop.active", "Loop aktiv", K::toggle, 3);
        deck ("loop.double", "Loop verdoppeln", K::trigger, 3);
        deck ("loop.roll", "Loop Roll", K::trigger, 3);
        deck ("jump.back", "Beat Jump zurück", K::trigger, 3);
        deck ("jump.forward", "Beat Jump vor", K::trigger, 3);
        deck ("bar.back", "Einen Takt zurück", K::trigger, 13);
        deck ("bar.forward", "Einen Takt vor", K::trigger, 13);
        deck ("jog", "Jogwheel", K::continuous, 4);
        deck ("jog.touch", "Jogwheel berührt", K::trigger, 4);
        deck ("load", "Ausgewählten Track laden", K::trigger, 4);
        deck ("title", "Als Titel anzeigen", K::toggle, 3);
        deck ("range", "Pitch-Bereich", K::stepped, 3, 0.0, 3.0, 1.0);
        deck ("loop.size", "Loop-Länge", K::stepped, 3, 0.0, 10.0, 7.0);

        for (int i = 1; i <= numHotCues; ++i)
            add (deckId (d, "hotcue." + juce::String (i)), prefix + "Hot Cue " + juce::String (i), K::trigger, d < 2 ? 3 : 5);
        for (int i = 1; i <= numHotCues; ++i)
            add (deckId (d, "hotcue.clear." + juce::String (i)), prefix + "Hot Cue " + juce::String (i) + T8 (" löschen"), K::trigger, 13);

        const auto chPrefix = "Kanal " + deckLetter (d) + ": ";
        const int phase = d < 2 ? 2 : 5;
        add (channelId (d, "gain"), chPrefix + "Gain", K::continuous, phase, -1.0, 1.0);
        add (channelId (d, "eq.high"), chPrefix + "High", K::continuous, phase, -1.0, 1.0);
        add (channelId (d, "eq.mid"), chPrefix + "Mid", K::continuous, phase, -1.0, 1.0);
        add (channelId (d, "eq.low"), chPrefix + "Low", K::continuous, phase, -1.0, 1.0);
        add (channelId (d, "kill.high"), chPrefix + "High Kill", K::toggle, phase);
        add (channelId (d, "kill.mid"), chPrefix + "Mid Kill", K::toggle, phase);
        add (channelId (d, "kill.low"), chPrefix + "Low Kill", K::toggle, phase);
        add (channelId (d, "filter"), chPrefix + "Filter", K::continuous, phase, -1.0, 1.0);
        add (channelId (d, "fader"), chPrefix + "Fader", K::continuous, phase, 0.0, 1.0, 1.0);
        add (channelId (d, "cue"), chPrefix + T8 ("Kopfhörer-Cue"), K::toggle, phase);
        add (channelId (d, "xfader"), chPrefix + "Crossfader-Seite", K::stepped, 5, 0.0, 2.0, d % 2 == 0 ? 0.0 : 2.0);
    }

    add ("mixer.crossfader", "Crossfader", K::continuous, 2, -1.0, 1.0);
    add ("mixer.crossfader.curve", "Crossfader-Kurve", K::continuous, 2, 0.0, 1.0, 0.5);
    add ("mixer.master", T8 ("Master-Lautstärke"), K::continuous, 2, 0.0, 1.0, 0.8);
    add ("mixer.booth", T8 ("Booth-Lautstärke"), K::continuous, 5, 0.0, 1.0, 0.8);
    add ("mixer.phones", T8 ("Kopfhörerlautstärke"), K::continuous, 2, 0.0, 1.0, 0.5);
    add ("mixer.cuemix", "Cue-Mix", K::continuous, 2, 0.0, 1.0, 0.0);
    add ("mixer.limiter", "Limiter", K::toggle, 2, 0.0, 1.0, 1.0);
    add ("mixer.limiter.ceiling", "Limiter-Schwelle (dB)", K::continuous, 2, -12.0, 0.0, -0.3);

    for (int u = 0; u < numFxUnits; ++u)
    {
        const auto prefix = "FX " + juce::String (u + 1) + ": ";
        add (fxId (u, "type"), prefix + "Effekt", K::stepped, 3, 0.0, 7.0);
        add (fxId (u, "on"), prefix + "Ein/Aus", K::toggle, 3);
        add (fxId (u, "mix"), prefix + "Dry/Wet", K::continuous, 3, 0.0, 1.0, 0.5);
        for (int p = 1; p <= numFxParams; ++p)
            add (fxId (u, "param." + juce::String (p)), prefix + "Parameter " + juce::String (p), K::continuous, 3, 0.0, 1.0, 0.5);
        for (int d = 0; d < numDecks; ++d)
            add (fxId (u, "deck." + juce::String (d + 1)), prefix + "auf Deck " + deckLetter (d), K::toggle, d < 2 ? 3 : 5, 0.0, 1.0, d == u ? 1.0 : 0.0);
    }

    add ("video.crossfader", "Video-Crossfader", K::continuous, 6, -1.0, 1.0);
    add ("video.crossfader.link", "Video-Crossfader mit Audio koppeln", K::toggle, 6);
    add ("video.blackout", "Blackout", K::toggle, 6);
    add ("video.strobe", "Stroboskop", K::toggle, 6);
    add ("video.strobe.rate", "Stroboskop-Tempo", K::stepped, 6, 0.0, 3.0, 1.0);
    add ("video.master", "Video-Master", K::continuous, 6, 0.0, 1.0, 1.0);
    add ("video.output", "Video-Ausgabe auf zweitem Bildschirm", K::toggle, 6);
    add ("video.titles", "Titel im Videobild", K::toggle, 6);
    add ("video.autofade", "Songvideo folgt dem laufenden Deck", K::toggle, 6, 0.0, 1.0, 1.0);
    add ("video.transition", T8 ("Video-Übergang"), K::stepped, 6, 0.0, 4.0);
    add ("video.transition.time", T8 ("Dauer des Video-Übergangs (s)"), K::continuous, 6, 0.0, 10.0, 2.0);
    add ("video.sync", "Songvideo folgt der Songposition", K::toggle, 6, 0.0, 1.0, 1.0);
    add ("video.autoswitch", "Automatischer Videowechsel", K::stepped, 6, 0.0, 4.0);
    add ("video.next", T8 ("Nächstes Video des Songs"), K::trigger, 6);
    add ("video.quantize", "Clips auf den Beat starten", K::toggle, 6);
    add ("video.testpattern", T8 ("Testbild auf allen Video-Ausgängen"), K::stepped, 7, 0.0, 6.0);
    add ("video.mapping.next", T8 ("Nächstes Mapping-Preset"), K::trigger, 7);
    add ("video.mapping.prev", "Voriges Mapping-Preset", K::trigger, 7);
    for (int l = 0; l <= numVideoLayers; ++l)
    {
        const auto prefix = l == 0 ? juce::String ("Songvideo: ") : "Video-Layer " + juce::String (l) + ": ";
        const auto layer = [&] (const char* id, const char* name, K kind, double min = 0.0, double max = 1.0, double def = 0.0) { add (videoId (l, id), prefix + T8 (name), kind, 6, min, max, def); };
        layer ("opacity", "Deckkraft", K::continuous, 0.0, 1.0, 1.0);
        layer ("blend", "Mischmodus", K::stepped, 0.0, 6.0);
        layer ("scale", "Größe", K::continuous, -1.0, 1.0);
        layer ("x", "Position waagerecht", K::continuous, -1.0, 1.0);
        layer ("y", "Position senkrecht", K::continuous, -1.0, 1.0);
        layer ("rotation", "Drehung", K::continuous, -180.0, 180.0);
        layer ("fill", "Bild füllen", K::toggle, 0.0, 1.0, 1.0);
        layer ("brightness", "Helligkeit", K::continuous, -1.0, 1.0);
        layer ("contrast", "Kontrast", K::continuous, -1.0, 1.0);
        layer ("saturation", "Sättigung", K::continuous, -1.0, 1.0);
        layer ("hue", "Farbton", K::continuous, -180.0, 180.0);
        layer ("fx", "Videoeffekt", K::stepped, 0.0, 11.0);
        layer ("fx.amount", "Effektstärke", K::continuous, 0.0, 1.0, 0.5);
        layer ("mask", "Maske", K::stepped, 0.0, 4.0);
        layer ("mask.size", "Maskengröße", K::continuous, 0.0, 1.0, 0.8);
        layer ("mask.soft", "Weiche Maskenkante", K::continuous, 0.0, 1.0, 0.1);
        layer ("mask.invert", "Maske umkehren", K::toggle);
        if (l == 0)
            continue;
        layer ("side", "Crossfader-Seite", K::stepped, 0.0, 2.0, 1.0);
        layer ("fade", "Überblendzeit (s)", K::continuous, 0.0, 5.0, 0.2);
        layer ("clear", "Clip stoppen", K::trigger);
        for (int c = 0; c < numClipColumns; ++c)
            add (clipId (l - 1, c), prefix + "Clip " + juce::String (c + 1), K::trigger, 6);
    }

    // Licht: Ausgabe und Stroboskop sind beim Start immer aus.
    add ("light.output", "Licht-Ausgabe", K::toggle, 9);
    add ("light.master", "Licht-Master", K::continuous, 9, 0.0, 1.0, 1.0);
    add ("light.blackout", "Licht-Blackout", K::toggle, 9);
    add ("light.strobe", "Stroboskop der Lampen freigeben", K::toggle, 9);
    add ("light.highlight", T8 ("Ausgewählte Lampen finden (volles Licht)"), K::toggle, 9);
    add ("light.next", T8 ("Nächste Lampe wählen"), K::trigger, 9);
    add ("light.prev", T8 ("Vorige Lampe wählen"), K::trigger, 9);
    add ("light.all", T8 ("Alle Lampen wählen"), K::trigger, 9);
    add ("light.reset", T8 ("Handwerte der gewählten Lampen aufgeben"), K::trigger, 9);
    for (int p = 0; p < (int) lightParameters.size(); ++p)
        add (lightParameterId (p), T8 ("Gewählte Lampen: ") + T8 (lightParameters[(size_t) p].name), K::continuous, 9);
    add ("light.clear", T8 ("Alle Handwerte aufgeben"), K::trigger, 10);
    add ("light.store", T8 ("Speichern: danach Gruppe, Preset, Effekt oder Abspieler drücken"), K::toggle, 10);
    add ("light.store.kind", T8 ("Was in ein Preset kommt"), K::stepped, 10, 0.0, 4.0);
    for (int i = 0; i < numLightGroups; ++i)  add (lightSlotId ("group", i), "Lampengruppe " + juce::String (i + 1), K::trigger, 10);
    for (int i = 0; i < numLightPresets; ++i) add (lightSlotId ("preset", i), "Licht-Preset " + juce::String (i + 1), K::trigger, 10);
    for (int i = 0; i < numLightPhasers; ++i) add (lightSlotId ("phaser", i), "Lichteffekt " + juce::String (i + 1) + T8 (" für die gewählten Lampen an/aus"), K::trigger, 11);
    add ("light.speed", T8 ("Tempo der Lichteffekte: ¼, ½, 1, 2, 4"), K::stepped, 11, 0.0, 4.0, 2.0);
    add ("light.follow", T8 ("Licht folgt dem Takt der Musik"), K::toggle, 11, 0.0, 1.0, 1.0);
    add ("light.bpm", T8 ("BPM des Lichts ohne laufenden Song"), K::continuous, 11, 40.0, 240.0, 120.0);
    add ("light.tap", T8 ("Takt des Lichts tippen"), K::trigger, 11);
    add ("light.songs", T8 ("Zum Song gespeichertes Licht starten"), K::toggle, 11, 0.0, 1.0, 1.0);
    add ("light.sound.gain", T8 ("Licht nach Sound: Empfindlichkeit"), K::continuous, 12, 0.0, 1.0, 0.5);
    add ("light.sound.fall", T8 ("Licht nach Sound: Abklingen (s)"), K::continuous, 12, 0.05, 1.5, 0.25);
    for (int i = 0; i < numLightLayouts; ++i) add (lightSlotId ("layout", i), "Licht-Layout " + juce::String (i + 1) + " zeigen", K::trigger, 12);
    for (int i = 0; i < numLightMacros; ++i)  add (lightSlotId ("macro", i), "Macro " + juce::String (i + 1) + " starten oder abbrechen", K::trigger, 12);
    for (int i = 0; i < numLightExecutors; ++i)
    {
        const auto executor = "Abspieler " + juce::String (i + 1) + ": ";
        add (executorId (i, "go"), executor + T8 ("Go (nächster Cue)"), K::trigger, 10);
        add (executorId (i, "back"), executor + T8 ("Zurück"), K::trigger, 10);
        add (executorId (i, "off"), executor + "Aus", K::trigger, 10);
        add (executorId (i, "flash"), executor + T8 ("Flash (solange gedrückt)"), K::trigger, 10);
        add (executorId (i, "fader"), executor + "Helligkeit", K::continuous, 10, 0.0, 1.0, 1.0);
    }

    add ("controller.shift", "Shift (Controller)", K::trigger, 4);
    add ("controller.learn", "MIDI Learn", K::toggle, 4);
    add ("controller.deck.left", "Controller links: Deck C statt A", K::toggle, 13);
    add ("controller.deck.right", "Controller rechts: Deck D statt B", K::toggle, 13);
    add ("controller.pads.left", "Controller links: Pad-Modus (Hot Cues, Loops, Clips, Licht)", K::stepped, 13, 0.0, 3.0);
    add ("controller.pads.right", "Controller rechts: Pad-Modus (Hot Cues, Loops, Clips, Licht)", K::stepped, 13, 0.0, 3.0);
    add ("library.scroll", T8 ("Bibliothek blättern"), K::stepped, 4, -1.0e6, 1.0e6);
    add ("nowplaying.on", "Titelanzeige auf zweitem Bildschirm", K::toggle, 6);

    // Auch die Oberfläche läuft über die Registry und wird damit später per MIDI steuerbar.
    add ("ui.fourdecks", "4 Decks anzeigen", K::toggle, 1);
    add ("ui.show.mixer", "Mixer anzeigen", K::toggle, 1, 0.0, 1.0, 1.0);
    add ("ui.show.effects", "Effekte anzeigen", K::toggle, 1, 0.0, 1.0, 1.0);
    add ("ui.show.waves", "Wellenformen der Decks parallel untereinander anzeigen", K::toggle, 13, 0.0, 1.0, 1.0);
    add ("ui.show.library", "Bibliothek anzeigen", K::toggle, 1, 0.0, 1.0, 1.0);
    add ("ui.show.video", "Video-Sektion anzeigen", K::toggle, 1);
    add ("ui.show.light", "Lichtfenster anzeigen", K::toggle, 9);
    add ("ui.fullscreen", "Vollbild", K::toggle, 1);
    add ("ui.wave.colours", "Farben der Wellenformen", K::stepped, 13, 0.0, 2.0, 0.0);
    add ("ui.scale", "Skalierung der Bedienelemente", K::continuous, 1, 0.8, 1.5, 1.0);
}
}
