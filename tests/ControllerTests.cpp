#include "Rig.h"
#include "DeviceTest.h"
#include "controllers/ControllerManager.h"
#include "core/Text.h"
#include <iostream>
#include <set>

using namespace dj;
using namespace testing;

struct NoJog : JogTarget
{
    void jogMoved (int d, double s) override { moved[(size_t) d] += s; }
    void jogTouched (int d, bool t) override { touched[(size_t) d] = t; }
    std::array<double, 4> moved {};
    std::array<bool, 4> touched {};
};

struct ControllerTests : juce::UnitTest
{
    ControllerTests() : UnitTest ("Controller") {}

    static Binding bind (const juce::String& source, const juce::String& target, BindingMode mode = BindingMode::absolute, bool shift = false)
    {
        Binding b;
        b.source = source; b.target = target; b.mode = mode; b.shift = shift;
        return b;
    }

    static std::vector<InputEvent> decode (MidiDecoder& d, const juce::MidiMessage& m)
    {
        std::vector<InputEvent> list;
        d.decode (m.getRawData(), m.getRawDataSize(), [&] (auto& e) { list.push_back (e); });
        return list;
    }

    void runTest() override
    {
        beginTest ("MIDI-Signale");
        {
            MidiDecoder d;
            auto e = decode (d, juce::MidiMessage::noteOn (3, 40, (juce::uint8) 100));
            expect (e.size() == 1 && e[0].source == "note:3:40" && e[0].button && e[0].value > 0.7);
            e = decode (d, juce::MidiMessage::noteOn (3, 40, (juce::uint8) 0));
            expect (e.size() == 1 && e[0].value <= 0.0, "Note On mit 0 = losgelassen");
            e = decode (d, juce::MidiMessage::controllerEvent (1, 7, 64));
            expect (e.size() == 1 && e[0].source == "cc:1:7");
            expectEquals (e[0].value, 0.5, "Mittelstellung exakt");
            e = decode (d, juce::MidiMessage::controllerEvent (1, 39, 0));
            expect (e.size() == 2 && e[1].source == "cc14:1:7");
            expectEquals (e[1].value, 0.5, "14-Bit-Mitte exakt");
            decode (d, juce::MidiMessage::controllerEvent (1, 7, 127));
            expectEquals (decode (d, juce::MidiMessage::controllerEvent (1, 39, 127))[1].value, 1.0);
            expectEquals (decode (d, juce::MidiMessage::pitchWheel (2, 8192))[0].value, 0.5);
            expectEquals (decodeRelative (127, RelativeCode::twosComplement), -1);
            expectEquals (decodeRelative (66, RelativeCode::signBit), -2);
            expectEquals (decodeRelative (63, RelativeCode::offset64), -1);
        }

        ControlRegistry r;
        registerAllControls (r);
        NoJog jog;
        const auto press = [] (MappingEngine& m, const char* s, bool down) { m.handle ({ s, down ? 1.0 : 0.0, down ? 127 : 0, true }); };

        beginTest ("Tasten: Umschalten, Halten, Werte, Mehrfachbelegung, Shift");
        {
            MappingEngine m (r, jog);
            auto hold = bind ("note:1:2", "deck.1.sync", BindingMode::button);
            hold.action = ButtonAction::hold;
            auto set = bind ("note:1:3", "deck.1.pitch", BindingMode::button);
            set.action = ButtonAction::set;
            set.amount = 0.75;
            m.setBindings ({ bind ("note:1:1", "deck.1.play", BindingMode::button), bind ("note:1:1", "deck.2.cue", BindingMode::button), hold, set,
                             bind ("note:1:4", "fx.1.type", BindingMode::button), bind ("note:1:9", "controller.shift", BindingMode::button),
                             bind ("note:1:1", "deck.1.keylock", BindingMode::button, true) });
            press (m, "note:1:1", true);
            expect (r.get ("deck.1.play").isOn() && r.get ("deck.2.cue").isOn(), "eine Taste, zwei Funktionen");
            press (m, "note:1:1", false);
            expect (r.get ("deck.1.play").isOn() && ! r.get ("deck.2.cue").isOn());
            press (m, "note:1:1", true); press (m, "note:1:1", false);
            expect (! r.get ("deck.1.play").isOn());
            press (m, "note:1:2", true);  expect (r.get ("deck.1.sync").isOn());
            press (m, "note:1:2", false); expect (! r.get ("deck.1.sync").isOn());
            press (m, "note:1:3", true);  expectEquals (r.get ("deck.1.pitch").get(), 0.5);
            for (int i = 0; i < 8; ++i) { press (m, "note:1:4", true); press (m, "note:1:4", false); }
            expectEquals (r.get ("fx.1.type").get(), 0.0, "Stufen laufen im Kreis");

            press (m, "note:1:9", true);
            press (m, "note:1:1", true);
            expect (r.get ("deck.1.keylock").isOn() && ! r.get ("deck.1.play").isOn(), "Shift-Ebene ersetzt die normale");
            press (m, "note:1:9", false);
            press (m, "note:1:1", false);
            press (m, "note:1:1", true);
            expect (r.get ("deck.1.play").isOn());
            press (m, "note:1:9", true);        // Shift waehrend Taste gehalten: Cue muss trotzdem loslassen
            press (m, "note:1:1", false);
            press (m, "note:1:9", false);
            expect (! r.get ("deck.2.cue").isOn(), "haengende Taste");
            press (m, "note:1:1", true);
            m.releaseAll();
            expect (! r.get ("deck.2.cue").isOn(), "Abziehen loest gehaltene Tasten");
        }

        beginTest ("Regler: Soft Takeover, umgekehrt, Abgleich, Shift-Ebene");
        {
            auto& gain = r.get ("mixer.ch.1.gain");
            gain.set (0.0);
            MappingEngine m (r, jog);
            m.setBindings ({ bind ("cc:1:1", "mixer.ch.1.gain"), bind ("note:1:9", "controller.shift", BindingMode::button), bind ("cc:1:1", "fx.1.mix", BindingMode::absolute, true) });
            const auto turn = [&m] (double v, bool adopt = false) { m.handle ({ "cc:1:1", v, 0, false }, adopt); };
            turn (0.9); expectEquals (gain.get(), 0.0, "springt nicht");
            turn (0.7); expectEquals (gain.get(), 0.0);
            turn (0.45); expectWithinAbsoluteError (gain.get(), -0.1, 1.0e-9, "nach dem Durchlaufen uebernommen");
            turn (0.2); expectWithinAbsoluteError (gain.get(), -0.6, 1.0e-9);
            gain.set (0.8);                     // am Bildschirm geaendert
            turn (0.25); expectEquals (gain.get(), 0.8);
            turn (0.95); expectWithinAbsoluteError (gain.get(), 0.9, 1.0e-9);
            turn (0.1, true); expectWithinAbsoluteError (gain.get(), -0.8, 1.0e-9, "Abgleich beim Verbinden");

            press (m, "note:1:9", true);
            r.get ("fx.1.mix").set (0.5);
            turn (0.3); turn (0.6);
            expectWithinAbsoluteError (r.get ("fx.1.mix").get(), 0.6, 1.0e-9);
            expectWithinAbsoluteError (gain.get(), -0.8, 1.0e-9);
            press (m, "note:1:9", false);
            turn (0.65); expectWithinAbsoluteError (gain.get(), -0.8, 1.0e-9, "nach Shift neu einholen");
            turn (0.05); expectWithinAbsoluteError (gain.get(), -0.9, 1.0e-9);

            auto inverted = bind ("cc:1:2", "mixer.ch.2.fader");
            inverted.invert = true;
            inverted.softTakeover = false;
            m.setBindings ({ inverted });
            m.handle ({ "cc:1:2", 0.25, 0, false });
            expectWithinAbsoluteError (r.get ("mixer.ch.2.fader").get(), 0.75, 1.0e-9);
        }

        beginTest ("Endlosregler und Jogwheel");
        {
            MappingEngine m (r, jog);
            auto slow = bind ("cc:1:5", "library.scroll", BindingMode::relative);
            slow.sensitivity = 0.5;
            m.setBindings ({ bind ("cc:1:4", "mixer.ch.1.filter", BindingMode::relative), slow, bind ("cc:1:6", "deck.2.jog", BindingMode::relative), bind ("note:1:6", "deck.2.jog.touch", BindingMode::button) });
            r.get ("mixer.ch.1.filter").set (0.0);
            for (int i = 0; i < 32; ++i) m.handle ({ "cc:1:4", 0, 1, false });
            expectWithinAbsoluteError (r.get ("mixer.ch.1.filter").get(), 0.5, 1.0e-9);
            m.handle ({ "cc:1:4", 0, 127, false });
            expect (r.get ("mixer.ch.1.filter").get() < 0.5);
            for (int i = 0; i < 5; ++i) m.handle ({ "cc:1:5", 0, 1, false });
            expectEquals (r.get ("library.scroll").get(), 2.0);
            m.handle ({ "cc:1:6", 0, 125, false });
            press (m, "note:1:6", true);
            expect (juce::exactlyEqual (jog.moved[1], -3.0) && jog.touched[1]);
            m.releaseAll();
            expect (! jog.touched[1]);
        }

        beginTest ("MIDI Learn erkennt die Art des Bedienelements");
        {
            struct Case { const char* name; std::vector<std::pair<int, int>> cc; BindingMode mode; const char* source; RelativeCode code; };
            std::vector<std::pair<int, int>> knob, fine, up, down, mixed, offset, sign;
            for (int i = 0; i < 12; ++i)
            {
                knob.push_back ({ 7, i + 1 });              // Regler nahe null: sieht fast aus wie ein Drehgeber
                fine.push_back ({ 8, 60 + i }); fine.push_back ({ 40, i * 11 % 128 });
                up.push_back ({ 9, 1 }); down.push_back ({ 9, 127 });
                mixed.push_back ({ 9, i < 6 ? 1 : 127 });
                offset.push_back ({ 9, i < 6 ? 65 : 63 });
                sign.push_back ({ 9, i < 6 ? 1 : 65 });
            }
            for (auto& c : { Case { "Regler", knob, BindingMode::absolute, "cc:2:7", {} }, { "14 Bit", fine, BindingMode::absolute, "cc14:2:8", {} },
                             { "vor", up, BindingMode::relative, "cc:2:9", RelativeCode::twosComplement }, { "zurueck", down, BindingMode::relative, "cc:2:9", RelativeCode::twosComplement },
                             { "beide", mixed, BindingMode::relative, "cc:2:9", RelativeCode::twosComplement }, { "65/63", offset, BindingMode::relative, "cc:2:9", RelativeCode::offset64 },
                             { "1/65", sign, BindingMode::relative, "cc:2:9", RelativeCode::signBit }, { "CC-Taste", { { 20, 127 }, { 20, 0 } }, BindingMode::button, "cc:2:20", {} } })
            {
                MidiDecoder d;
                LearnDetector l;
                double ms = 0.0;
                for (auto [cc, v] : c.cc)
                    for (auto& e : decode (d, juce::MidiMessage::controllerEvent (2, cc, v))) l.feed (e, ms += 5.0);
                expect (! l.finished (ms + 10.0), c.name);
                expect (l.finished (ms + 300.0), c.name);
                expect (l.result.mode == c.mode && l.result.source == c.source && l.result.code == c.code, juce::String (c.name) + ": " + l.result.source);
            }
        }

        beginTest ("Traktor Kontrol Z1: Berichte und Vorbelegung");
        {
            auto profile = ControllerProfile::builtIn()[0];
            int skipped = 0;
            const auto b = bindingsFromVar (profile.bindings, r, &skipped);
            expectEquals ((int) b.size(), 31);
            expectEquals (skipped, 0);
            for (auto& x : b) expect (profile.find (x.source) != nullptr, x.source);
            HidDecoder d (profile);
            // Echter Bericht des Geraets
            std::vector<std::uint8_t> report { 0x01, 0xfa, 0x08, 0x0a, 0x08, 0xe5, 0x07, 0xd9, 0x07, 0xf9, 0x07, 0x86, 0x09, 0xe1, 0x07, 0xe1, 0x07, 0x36, 0x08, 0x02,
                                               0x08, 0x2e, 0x08, 0x26, 0x0a, 0xf7, 0x0f, 0x52, 0x08, 0x00 };
            std::map<juce::String, double> v;
            const auto feed = [&] { v.clear(); d.decode (report, [&] (auto& e) { v[e.source] = e.value; }); };
            feed();
            expectEquals ((int) v.size(), 19);
            for (auto* id : { "high.a", "mid.a", "low.a", "filter.a", "high.b", "mid.b", "low.b", "filter.b" })
                expectEquals (v[id], 0.5, juce::String (id) + " rastet in der Mitte");
            expectWithinAbsoluteError (v["crossfader"], 0.5, 0.01, "Crossfader stand nahe der Mitte");
            expectEquals (v["fader.b"], 1.0, "Fader ganz oben");
            feed();
            expectEquals ((int) v.size(), 0, "unveraendert = keine Signale");
            report[3] = 0x0c;                   // Zittern um 2 Stufen
            feed();
            expectEquals ((int) v.size(), 0);
            report[29] = 0x12;                  // MODE und Kopfhoerer links
            report[23] = 0; report[24] = 0;
            feed();
            expect (v.size() == 3 && v["mode"] == 1.0 && v["cue.a"] == 1.0 && v["fader.a"] == 0.0);
        }

        beginTest ("Traktor Kontrol S4 MK3: Profil, Berichte, Deck-Umschaltung, Pads, Jogwheel, LEDs");
        {
            const auto profile = makeKontrolS4Mk3();
            int skipped = 0;
            const auto all = bindingsFromVar (profile.bindings, r, &skipped);
            expectEquals (skipped, 0);
            for (auto& x : all) expect (profile.find (x.source) != nullptr, x.source);
            std::set<juce::String> ids;
            std::set<std::pair<int, int>> places, lamps;
            for (auto& i : profile.inputs)
            {
                expect (ids.insert (i.id).second, "doppelt: " + i.id);
                expect (places.insert ({ i.report * 1000 + i.offset, i.mask != 0 ? i.mask : 256 + i.shift }).second, "gleiche Stelle: " + i.id);
            }
            for (auto& o : profile.outputs)
            {
                expect (lamps.insert ({ o.report, o.offset }).second, "LED doppelt: " + o.element + " " + juce::String (o.offset));
                expect (o.meter >= 0 || ids.contains (o.element), o.element);
                expect (o.offset < 95);
            }

            const auto dir = juce::File::createTempFile ("djing-s4");
            Rig rig;
            AudioEngine& engine = *rig.engine;
            TrackLoader loader (engine, rig.registry);
            ControllerManager m (rig.registry, engine, loader, dir);
            std::map<int, HidDevice::Report> out;
            m.addVirtualHid (profile, [&out] (auto& x) { out[x[0] == 50 ? 500 + x[1] : x[0]] = x; });
            const auto& key = profile.name;
            HidDevice::Report keys (80, 0), wheels (80, 0);
            keys[0] = 1; wheels[0] = 3;
            // Stellung der Regler, wie sie das angeschlossene Geraet gemeldet hat
            juce::MemoryBlock raw;
            raw.loadFromHexString ("02ff0f00000000000000000000d5070208 21065a0f0f0e6904b3017d090000ff0fb7044902a306da08ce08ff07ff07ff07e902ff07ff07a906ff07ff07ed075b09ff07ff07ff07ff079101dd07b809");
            HidDevice::Report knobs ((const std::uint8_t*) raw.getData(), (const std::uint8_t*) raw.getData() + raw.getSize());
            const auto send = [&] (const HidDevice::Report& x) { m.injectHid (key, x); };
            const auto value = [&] (const char* id) { return rig.c (id).get(); };
            const auto pushed = [&] (int offset, int bit, bool down) { auto& b = keys[(size_t) offset + 1]; b = (std::uint8_t) (down ? b | 1 << bit : b & ~(1 << bit)); send (keys); };
            const auto tap = [&] (int offset, int bit) { pushed (offset, bit, true); pushed (offset, bit, false); };
            const auto lit = [&] (int offset) { m.tick(); return (int) out[128][(size_t) offset + 1]; };
            keys[18] = 0x55; keys[19] = 2;
            send (keys); send (knobs); send (wheels);
            expectEquals (value ("mixer.ch.1.eq.high"), 0.0, "EQ in der Mittelrastung");
            expectEquals (value ("mixer.ch.4.eq.low"), 0.0);
            expectEquals (value ("mixer.ch.1.xfader"), 1.0, "Schalter in der Mitte");
            keys[18] = 0x56;                    // Kanal D auf links
            send (keys);
            expectEquals (value ("mixer.ch.4.xfader"), 0.0);

            tap (4, 0);
            expect (rig.c ("deck.1.play").isOn() && lit (55) == 70 && lit (66) == 0, "Play links = Deck A");
            pushed (4, 1, true);                 // Cue halten und dabei auf Deck C schalten
            tap (5, 3);
            expect (rig.c ("deck.1.cue").isOn() && ! rig.c ("deck.3.cue").isOn());
            pushed (4, 1, false);
            expect (! rig.c ("deck.1.cue").isOn(), "Loslassen gilt dem urspruenglichen Deck");
            rig.registry.dispatchChanges();
            expect (rig.c ("ui.fourdecks").isOn(), "Deck C wird sichtbar");
            expect (lit (55) == 0 && lit (13) == 14 && lit (12) == 44, "LEDs zeigen Deck C");
            tap (4, 0);
            expect (rig.c ("deck.3.play").isOn() && rig.c ("deck.1.play").isOn());
            tap (12, 0);
            expect (rig.c ("deck.2.play").isOn() && ! rig.c ("deck.4.play").isOn(), "rechte Seite bleibt auf B");
            tap (5, 2);
            tap (4, 0); tap (12, 0);
            expect (! rig.c ("deck.1.play").isOn());
            pushed (5, 1, true);
            tap (5, 7);
            pushed (5, 1, false);
            expect (rig.c ("deck.1.keylock").isOn() && ! rig.c ("deck.1.sync").isOn(), "Shift + Sync");

            // Drehgeber mit Ueberlauf 0 -> 15 und 15 -> 0
            const double size = value ("deck.1.loop.size"), scroll = value ("library.scroll");
            keys[20] = 0xf0; send (keys);
            expectEquals (value ("deck.1.loop.size"), size - 1.0);
            keys[20] = 0x20; send (keys);
            expectEquals (value ("deck.1.loop.size"), size + 2.0);
            keys[21] = 0x03; send (keys);
            expectEquals (value ("library.scroll"), scroll + 3.0);
            const auto jumps = rig.c ("deck.1.jump.forward").pressCount(), backs = rig.c ("deck.1.jump.back").pressCount();
            keys[20] = 0x21; send (keys);
            expect (rig.c ("deck.1.jump.forward").pressCount() == jumps + 1 && rig.c ("deck.1.jump.back").pressCount() == backs && ! rig.c ("deck.1.jump.forward").isOn(), "Sprung vor");
            keys[20] = 0x20; send (keys);
            expect (rig.c ("deck.1.jump.forward").pressCount() == jumps + 1 && rig.c ("deck.1.jump.back").pressCount() == backs + 1, "Sprung zurueck");

            // Pads: vier Modi, je Seite
            auto track = makeTrack (48000.0, 60.0, [] (double t) { return 0.3f * (float) std::sin (pi2 * 300.0 * t); });
            engine.deck (0).setTrack (track);
            rig.run (4800);
            pushed (3, 5, true);
            expect (rig.c ("deck.1.hotcue.1").isOn());
            pushed (3, 5, false);
            tap (4, 3);
            expectEquals (value ("controller.pads.left"), 1.0);
            expect (lit (56) == 70 && lit (9) == 44, "Modus-LEDs");
            expectEquals (lit (4), 28, "Pad 5 gedimmt gruen");
            pushed (3, 3, true);                 // Pad 5 = Loop halbieren
            expect (rig.c ("deck.1.loop.half").isOn() && ! rig.c ("deck.1.hotcue.5").isOn() && lit (4) == 30);
            pushed (3, 3, false);
            tap (4, 4);
            pushed (3, 0, true);
            expect (rig.c ("video.clip.1.8").isOn());
            pushed (3, 0, false);
            tap (4, 5);
            pushed (3, 5, true);
            expect (rig.c ("light.exec.1.go").isOn());
            pushed (3, 5, false);
            pushed (13, 5, true);
            expect (rig.c ("deck.2.hotcue.1").isOn(), "rechte Pads bleiben bei Hot Cues");
            pushed (13, 5, false);

            // Jogwheel: der erste Stand bewegt nichts, eine Umdrehung sind 1,8 s, auch ueber den Ueberlauf hinweg
            engine.deck (0).seek (48000.0 * 10);
            rig.run (4800);
            const auto wheel = [&] (std::uint32_t v) { for (int i = 0; i < 4; ++i) wheels[(size_t) (12 + i)] = (std::uint8_t) (v >> 8 * i); send (wheels); };
            pushed (16, 4, true);
            wheel ((std::uint32_t) -1000);
            wheel (0);
            wheel (2880);
            rig.run (9600);
            pushed (16, 4, false);
            rig.run (4800);
            const double expected = 48000.0 * (10.0 + 1.8);
            const double at = engine.deck (0).getPosition().frame;
            expect (std::abs (at - expected) < 600.0, "Jogwheel: " + juce::String (at / 48000.0, 3) + " s");

            m.tick();
            expect (out.contains (129) && out.contains (500) && out.contains (501) && out.contains (48), "alle Ausgaben gesendet");
            expectEquals ((int) out[500][2], 0, "ohne geladenen Track kein Lichtpunkt");
            dir.deleteRecursively();
        }

        beginTest ("Verwaltung: Anlernen, LEDs, Motorfader, Speichern, Import");
        {
            const auto dir = juce::File::createTempFile ("djing-controller");
            Rig rig;
            AudioEngine& engine = *rig.engine;
            TrackLoader loader (engine, rig.registry);
            std::vector<juce::MidiMessage> sent;
            const auto cc = [] (int n, int v) { return juce::MidiMessage::controllerEvent (1, n, v); };
            {
                ControllerManager m (rig.registry, engine, loader, dir);
                m.addVirtualDevice ("Test: A/B", [&sent] (auto& x) { sent.push_back (x); });
                const juce::String key = "Test: A/B";
                const auto learn = [&] (const char* target, std::vector<juce::MidiMessage> messages)
                {
                    m.learn (target);
                    for (auto& x : messages) m.injectMidi (key, x);
                    juce::Thread::sleep (270);
                    m.tick();
                    expect (m.getLearnTarget().isEmpty(), juce::String (target) + " nicht gelernt");
                };
                const auto noteOn = [] (int n) { return juce::MidiMessage::noteOn (1, n, (juce::uint8) 127); };
                const auto noteOff = [] (int n) { return juce::MidiMessage::noteOff (1, n); };
                learn ("controller.shift", { noteOn (99) });
                m.injectMidi (key, noteOff (99));
                learn ("deck.1.play", { noteOn (10) });
                expect (! rig.c ("deck.1.play").isOn(), "Anlernen loest nichts aus");
                m.injectMidi (key, noteOff (10));
                m.learn ("deck.1.sync");
                m.injectMidi (key, noteOn (99));
                m.injectMidi (key, noteOn (10));
                m.tick();
                m.injectMidi (key, noteOff (10));
                m.injectMidi (key, noteOff (99));
                learn ("mixer.crossfader", { cc (7, 10), cc (7, 11), cc (7, 12), cc (7, 13) });
                learn ("deck.1.jog", { cc (30, 1), cc (30, 1), cc (30, 1), cc (30, 1) });
                learn ("deck.1.hotcue.1", { noteOn (20) });
                m.injectMidi (key, noteOff (20));
                auto b = m.getBindings (key);
                expectEquals ((int) b.size(), 6);
                expect (b[2].shift && b[2].source == "note:1:10" && b[1].source == "note:1:10" && ! b[1].shift, "Shift-Ebene angelernt");

                m.injectMidi (key, noteOn (10));
                sent.clear();
                m.tick();
                expect (rig.c ("deck.1.play").isOn());
                expect (sent.size() == 1 && sent[0].isNoteOn() && sent[0].getNoteNumber() == 10 && sent[0].getVelocity() == 127, "LED an");
                m.injectMidi (key, noteOff (10));
                sent.clear();
                m.tick();
                expect (sent.empty(), "LED sendet nur Aenderungen");
                m.injectMidi (key, noteOn (10));
                m.tick();
                expect (sent.size() == 1 && sent[0].getNoteNumber() == 10 && sent[0].getRawData()[2] == 0, "LED aus");

                // Motorfader folgt, aber nicht gegen die Hand
                b[3].motor = true;
                m.setBindings (key, b);
                juce::Thread::sleep (450);
                sent.clear();
                rig.c ("mixer.crossfader").set (1.0);
                m.tick();
                expect (std::any_of (sent.begin(), sent.end(), [] (auto& x) { return x.isController() && x.getControllerNumber() == 7 && x.getControllerValue() == 127; }), "Motorfader");
                m.injectMidi (key, cc (7, 126));
                sent.clear();
                rig.c ("mixer.crossfader").set (0.0);
                m.tick();
                expect (std::none_of (sent.begin(), sent.end(), [] (auto& x) { return x.isController(); }), "Fader kaempft gegen die Hand");

                // Jogwheel: im Stand suchen, bei Wiedergabe anschieben
                auto track = makeTrack (48000.0, 60.0, [] (double t) { return 0.3f * (float) std::sin (pi2 * 300.0 * t); });
                engine.deck (0).setTrack (track);
                rig.run (4800);
                engine.deck (0).seek (48000.0 * 10);
                rig.run (4800);
                for (int i = 0; i < 100; ++i) m.injectMidi (key, cc (30, 1));
                rig.run (9600);
                juce::Thread::sleep (140);
                m.tick();
                rig.run (4800);
                expectWithinAbsoluteError (engine.deck (0).getPosition().frame, 48000.0 * (10.0 + 100 * 1.8 / 256.0), 600.0, "Jogwheel im Stand");
                rig.c ("deck.1.play").set (1.0);
                rig.run (4800);
                const double p0 = engine.deck (0).getPosition().frame;
                for (int k = 0; k < 10; ++k) { m.injectMidi (key, cc (30, 6)); m.tick(); rig.run (1440); }
                const double pushed = engine.deck (0).getPosition().frame - p0;
                expect (pushed > 14400.0 * 1.1 && pushed < 14400.0 * 1.35, "Anschieben: " + juce::String (pushed / 14400.0, 3));
                m.tick();
                rig.run (9600);
                const double p1 = engine.deck (0).getPosition().frame;
                rig.run (14400);
                expectWithinAbsoluteError (engine.deck (0).getPosition().frame - p1, 14400.0, 5.0, "danach wieder normales Tempo");

                expect (m.exportMapping (key, dir.getChildFile ("export.json")).wasOk());
                m.setBindings (key, {});
                expect (m.getBindings (key).empty());
                expect (m.importMapping (key, dir.getChildFile ("export.json")).wasOk() && m.getBindings (key) == b, "Import");
                dir.getChildFile ("muell.json").replaceWithText ("{\"x\": 1}");
                expect (m.importMapping (key, dir.getChildFile ("muell.json")).failed() && m.getBindings (key) == b);
            }
            ControllerManager again (rig.registry, engine, loader, dir);
            again.addVirtualDevice ("Test: A/B", {});
            expectEquals ((int) again.getBindings ("Test: A/B").size(), 6, "nach Neustart geladen");
            dir.deleteRecursively();
        }
    }
};

static ControllerTests controllerTests;

/** Rohdaten eines HID-Geraets ohne Profil: zeigt je Bericht geaenderte Bytes. Schreibt nichts an das Geraet. */
static int runRawHid (int vendor, int product, int seconds)
{
    for (auto& info : HidInfo::all())
    {
        if (info.vendor != vendor || info.product != product)
            continue;
        auto hid = HidDevice::open (info.path);
        std::cout << info.path << (hid == nullptr ? " nicht lesbar" : "") << std::endl;
        if (hid == nullptr)
            continue;
        std::cout << "Ausgabe " << hid->outputLength() << " Bytes" << std::endl;
        for (int id : { 1, 2, 3 })
        {
            HidDevice::Report r;
            const bool ok = hid->readInput (id, r);
            std::cout << "Bericht " << id << (ok ? ": " + juce::String::toHexString (r.data(), (int) r.size()) : juce::String (": keine Antwort")) << std::endl;
        }
        std::map<int, HidDevice::Report> last;
        std::map<int, int> count;
        juce::CriticalSection lock;
        hid->start ([&] (const HidDevice::Report& r)
        {
            const juce::ScopedLock sl (lock);
            auto& old = last[r[0]];
            ++count[r[0]];
            juce::String text;
            if (old.size() == r.size())
                for (size_t i = 1; i < r.size(); ++i)
                    if (old[i] != r[i]) text << " " << (int) i << ":" << juce::String::toHexString (old[i]) << ">" << juce::String::toHexString (r[i]);
            if (r[0] != 3 || count[3] % 50 == 0 || text.length() < 40)
                if (text.isNotEmpty()) std::cout << juce::Time::getMillisecondCounter() % 100000 << " B" << (int) r[0] << text << std::endl;
            old = r;
        }, [] { std::cout << "Verbindung verloren" << std::endl; });
        juce::Thread::sleep (seconds * 1000);
        hid->stop();
        for (auto& c : count) std::cout << "Bericht " << c.first << ": " << c.second << " Stueck" << std::endl;
    }
    return 0;
}

/** Echte Geräte: zeigt Erkennung und Signale; --leds lässt alle LEDs nacheinander aufleuchten. */
int runControllerTool (const juce::StringArray& args)
{
    if (const int raw = args.indexOf ("--raw"); raw >= 0)        // --controllers --raw 17cc 1720 20
        return runRawHid (args[raw + 1].getHexValue32(), args[raw + 2].getHexValue32(), args[raw + 3].getIntValue());
    ControlRegistry r;
    registerAllControls (r);
    AudioEngine engine (r);
    TrackLoader loader (engine, r);
    const auto dir = juce::File::createTempFile ("djing-hw");
    {
        ControllerManager m (r, engine, loader, dir);
        m.onMessage = [] (auto& t) { std::cout << t << std::endl; };
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        m.start();
        std::cout << "Suche: " << juce::Time::getMillisecondCounterHiRes() - t0 << " ms" << std::endl;
        for (auto& d : m.getDevices()) std::cout << d.key << " | " << d.status << std::endl;
        std::vector<double> last;
        for (auto& c : r.all()) last.push_back (c->get());
        for (size_t i = 0; i < last.size(); ++i)
            if (const auto& c = *r.all()[i]; ! juce::exactlyEqual (c.get(), c.spec.defaultValue)) std::cout << "  Start " << c.spec.id << " = " << c.get() << std::endl;
        if (args.contains ("--leds"))
            for (auto* id : { "mixer.ch.1.cue", "mixer.ch.2.cue", "fx.1.on", "fx.2.on", "deck.1.play", "deck.2.play", "controller.shift" })
            {
                r.get (id).set (1.0);
                std::cout << "LED " << id << std::endl;
                juce::MessageManager::getInstance()->runDispatchLoopUntil (700);
                r.get (id).set (0.0);
            }
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (1, args[args.size() - 1].getIntValue()) * 1000;
        while (juce::Time::getMillisecondCounter() < end)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
            for (size_t i = 0; i < last.size(); ++i)
                if (const double v = r.all()[i]->get(); ! juce::exactlyEqual (v, std::exchange (last[i], v))) std::cout << r.all()[i]->spec.id << " = " << v << std::endl;
        }
    }
    dir.deleteRecursively();
    return 0;
}
