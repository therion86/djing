#include "Rig.h"
#include <numeric>
#include "audio/TrackAnalyzer.h"
#include "audio/TrackLoader.h"
#include "core/Musical.h"

using namespace dj;
using namespace testing;

namespace
{
/** Kick auf jedem Beat, Hi-Hat auf dem Offbeat, erster Beat bei start Sekunden. */
std::vector<float> beatSignal (double sr, double seconds, double bpm, double start)
{
    std::vector<float> x ((size_t) (sr * seconds));
    juce::Random random (7);
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / sr - start;
        if (t < 0.0) continue;
        const double beat = std::fmod (t, 60.0 / bpm), off = std::fmod (t + 30.0 / bpm, 60.0 / bpm);
        x[i] = (float) (0.8 * std::exp (-beat * 14.0) * std::sin (pi2 * (50.0 * beat + 4.0 * (1.0 - std::exp (-beat * 30.0))))
                        + 0.35 * std::exp (-off * 60.0) * (random.nextFloat() * 2.0f - 1.0f));
    }
    return x;
}

/** Track, dessen Sample-Wert die Position verrät (Rampe), mit Grid. */
std::shared_ptr<Track> gridTrack (double bpm, double firstBeat = 0.0, double seconds = 60.0, double sr = 48000.0)
{
    auto t = makeTrack (sr, seconds, [] (double time) { return 0.3f * (float) std::sin (pi2 * 1000.0 * time); });
    t->meta.bpm = bpm;
    t->meta.firstBeat = firstBeat;
    return t;
}
}

struct AnalyzerTests : juce::UnitTest
{
    AnalyzerTests() : UnitTest ("TrackAnalyzer") {}

    void runTest() override
    {
        beginTest ("Tempo und Beat-Position");
        double offsetSum = 0.0;
        int count = 0;
        for (double sr : { 44100.0, 48000.0 })
            for (double bpm : { 85.0, 100.0, 120.0, 124.37, 128.0, 140.0, 174.0 })
            {
                const auto x = beatSignal (sr, 90.0, bpm, 0.8);
                TrackAnalyzer a (sr);
                a.process (x.data(), x.data(), (int) x.size());
                const auto r = a.finish();
                const double beat = 60.0 / r.bpm, error = std::remainder (r.firstBeat - 0.8, beat);
                offsetSum += error; ++count;
                logMessage ("  " + juce::String (sr, 0) + " Hz, " + juce::String (bpm) + " BPM -> " + juce::String (r.bpm, 3) + ", Phase " + juce::String (error * 1000.0, 1)
                            + " ms, erster Beat " + juce::String (r.firstBeat, 3) + " s, Konfidenz " + juce::String (r.confidence, 2));
                expectWithinAbsoluteError (r.bpm, bpm, 0.02);
                expect (std::abs (error) < 0.008);
                expect (std::abs (r.firstBeat - 0.8) < 0.02, "erster Beat");
            }
        logMessage ("  mittlerer Versatz " + juce::String (1000.0 * offsetSum / count, 2) + " ms");

        beginTest ("Ohne Beat kein erfundenes Tempo");
        {
            std::vector<float> silence (48000 * 30);
            TrackAnalyzer a (48000.0);
            a.process (silence.data(), silence.data(), (int) silence.size());
            const auto r = a.finish();
            expectEquals (r.bpm, 0.0);
            expectEquals (r.key, -1);
        }

        beginTest ("Schwankendes Tempo wie bei Livemusik");
        {
            // Das Tempo wechselt alle sechs Sekunden zufällig zwischen 118,2 und 121,8 BPM, dazu dichte Hi-Hats ohne Takt.
            juce::Random random (11);
            const double sr = 44100.0;
            std::vector<float> x ((size_t) (sr * 700.0));
            double beat = 0.0, bpm = 120.0, hat = 0.0, nextHat = 0.0;
            for (size_t i = 0; i < x.size(); ++i)
            {
                if (i % 264600 == 0) bpm = i == 0 ? 120.0 : 118.2 + 3.6 * random.nextDouble();
                if ((hat += 1.0 / sr) > nextHat) { hat = 0.0; nextHat = 0.05 + 0.1 * random.nextDouble(); }
                const double t = std::fmod (beat, 1.0) * 60.0 / bpm;
                x[i] = (float) (0.7 * std::exp (-t * 14.0) * std::sin (pi2 * 55.0 * t) + 0.45 * std::exp (-hat * 90.0) * (random.nextDouble() * 2.0 - 1.0));
                beat += bpm / 60.0 / sr;
            }
            TrackAnalyzer a (sr);
            a.process (x.data(), x.data(), (int) x.size());
            const auto r = a.finish();
            logMessage ("  " + juce::String (r.bpm, 2) + " BPM, erster Beat " + juce::String (r.firstBeat, 3) + " s, Konfidenz " + juce::String (r.confidence, 3));
            expect (r.confidence < 0.08, "der Fall mit schwankendem Tempo wird geprüft");
            expectWithinAbsoluteError (r.bpm, 120.0, 2.0);
            expect (r.firstBeat < 2.0 && std::abs (std::remainder (r.firstBeat, 0.5)) < 0.03, "Grid passt am Anfang");
        }

        beginTest ("Zufällige Anschläge ergeben kein Tempo");
        {
            juce::Random random (3);
            std::vector<float> x (44100 * 500);
            for (size_t start = 0; start < x.size(); start += (size_t) (44100.0 * (0.05 + 0.3 * random.nextDouble())))
                for (size_t i = start; i < juce::jmin (x.size(), start + 8000); ++i)
                    x[i] += (float) (0.6 * std::exp (-(double) (i - start) / 1500.0) * std::sin (pi2 * 80.0 * (double) (i - start) / 44100.0));
            TrackAnalyzer a (44100.0);
            a.process (x.data(), x.data(), (int) x.size());
            const auto r = a.finish();
            logMessage ("  " + juce::String (r.bpm, 2) + " BPM, Konfidenz " + juce::String (r.confidence, 3));
            expect (r.confidence < 0.08, "der Fall ohne festen Takt wird geprüft");
            expectEquals (r.bpm, 0.0);
        }

        beginTest ("Tonart");
        const auto keyOf = [] (std::initializer_list<int> chords, bool minorFirst)
        {
            // Akkordfolge aus Dreiklängen mit Obertönen; negative Werte = Moll
            std::vector<float> x (44100 * 24);
            const std::vector<int> c (chords);
            for (size_t i = 0; i < x.size(); ++i)
            {
                const double t = (double) i / 44100.0;
                const int chord = c[(size_t) (t / 2.0) % c.size()];
                const int root = std::abs (chord);
                for (int step : { 0, chord < 0 ? 3 : 4, 7 })
                    for (int h = 1; h <= 3; ++h)
                        x[i] += (float) (0.1 / h * std::sin (pi2 * t * h * 440.0 * std::exp2 ((root + step - 69) / 12.0)));
            }
            juce::ignoreUnused (minorFirst);
            TrackAnalyzer a (44100.0);
            a.process (x.data(), x.data(), (int) x.size());
            return a.finish().key;
        };
        expectEquals (keyText (keyOf ({ 60, 65, 67, 60 }, false)), juce::String ("8B C"));
        expectEquals (keyText (keyOf ({ -57, -62, -64, -57 }, true)), juce::String ("8A Am"));
        expectEquals (keyText (keyOf ({ 62, 67, 69, 62 }, false)), juce::String ("10B D"));
        expectEquals (keyText (18), juce::String ("11A F#m"));
        expectEquals (keyText (3), juce::String ("5B Eb"));
    }
};

struct DjFunctionTests : juce::UnitTest
{
    DjFunctionTests() : UnitTest ("DJ-Funktionen") {}

    static void press (Rig& r, const juce::String& id) { r.c (id).set (1.0); r.c (id).set (0.0); r.run (128, 128); }

    void runTest() override
    {
        beginTest ("Pitch und Pitch Bend");
        {
            Rig r;
            auto& d = r.engine->deck (0);
            d.setTrack (gridTrack (120.0));
            r.run (128);
            r.c ("deck.1.pitch").set (0.5);         // +4 %
            r.c ("deck.1.play").set (1.0);
            r.run (4800);
            const double a = d.getPosition().frame;
            r.run (48000);
            expectWithinAbsoluteError (d.getPosition().frame - a, 48000.0 * 1.04, 2.0);
            auto x = r.run (48000);
            expectWithinAbsoluteError (toDb (level (x[0], 1040.0, 48000.0) / 0.3), 0.0, 0.2);
            r.c ("deck.1.range").set (2.0);         // 16 %: Tempo bleibt, Regler wandert
            r.run (480);
            expectWithinAbsoluteError (r.c ("deck.1.pitch").get(), 0.25, 1.0e-9);
            r.c ("deck.1.bend.up").set (1.0);
            r.run (4800);
            const double b = d.getPosition().frame;
            r.run (48000);
            expectWithinAbsoluteError (d.getPosition().frame - b, 48000.0 * 1.04 * 1.04, 3.0);
        }

        beginTest ("Key Lock haelt die Tonhoehe");
        for (double pitch : { -1.0, 1.0 })
        {
            Rig r;
            r.engine->deck (0).setTrack (gridTrack (120.0));
            r.run (128);
            r.c ("deck.1.keylock").set (1.0);
            r.c ("deck.1.pitch").set (pitch);
            r.c ("deck.1.play").set (1.0);
            r.run (48000);
            const double a = r.engine->deck (0).getPosition().frame;
            const auto x = r.run (96000);
            expectWithinAbsoluteError (r.engine->deck (0).getPosition().frame - a, 96000.0 * (1.0 + 0.08 * pitch), 3.0);
            // Frequenz aus dem Phasenfortschritt zwischen kurzen Fenstern; Pegel je Fenster
            double previous = 0.0, cents = 0.0, lowest = 1.0;
            for (int w = 0; w < 19; ++w)
            {
                double s = 0.0, c = 0.0;
                for (int i = 0; i < 4800; ++i) { const double v = x[0][(size_t) (w * 4800 + i)]; s += v * std::sin (pi2 * i / 48.0); c += v * std::cos (pi2 * i / 48.0); }
                const double phase = std::atan2 (c, s);
                if (w > 0) cents = std::max (cents, std::abs (1200.0 * std::log2 (1.0 + std::remainder (phase - previous, pi2) / (pi2 * 0.1) / 1000.0)));
                previous = phase;
                lowest = std::min (lowest, 2.0 * std::hypot (s, c) / 4800.0 / 0.3);
            }
            const double direct = toDb (level (x[0], 1000.0 * (1.0 + 0.08 * pitch), 48000.0) / 0.3);
            logMessage ("  Pitch " + juce::String (pitch * 8.0) + " %: Verstimmung hoechstens " + juce::String (cents, 2) + " Cent, Pegel mindestens " + juce::String (toDb (lowest), 2) + " dB, unkorrigierter Ton " + juce::String (direct, 1) + " dB");
            expect (cents < 3.0 && toDb (lowest) > -1.0 && direct < -40.0);
        }

        beginTest ("Key Lock bleibt zeitlich deckungsgleich");
        {
            // Klicks alle 0,5 s im Track; bei +8 % müssen sie im Ausgang an derselben Stelle liegen wie ohne Key Lock.
            const auto clicks = [] (bool lock)
            {
                Rig r;
                auto t = makeTrack (48000.0, 20.0, [] (double time) { const double p = std::fmod (time, 0.5); return (float) (0.7 * std::exp (-p * 60.0) * std::sin (pi2 * 700.0 * p)); });
                t->meta.bpm = 120.0;
                r.engine->deck (0).setTrack (t);
                r.run (128);
                r.c ("deck.1.keylock").set (lock ? 1.0 : 0.0);
                r.c ("deck.1.pitch").set (1.0);
                r.c ("deck.1.play").set (1.0);
                r.run (96000);
                return r.run (48000)[0];
            };
            const auto a = clicks (false), b = clicks (true);
            const auto envelope = [] (const std::vector<float>& x) { std::vector<double> e (x.size() / 48); for (size_t i = 0; i < e.size(); ++i) for (size_t k = 0; k < 48; ++k) e[i] += std::abs (x[i * 48 + k]); return e; };
            const auto ea = envelope (a), eb = envelope (b);
            int best = 0; double bestSum = 0.0;
            for (int lag = -100; lag <= 100; ++lag)
            {
                double s = 0.0;
                for (int i = 100; i < 900; ++i) s += ea[(size_t) i] * eb[(size_t) (i + lag)];
                if (s > bestSum) { bestSum = s; best = lag; }
            }
            logMessage ("  Versatz Key Lock gegen direkt: " + juce::String (best) + " ms");
            expect (std::abs (best) <= 5);
        }

        beginTest ("Hot Cues, Quantize und Beat Jump");
        {
            Rig r;
            auto& d = r.engine->deck (0);
            auto t = gridTrack (120.0);             // Beat = 24000 Frames
            d.setTrack (t);
            r.run (128);
            r.c ("deck.1.quantize").set (1.0);
            d.seek (24500.0);
            r.run (128);
            press (r, "deck.1.hotcue.1");
            expectWithinAbsoluteError (t->meta.hotCues[0].load(), 0.5, 1.0e-9);
            expect (t->meta.revision.load() > 0);
            d.seek (240000.0 + 5000.0);
            r.c ("deck.1.play").set (1.0);
            r.run (128, 128);
            const double phase = std::fmod (d.getPosition().frame, 24000.0);
            press (r, "deck.1.hotcue.1");           // Sprung behaelt die Phase
            expectWithinAbsoluteError (d.getPosition().frame, 24000.0 + phase + 128.0, 1.0);
            const double a = d.getPosition().frame;
            press (r, "deck.1.jump.forward");       // 4 Beats
            expectWithinAbsoluteError (d.getPosition().frame, a + 96000.0 + 128.0, 1.0);
            r.c ("deck.1.loop.size").set (5.0);     // Takttasten haengen nicht an der Loop-Laenge
            press (r, "deck.1.bar.back");
            expectWithinAbsoluteError (d.getPosition().frame, a + 2.0 * 128.0, 1.0);
            press (r, "deck.1.bar.forward");
            expectWithinAbsoluteError (d.getPosition().frame, a + 96000.0 + 3.0 * 128.0, 1.0);
            r.c ("deck.1.loop.size").set (7.0);
            r.c ("deck.1.play").set (0.0); r.run (128);
            r.c ("deck.1.hotcue.1").set (1.0); r.run (4800);
            expect (d.getPosition().frame > 28000.0 && ! r.c ("deck.1.play").isOn(), "Halten spielt vor");
            r.c ("deck.1.hotcue.1").set (0.0); r.run (128);
            expectWithinAbsoluteError (d.getPosition().frame, 24000.0, 1.0e-6);
        }

        beginTest ("Loops, Halbieren, Loop Roll, Slip");
        {
            Rig r;
            auto& d = r.engine->deck (0);
            d.setTrack (gridTrack (120.0));
            r.run (128);
            r.c ("deck.1.quantize").set (1.0);
            d.seek (48000.0);
            r.c ("deck.1.loop.size").set (5.0);     // 1 Beat
            r.c ("deck.1.play").set (1.0);
            r.run (128, 128);
            r.c ("deck.1.loop.active").set (1.0);
            r.run (24000 * 10, 128);                // 10 Runden
            expectWithinAbsoluteError (d.getPosition().frame, 48128.0, 1.0);
            press (r, "deck.1.loop.half");
            expectWithinAbsoluteError (d.getPosition().loopEnd - d.getPosition().loopStart, 12000.0, 0.01);
            r.c ("deck.1.loop.active").set (0.0);
            r.run (24000, 128);
            expect (d.getPosition().frame > 70000.0);

            // Loop Roll: nach dem Loslassen dort, wo der Track ohne Roll wäre
            const double before = d.getPosition().frame;
            r.c ("deck.1.loop.roll").set (1.0);
            r.run (12800, 128);
            expect (d.getPosition().frame < before + 12000.0, "Roll wiederholt");
            r.c ("deck.1.loop.roll").set (0.0);
            r.run (1280, 128);
            expectWithinAbsoluteError (d.getPosition().frame, before + 14080.0, 1.0);

            r.c ("deck.1.slip").set (1.0);
            const double slipStart = d.getPosition().frame;
            r.c ("deck.1.loop.active").set (1.0);
            r.run (12800, 128);
            r.c ("deck.1.loop.active").set (0.0);
            r.run (1280, 128);
            expectWithinAbsoluteError (d.getPosition().frame, slipStart + 14080.0, 1.0);

            // Manueller Loop
            r.c ("deck.1.slip").set (0.0);
            r.c ("deck.1.quantize").set (0.0);
            d.seek (480000.0); r.run (128, 128);
            press (r, "deck.1.loop.in");
            const double in = d.getPosition().loopStart;
            r.run (6400, 128);
            press (r, "deck.1.loop.out");
            const double length = d.getPosition().loopEnd - in;
            r.run (48000, 128);
            expect (length > 6400.0 && length < 6700.0 && d.getPosition().frame >= in && d.getPosition().frame <= in + length);
        }

        beginTest ("Beat-Sync gleicht Tempo und Phase an und haelt sie");
        for (const auto& [bpmA, bpmB, expected] : { std::tuple { 128.0, 124.0, 128.0 }, { 174.0, 87.5, 87.0 }, { 100.0, 104.0, 100.0 } })
        {
            Rig r;
            auto &a = r.engine->deck (0), &b = r.engine->deck (1);
            a.setTrack (gridTrack (bpmA, 0.123));
            b.setTrack (gridTrack (bpmB, 0.377, 60.0, 44100.0));
            r.run (128);
            r.c ("deck.1.play").set (1.0);
            r.run (30000, 128);
            r.c ("deck.2.sync").set (1.0);
            r.c ("deck.2.play").set (1.0);
            r.run (12800, 128);
            const auto phaseError = [&]
            {
                const auto pa = a.getPosition(), pb = b.getPosition();
                const double beatA = (pa.frame / 48000.0 - 0.123) * bpmA / 60.0 * (bpmA > 150.0 ? 0.5 : 1.0), beatB = (pb.frame / 44100.0 - 0.377) * bpmB / 60.0;
                return std::remainder (beatA - beatB, 1.0) * 60.0 / expected * 1000.0;
            };
            expectWithinAbsoluteError (b.getPosition().tempo * bpmB, expected, 1.0e-6);
            const double early = phaseError();
            r.c ("deck.1.pitch").set (0.3);         // Master wird schneller, Folger zieht mit
            r.run (48000 * 8, 128);
            const double late = phaseError();
            logMessage ("  " + juce::String (bpmB) + " an " + juce::String (bpmA) + " BPM: Versatz " + juce::String (early, 3) + " ms, nach Tempowechsel " + juce::String (late, 3) + " ms");
            expect (std::abs (early) < 1.0 && std::abs (late) < 1.0);
            expectWithinAbsoluteError (b.getPosition().tempo * bpmB, expected * (1.0 + 0.3 * 0.08), 1.0e-6);

            // Sync aus: Tempo bleibt stehen
            r.c ("deck.2.sync").set (0.0);
            r.run (4800, 128);
            expectWithinAbsoluteError (b.getPosition().tempo * bpmB, expected * (1.0 + 0.3 * 0.08), 0.2);
        }

        beginTest ("Scratchen folgt der Hand, Slip kehrt zurueck");
        {
            Rig r;
            auto& d = r.engine->deck (0);
            d.setTrack (gridTrack (120.0));
            r.run (128);
            d.seek (100000.0);
            r.run (128);
            d.beginScratch (100000.0);
            r.run (128);
            d.scratchTo (90000.0);
            const auto x = r.run (9600, 128);
            expectWithinAbsoluteError (d.getPosition().frame, 90000.0, 20.0);
            expect (peakOf (x[0]) > 0.1, "Scratch ist hoerbar");
            expect (peakOf (r.run (4800, 128)[0], 2400) < 0.01, "stehende Platte ist still");
            d.endScratch();
            r.run (128);
            expect (! d.isRunning());
        }

        beginTest ("Alles gleichzeitig: gueltige Ausgabe, keine Allokation");
        {
            forbiddenAllocations = 0;
            Rig r;
            for (int i = 0; i < 2; ++i) r.engine->deck (i).setTrack (gridTrack (120.0 + i * 5.0, 0.1, 30.0, 44100.0));
            r.run (128);
            juce::Random random (3);
            juce::StringArray ids;
            for (auto& c : r.registry.all())
                if (c->isImplemented() && ! c->spec.id.contains ("master") && ! c->spec.id.contains ("limiter")) ids.add (c->spec.id);
            float highest = 0.0f;
            bool finite = true;
            for (int i = 0; i < 6000; ++i)
            {
                auto& c = r.c (ids[random.nextInt (ids.size())]);
                c.set (c.spec.min + random.nextDouble() * (c.spec.max - c.spec.min));
                if (i % 40 == 0) r.engine->deck (random.nextInt (2)).seek (random.nextInt (1200000));
                if (i % 50 == 0) { auto& d = r.engine->deck (random.nextInt (2)); d.beginScratch (random.nextInt (1200000)); d.scratchTo (random.nextInt (1200000)); }
                if (i % 50 == 20) { r.engine->deck (0).endScratch(); r.engine->deck (1).endScratch(); }
                for (auto& ch : r.run (1 + random.nextInt (300), 300))
                    for (float v : ch) { finite = finite && std::isfinite (v); highest = std::max (highest, std::abs (v)); }
            }
            logMessage ("  hoechster Pegel " + juce::String (highest, 3));
            expect (finite && highest <= 1.0f);
            expectEquals (forbiddenAllocations.load(), 0);
        }
    }
};

struct EffectTests : juce::UnitTest
{
    EffectTests() : UnitTest ("EffectsEngine") {}

    void runTest() override
    {
        beginTest ("Jeder Effekt veraendert das Signal, bleibt stabil und schaltet sauber ab");
        for (int type = 0; type < 8; ++type)
        {
            const auto render = [type] (bool on)
            {
                Rig r;
                auto t = std::make_shared<Track> (juce::File::getCurrentWorkingDirectory().getChildFile ("b.wav"), 48000.0, 0);
                const auto x = beatSignal (48000.0, 12.0, 120.0, 0.0);
                t->append (x.data(), x.data(), (int) x.size());
                t->finish();
                t->meta.bpm = 120.0;
                r.engine->deck (0).setTrack (t);
                r.run (128);
                r.c ("fx.1.type").set (type);
                r.c ("fx.1.deck.1").set (1.0);
                r.c ("fx.1.mix").set (0.5);
                r.c ("deck.1.play").set (1.0);
                r.run (48000, 128);
                r.c ("fx.1.on").set (on ? 1.0 : 0.0);
                auto during = r.run (96000, 128)[0];
                r.c ("fx.1.on").set (0.0);
                r.run (48000 * 7, 128);
                auto after = r.run (24000, 128)[0];
                return std::pair { during, after };
            };
            const auto [dry, dryAfter] = render (false);
            const auto [wet, wetAfter] = render (true);
            double change = 0.0, rest = 0.0;
            for (size_t i = 0; i < dry.size(); ++i) change = std::max (change, (double) std::abs (dry[i] - wet[i]));
            for (size_t i = 0; i < dryAfter.size(); ++i) rest = std::max (rest, (double) std::abs (dryAfter[i] - wetAfter[i]));
            logMessage ("  " + effectNames()[type] + ": Aenderung " + juce::String (change, 3) + ", Spitze " + juce::String (peakOf (wet), 3) + ", Rest 7 s nach dem Abschalten " + juce::String (rest, 6));
            expect (change > 0.02 && peakOf (wet) <= 1.0);
            expect (rest < 0.001);
        }

        beginTest ("Delay liegt im Takt");
        {
            FxProcessor fx;
            fx.prepare (48000.0);
            FxProcessor::Settings s; s.type = 0; s.on = true; s.mix = 0.5f; s.p = { 0.6f, 0.5f, 0.5f };    // 1 Beat
            std::vector<float> out;
            for (int b = 0; b < 600; ++b)
            {
                float l[128] {}, r[128] {};
                if (b == 40) l[0] = r[0] = 1.0f;
                fx.process (l, r, 128, s, { 120.0, 0.0, false });
                out.insert (out.end(), l, l + 128);
            }
            const auto from = out.begin() + 40 * 128 + 1000;
            const auto peak = std::max_element (from, out.begin() + 40 * 128 + 40000) - (out.begin() + 40 * 128);
            expect (std::abs ((int) peak - 24000) <= 3, "Echo nach " + juce::String ((int) peak) + " Samples");
        }

        beginTest ("Rechenzeit: vier Decks mit Key Lock, Sync und Effekten");
        // Derselbe Ablauf mehrfach; das Minimum je Block blendet Unterbrechungen durch Windows aus.
        std::vector<double> best (7500, 1.0e9);
        for (int pass = 0; pass < 3; ++pass)
        {
            Rig r;
            for (int i = 0; i < 4; ++i) r.engine->deck (i).setTrack (gridTrack (120.0 + 3.0 * i, 0.0, 40.0, 44100.0));
            r.run (128);
            for (int d = 0; d < 4; ++d)
            {
                for (auto* id : { "play", "keylock", "sync" })
                    if (d > 0 || juce::String (id) != "sync") r.c (deckId (d, id)).set (1.0);
                for (int u = 0; u < 2; ++u) r.c (fxId (u, "deck." + juce::String (d + 1))).set (1.0);
            }
            for (auto* id : { "fx.1.on", "fx.2.on" }) r.c (id).set (1.0);
            r.c ("deck.1.pitch").set (0.5);
            r.c ("fx.1.type").set (2.0);
            for (auto& b : best)
            {
                float data[4][64]; float* out[] { data[0], data[1], data[2], data[3] };
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                r.engine->process (out, 4, 64);
                b = std::min (b, juce::Time::getMillisecondCounterHiRes() - t0);
            }
        }
        const double total = std::accumulate (best.begin(), best.end(), 0.0);
        std::sort (best.begin(), best.end());
        logMessage ("  64er Puffer (1,33 ms): Mittel " + juce::String (total / 7500.0, 3) + " ms, 99 % unter " + juce::String (best[7425], 3) + " ms, laengster Block " + juce::String (best.back(), 3) + " ms");
       #if ! JUCE_DEBUG
        expect (total < 5000.0);
       #endif
    }
};

static AnalyzerTests analyzerTests;
static DjFunctionTests djFunctionTests;
static EffectTests effectTests;

#include "DeviceTest.h"

int runAnalyzeTool (const juce::StringArray& files)
{
    for (auto& f : files)
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (f);
        const auto error = TrackLoader::decode (file, std::atomic<bool> { false }, [&] (std::shared_ptr<Track>) {});
        std::shared_ptr<Track> track;
        TrackLoader::decode (file, std::atomic<bool> { false }, [&] (auto t) { track = t; });
        if (track == nullptr) { std::printf ("%s: %s\n", f.toRawUTF8(), error.toRawUTF8()); continue; }
        std::printf ("%-60s %8.3f BPM  Beat 1 bei %.3f s  %-7s %.0f s in %.0f ms\n", file.getFileName().toRawUTF8(), track->meta.bpm.load(), track->meta.firstBeat.load(),
                     keyText (track->meta.key).toRawUTF8(), track->lengthSeconds(), (juce::Time::getMillisecondCounterHiRes() - t0) / 2.0);
    }
    return 0;
}
