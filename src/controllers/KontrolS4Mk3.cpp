#include "ControllerProfile.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
/*  Traktor Kontrol S4 MK3 (nur HID). Lage der Bedienelemente und LEDs nach der öffentlichen Beschreibung des Mixxx-Projekts,
    Regler- und Radberichte am Gerät gegengeprüft. Eigene Umsetzung.
    Bericht 1: Tasten, Drehgeber, Schalter; 2: Regler; 3: Jogwheels. Ausgabe 128: LEDs, 129: Pegel, 48 und 50: Ring der Jogwheels.
    Motoren (Bericht 49) und Displays spricht Djing nicht an. Master-, Booth- und Kopfhörerregler wirken direkt in der Soundkarte. */
ControllerProfile makeKontrolS4Mk3()
{
    using Kind = ControllerProfile::Input::Kind;
    // Palettenwert je Farbe; +0 gedimmt, +2 hell. LEDs ohne Farbe bekommen denselben hellen Wert.
    enum Colour { none = 0, red = 4, carrot = 8, orange = 12, yellow = 20, green = 28, aqua = 32, sky = 40, blue = 44, purple = 48, magenta = 56, pink = 60, white = 68 };
    constexpr int bright = 2;

    ControllerProfile p;
    p.name = "Traktor Kontrol S4 MK3";
    p.vendor = 0x17cc;
    p.product = 0x1720;
    p.inputReport = 1;
    p.outputReport = 128;
    p.note = T8 ("Decktasten: links A/C, rechts B/D. Pad-Modi: Hotcue; Record = Loops und Sprünge; Samples = Videoclips; Mute = Licht. "
                 "Shift + Pad löscht den Hot Cue, Shift + Sync = Key Lock. Browser-Drehgeber: blättern, drücken = laden.");
    Bindings bindings;

    const auto input = [&p] (juce::String id, juce::String name, Kind kind, int report, int offset) -> ControllerProfile::Input&
    {
        ControllerProfile::Input i;
        i.id = std::move (id); i.name = std::move (name); i.kind = kind; i.report = report;
        i.offset = offset + 1;                  // die Tabellen unten zählen ohne Berichtsnummer
        return p.inputs.emplace_back (std::move (i));
    };
    const auto button = [&] (const juce::String& id, const juce::String& name, int offset, int bit) -> ControllerProfile::Input&
    {
        auto& i = input (id, name, Kind::button, 1, offset);
        i.mask = 1 << bit;
        return i;
    };
    const auto knob = [&] (const juce::String& id, const juce::String& name, int offset, bool centre) { input (id, name, Kind::knob, 2, offset).centre = centre; };
    const auto led = [&p] (const juce::String& element, int offset, int colour, bool dim)
    {
        ControllerProfile::Output o;
        o.offset = offset + 1; o.element = element; o.layered = true;
        o.on = (colour == none ? (int) white : colour) + bright;
        o.off = dim ? colour : 0;
        p.outputs.push_back (o);
    };
    const auto bind = [&bindings] (const juce::String& source, const juce::String& target, BindingMode mode) -> Binding&
    {
        Binding b;
        b.source = source; b.target = target; b.mode = mode;
        return bindings.emplace_back (std::move (b));
    };

    for (int side = 0; side < 2; ++side)
    {
        const juce::String s (side == 0 ? ".a" : ".b"), where (side == 0 ? " links" : " rechts"), sideName (side == 0 ? "left" : "right");
        const auto deckBind = [&] (const juce::String& source, const char* target, BindingMode mode = BindingMode::button) -> Binding&
        {
            auto& b = bind (source + s, deckId (side, target), mode);
            b.follow = true;
            return b;
        };

        struct Key { const char *id, *name; int offset[2], bit[2], led[2]; int colour; bool dim; };
        static const Key keys[] {
            { "play", "Play", { 4, 12 }, { 0, 0 }, { 55, 66 }, none, false },          { "cue", "Cue", { 4, 14 }, { 1, 5 }, { 8, 31 }, orange, true },
            { "sync", "Sync", { 5, 14 }, { 7, 4 }, { 14, 37 }, aqua, true },           { "master", "Master", { 0, 10 }, { 0, 0 }, { 15, 38 }, white, true },
            { "shift", "Shift", { 5, 14 }, { 1, 1 }, { 59, 70 }, none, false },        { "flux", "Flux", { 1, 10 }, { 5, 5 }, { 61, 72 }, none, false },
            { "reverse", "Reverse", { 1, 10 }, { 4, 4 }, { 60, 71 }, none, false },    { "mode.hotcue", "Hotcue", { 4, 12 }, { 2, 2 }, { 9, 32 }, blue, true },
            { "mode.record", "Record", { 4, 12 }, { 3, 3 }, { 56, 67 }, none, false }, { "mode.samples", "Samples", { 4, 12 }, { 4, 4 }, { 57, 68 }, none, false },
            { "mode.mute", "Mute", { 4, 12 }, { 5, 5 }, { 58, 69 }, none, false },     { "mode.stems", "Stems", { 5, 12 }, { 0, 1 }, { 10, 33 }, blue, false },
            { "deck1", "Deck A/B", { 5, 14 }, { 2, 2 }, { 12, 35 }, blue, true },      { "deck2", "Deck C/D", { 5, 14 }, { 3, 3 }, { 13, 36 }, orange, true },
            { "turntable", "TT", { 5, 14 }, { 5, 6 }, { 17, 40 }, white, false },      { "jogmode", "Jog", { 5, 14 }, { 4, 0 }, { 16, 39 }, white, false },
            { "grid", "Grid", { 5, 14 }, { 6, 7 }, { 18, 41 }, white, false },         { "view", "Browser View", { 1, 9 }, { 0, 0 }, { 19, 42 }, white, true },
            { "playlist", "Browser Playlist", { 1, 9 }, { 1, 3 }, { 20, 43 }, white, true }, { "star", "Browser Stern", { 0, 9 }, { 4, 1 }, { 21, 44 }, white, false },
            { "preview", "Browser Preview", { 0, 9 }, { 5, 2 }, { 22, 45 }, white, false }
        };
        for (auto& k : keys)
        {
            button (k.id + s, k.name + where, k.offset[side], k.bit[side]);
            led (k.id + s, k.led[side], k.colour, k.dim);
        }

        static const int pressAt[3][2][2] { { { 6, 2 }, { 15, 5 } }, { { 6, 5 }, { 15, 2 } }, { { 0, 1 }, { 10, 1 } } };
        static const int turnAt[3][2][2] { { { 19, 0 }, { 20, 4 } }, { { 19, 4 }, { 21, 0 } }, { { 20, 0 }, { 21, 4 } } };
        static const char* const encoders[3][2] { { "move", "Drehgeber Move" }, { "loop", "Drehgeber Loop" }, { "browse", "Drehgeber Browser" } };
        for (int i = 0; i < 3; ++i)
        {
            input (encoders[i][0] + s, encoders[i][1] + where, Kind::encoder, 1, turnAt[i][side][0]).shift = turnAt[i][side][1];
            button (juce::String (encoders[i][0]) + ".press" + s, encoders[i][1] + where + T8 (" drücken"), pressAt[i][side][0], pressAt[i][side][1]);
        }

        knob ("tempo" + s, "Tempofader" + where, side == 0 ? 12 : 10, true);
        // Der Zähler hat 2880 Schritte je Umdrehung, das Deck rechnet mit 256.
        input ("jog" + s, "Jogwheel" + where, Kind::wheel, 3, side == 0 ? 11 : 39).steps = 256.0 / 2880.0;
        button ("jog.touch" + s, T8 ("Jogwheel berührt") + where, 16, 4 + side).touch = true;
        p.rings.push_back ({ 50, side, 2880, { blue + bright, orange + bright }, "jog" + s });

        // Belegung des Decks
        deckBind ("play", "play");
        deckBind ("cue", "cue");
        deckBind ("sync", "sync");
        deckBind ("sync", "keylock").shift = true;
        deckBind ("master", "title");
        deckBind ("flux", "slip");
        deckBind ("tempo", "pitch", BindingMode::absolute);
        deckBind ("jog", "jog", BindingMode::relative);
        deckBind ("jog.touch", "jog.touch");
        deckBind ("move", "jump.forward", BindingMode::relative);
        deckBind ("move", "jump.back", BindingMode::relative).invert = true;
        deckBind ("move.press", "loop.roll");
        deckBind ("loop", "loop.size", BindingMode::relative);
        deckBind ("loop.press", "loop.active");
        deckBind ("browse.press", "load");
        bind ("browse" + s, "library.scroll", BindingMode::relative);
        auto& fast = bind ("browse" + s, "library.scroll", BindingMode::relative);
        fast.shift = true;
        fast.sensitivity = 10.0;
        bind ("shift" + s, "controller.shift", BindingMode::button);
        bind ("view" + s, "ui.show.waves", BindingMode::button);
        bind ("playlist" + s, "ui.show.library", BindingMode::button);
        const auto choose = [&] (const char* source, const juce::String& target, double amount)
        {
            auto& b = bind (source + s, target + sideName, BindingMode::button);
            b.action = ButtonAction::set;
            b.amount = amount;
        };
        choose ("deck1", "controller.deck.", 0.0);
        choose ("deck2", "controller.deck.", 1.0);
        choose ("mode.hotcue", "controller.pads.", 0.0);
        choose ("mode.record", "controller.pads.", 1.0 / 3.0);
        choose ("mode.samples", "controller.pads.", 2.0 / 3.0);
        choose ("mode.mute", "controller.pads.", 1.0);

        // Pads
        static const int padBits[] { 5, 4, 7, 6, 3, 2, 1, 0 };
        static const int cueColours[] { green, yellow, orange, red, pink, purple, blue, aqua };
        static const char* const loops[] { "loop.in", "loop.out", "loop.active", "loop.roll", "loop.half", "loop.double", "jump.back", "jump.forward" };
        for (int i = 0; i < 8; ++i)
        {
            const auto number = juce::String (i + 1), pad = "pad." + number + s;
            button (pad, "Pad " + number + where, side == 0 ? 3 : 13, padBits[i]);
            led (pad, (side == 0 ? 0 : 23) + i, cueColours[i], false);
            const auto page = [&] (int is, const juce::String& target, int colour, bool shift) -> Binding&
            {
                auto& b = bind (pad, target, BindingMode::button);
                b.when = "controller.pads." + sideName;
                b.is = is;
                b.shift = shift;
                b.follow = is < 2;
                if (colour != none) { b.ledOn = colour + bright; b.ledOff = colour; }
                return b;
            };
            page (0, deckId (side, "hotcue." + number), none, false);
            page (0, deckId (side, "hotcue.clear." + number), none, true);
            page (1, deckId (side, loops[i]), i < 6 ? green : sky, false);
            page (2, clipId (side, i), purple, false);
            page (3, executorId (i, side == 0 ? "go" : "flash"), side == 0 ? yellow : white, false);
            page (3, side == 0 ? executorId (i, "off") : lightSlotId ("phaser", i), side == 0 ? red : magenta, true);
        }

        // Effekteinheit
        const auto unit = ".fx" + juce::String (side + 1), unitName = " FX " + juce::String (side + 1);
        knob ("mix" + unit, "Dry/Wet" + unitName, side == 0 ? 30 : 70, false);
        bind ("mix" + unit, fxId (side, "mix"), BindingMode::absolute);
        for (int i = 0; i < 3; ++i)
        {
            const auto id = "knob" + juce::String (i + 1) + unit;
            knob (id, "Regler " + juce::String (i + 1) + unitName, (side == 0 ? 32 : 72) + i * 2, false);
            bind (id, fxId (side, "param." + juce::String (i + 1)), BindingMode::absolute);
        }
        static const int fxAt[4][2][3] { { { 1, 6, 62 }, { 9, 4, 73 } }, { { 1, 7, 63 }, { 9, 5, 74 } }, { { 1, 3, 64 }, { 9, 6, 75 } }, { { 1, 2, 65 }, { 9, 7, 76 } } };
        for (int i = 0; i < 4; ++i)
        {
            const auto id = "button" + juce::String (i) + unit;
            button (id, (i == 0 ? juce::String ("Haupttaste") : "Taste " + juce::String (i)) + unitName, fxAt[i][side][0], fxAt[i][side][1]);
            led (id, fxAt[i][side][2], none, false);
        }
        bind ("button0" + unit, fxId (side, "on"), BindingMode::button);
        for (int i = 1; i <= 2; ++i)            // 1 = voriger, 2 = nächster Effekt
        {
            auto& b = bind ("button" + juce::String (i) + unit, fxId (side, "type"), BindingMode::button);
            b.invert = i == 1;
            b.feedback = false;
        }
    }

    // Mixer, Kanal A bis D
    struct Channel { int gain, high, mid, low, filter, fader; int fx1[2], fx2[2], cue[2]; int cross, led; };
    static const Channel channels[] {
        { 16, 44, 46, 48, 64, 2, { 2, 3 }, { 2, 4 }, { 7, 3 }, 4, 77 },   { 18, 50, 52, 54, 66, 4, { 2, 5 }, { 2, 6 }, { 7, 6 }, 2, 81 },
        { 14, 38, 40, 42, 62, 6, { 2, 0 }, { 2, 2 }, { 7, 2 }, 6, 85 },   { 20, 56, 58, 60, 68, 8, { 2, 7 }, { 11, 7 }, { 7, 7 }, 0, 89 }
    };
    for (int c = 0; c < numDecks; ++c)
    {
        const auto& ch = channels[c];
        const auto id = ".ch" + juce::String (c + 1), name = " Kanal " + deckLetter (c);
        const auto pot = [&] (const char* element, const char* text, int offset, const char* target, bool centre)
        {
            knob (element + id, text + name, offset, centre);
            bind (element + id, channelId (c, target), BindingMode::absolute);
        };
        pot ("gain", "Gain", ch.gain, "gain", true);
        pot ("high", "High", ch.high, "eq.high", true);
        pot ("mid", "Mid", ch.mid, "eq.mid", true);
        pot ("low", "Low", ch.low, "eq.low", true);
        pot ("filter", "Filter", ch.filter, "filter", true);
        pot ("fader", "Fader", ch.fader, "fader", false);
        button ("cue" + id, T8 ("Kopfhörer") + name, ch.cue[0], ch.cue[1]);
        button ("fx1" + id, "FX 1" + name, ch.fx1[0], ch.fx1[1]);
        button ("fx2" + id, "FX 2" + name, ch.fx2[0], ch.fx2[1]);
        led ("cue" + id, ch.led, none, false);
        led ("fx1" + id, ch.led + 1, none, false);
        led ("fx2" + id, ch.led + 2, none, false);
        bind ("cue" + id, channelId (c, "cue"), BindingMode::button);
        bind ("fx1" + id, fxId (0, "deck." + juce::String (c + 1)), BindingMode::button);
        bind ("fx2" + id, fxId (1, "deck." + juce::String (c + 1)), BindingMode::button);

        auto& cross = input ("xfader" + id, "Crossfader-Schalter" + name, Kind::selector, 1, 17);
        cross.shift = ch.cross;
        cross.max = 2.0;
        auto& side = bind ("xfader" + id, channelId (c, "xfader"), BindingMode::absolute);
        side.invert = true;                     // 0 = rechts, 1 = Mitte, 2 = links
        side.softTakeover = false;              // ein Schalter hat nur Stellungen

        // Pegel: 14 Stufen und die Clip-Anzeige
        static const int levels[] { -36, -30, -24, -20, -17, -14, -11, -8, -6, -4, -2, 0, 2, 4, 6 };
        for (int i = 0; i < (int) std::size (levels); ++i)
        {
            ControllerProfile::Output o;
            o.report = 129; o.offset = 1 + c * 15 + i; o.meter = c; o.threshold = levels[i];
            p.outputs.push_back (o);
        }
    }
    knob ("crossfader", "Crossfader", 0, true);
    bind ("crossfader", "mixer.crossfader", BindingMode::absolute);
    button ("quantize", "Quantize", 11, 6);
    led ("quantize", 93, none, false);
    for (int d = 0; d < numDecks; ++d)
        bind ("quantize", deckId (d, "quantize"), BindingMode::button);

    // Schaltet die Ringe der Jogwheels frei.
    p.startReports = { { 48, 0, 1, 3 }, { 48, 1, 1, 3 } };
    p.bindings = bindingsToVar (bindings);
    return p;
}
}
