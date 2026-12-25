#include "audio/AudioDecoder.h"
#include "Rig.h"
#include "audio/TrackLoader.h"
#include "core/ControlCatalog.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <cstdlib>
#include <new>
#include <thread>

// Meldet jede Speicheranforderung, die während process() auf dem Testthread passiert.
thread_local bool forbidAllocation = false;
std::atomic<int> forbiddenAllocations { 0 };

void* operator new (std::size_t size)
{
    if (forbidAllocation) ++forbiddenAllocations;
    if (auto* p = std::malloc (size)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { if (forbidAllocation && p != nullptr) ++forbiddenAllocations; std::free (p); }
void operator delete (void* p, std::size_t) noexcept { ::operator delete (p); }

using namespace dj;
using namespace testing;

namespace
{
/** Kodiert mit den Windows-Encodern eine echte MP3- oder M4A-Testdatei. */
bool encodeWithMediaFoundation (const juce::File& file, const GUID& format, double seconds, float freq)
{
    using Microsoft::WRL::ComPtr;
    MediaFoundationScope scope;
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFMediaType> in, out;
    DWORD stream = 0;
    constexpr UINT32 rate = 44100;
    if (FAILED (MFCreateSinkWriterFromURL (file.getFullPathName().toWideCharPointer(), nullptr, nullptr, &writer))) return false;
    MFCreateMediaType (&out);
    out->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    out->SetGUID (MF_MT_SUBTYPE, format);
    out->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    out->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
    out->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
    if (format == MFAudioFormat_AAC) out->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (FAILED (writer->AddStream (out.Get(), &stream))) return false;
    MFCreateMediaType (&in);
    in->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    in->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
    in->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    in->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
    in->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    in->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    in->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 4);
    if (FAILED (writer->SetInputMediaType (stream, in.Get(), nullptr)) || FAILED (writer->BeginWriting())) return false;
    for (int block = 0; block < (int) (seconds * 10); ++block)
    {
        constexpr DWORD frames = rate / 10;
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE* data = nullptr;
        MFCreateMemoryBuffer (frames * 4, &buffer);
        buffer->Lock (&data, nullptr, nullptr);
        for (DWORD i = 0; i < frames; ++i)
        {
            const auto v = (short) (16000.0 * std::sin (pi2 * freq * (double) ((DWORD) block * frames + i) / rate));
            reinterpret_cast<short*> (data)[i * 2] = v;
            reinterpret_cast<short*> (data)[i * 2 + 1] = v;
        }
        buffer->Unlock();
        buffer->SetCurrentLength (frames * 4);
        MFCreateSample (&sample);
        sample->AddBuffer (buffer.Get());
        sample->SetSampleTime (block * 1000000ll);
        sample->SetSampleDuration (1000000ll);
        if (FAILED (writer->WriteSample (stream, sample.Get()))) return false;
    }
    return SUCCEEDED (writer->Finalize());
}
}

struct DeckTests : juce::UnitTest
{
    DeckTests() : UnitTest ("DeckEngine") {}

    void runTest() override
    {
        const auto sine = [] (double t) { return 0.5f * (float) std::sin (pi2 * 1000.0 * t); };

        beginTest ("Abtastratenwandlung 44,1 -> 48 kHz ist sauber");
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            const dsp::SincTables tables;
            ControlRegistry r;
            registerAllControls (r);
            DeckEngine d (r, 0, tables);
            d.prepare (48000.0);
            d.setTrack (makeTrack (rate, 2.0, sine));
            std::vector<float> l (128), rr (128), all;
            const auto step = [&] { d.beginBlock(); d.follow (nullptr); d.render (l.data(), rr.data(), 128); };
            step();
            r.get ("deck.1.play").set (1.0);
            for (int i = 0; i < 480; ++i) { step(); all.insert (all.end(), l.begin(), l.end()); }

            // Referenzsinus anpassen und Rest messen
            double s = 0, c = 0;
            const size_t start = 4800, n = 48000;
            for (size_t i = 0; i < n; ++i) { s += all[start + i] * std::sin (pi2 * i / 48.0); c += all[start + i] * std::cos (pi2 * i / 48.0); }
            s *= 2.0 / n; c *= 2.0 / n;
            double residual = 0;
            for (size_t i = 0; i < n; ++i) { const double e = all[start + i] - s * std::sin (pi2 * i / 48.0) - c * std::cos (pi2 * i / 48.0); residual += e * e; }
            const double thd = toDb (std::sqrt (2.0 * residual / n) / 0.5);
            logMessage ("  " + juce::String (rate) + " Hz: Pegel " + juce::String (toDb (std::hypot (s, c) / 0.5), 3) + " dB, Fehler " + juce::String (thd, 1) + " dB");
            expect (std::abs (toDb (std::hypot (s, c) / 0.5)) < 0.05 && thd < -80.0);
        }

        beginTest ("Cue-Verhalten");
        Rig rig;
        auto& deck = rig.engine->deck (0);
        auto& play = rig.c ("deck.1.play");
        auto& cue = rig.c ("deck.1.cue");
        play.set (1.0);
        rig.run (480);
        expect (! play.isOn(), "Play ohne Track muss zurueckspringen");

        deck.setTrack (makeTrack (48000.0, 3.0, sine));
        rig.run (480);
        deck.seek (24000.0);
        rig.run (480);
        cue.set (1.0); rig.run (4800);
        expect (deck.getPosition().frame > 28000.0 && ! play.isOn(), "Setzen und halten spielt sofort");
        cue.set (0.0); rig.run (480);
        expectEquals (deck.getPosition().cueFrame, 24000.0);
        expectEquals (deck.getPosition().frame, 24000.0);

        play.set (1.0); rig.run (4800);
        expectWithinAbsoluteError (deck.getPosition().frame, 28800.0, 1.0);
        cue.set (1.0); cue.set (0.0);       // Druck kürzer als ein Audioblock
        rig.run (480);
        expect (! play.isOn());
        expectEquals (deck.getPosition().frame, 24000.0);

        cue.set (1.0); rig.run (4800);
        expect (deck.getPosition().frame > 28000.0, "Halten spielt vor");
        cue.set (0.0); rig.run (480);
        expectEquals (deck.getPosition().frame, 24000.0);

        cue.set (1.0); rig.run (480); play.set (1.0); rig.run (480); cue.set (0.0); rig.run (4800);
        expect (play.isOn() && deck.getPosition().frame > 28000.0, "Play waehrend Vorhoeren laeuft weiter");

        beginTest ("Trackende stoppt, Play startet neu vom Cue");
        rig.run (48000 * 3);
        expect (! play.isOn());
        expectEquals (deck.getPosition().frame, 144000.0);
        play.set (1.0); rig.run (480);
        expectWithinAbsoluteError (deck.getPosition().frame, 24480.0, 1.0);

        beginTest ("Stoppen und Springen erzeugen keine Knackser");
        const auto maxStep = [] (const std::vector<float>& x) { float m = 0; for (size_t i = 1; i < x.size(); ++i) m = std::max (m, std::abs (x[i] - x[i - 1])); return m; };
        Rig low;
        low.engine->deck (0).setTrack (makeTrack (48000.0, 3.0, [] (double t) { return 0.5f * (float) std::sin (pi2 * 50.0 * t); }));
        low.c ("deck.1.play").set (1.0);
        low.run (480);
        low.c ("deck.1.play").set (1.0);
        low.run (9600);
        auto a = low.run (480 + 113);       // endet auf beliebiger Phase
        low.engine->deck (0).seek (100000.0);
        auto b = low.run (2400);
        low.c ("deck.1.play").set (0.0);
        auto c = low.run (2400);
        auto joined = a[0];
        joined.insert (joined.end(), b[0].begin(), b[0].end());
        joined.insert (joined.end(), c[0].begin(), c[0].end());
        logMessage ("  groesster Sprung zwischen Samples: " + juce::String (maxStep (joined), 4));
        expect (maxStep (joined) < 0.03f);
        expect (peakOf (c[0], 1200) < 1.0e-4);
    }
};

struct MixerTests : juce::UnitTest
{
    MixerTests() : UnitTest ("MixerEngine") {}

    static double throughMixer (double freq, const std::function<void (Rig&)>& setup)
    {
        Rig rig;
        setup (rig);
        rig.engine->deck (0).setTrack (makeTrack (48000.0, 2.0, [freq] (double t) { return 0.25f * (float) std::sin (pi2 * freq * t); }));
        rig.run (480);
        rig.c ("deck.1.play").set (1.0);
        return toDb (level (rig.run (72000)[0], freq, 48000.0, 24000) / 0.25);
    }

    void runTest() override
    {
        beginTest ("Neutral ist der Frequenzgang flach");
        for (double f : { 40.0, 100.0, 250.0, 600.0, 1000.0, 2500.0, 6000.0, 15000.0 })
            expectWithinAbsoluteError (throughMixer (f, [] (Rig&) {}), 0.0, 0.1, juce::String (f) + " Hz");

        beginTest ("EQ, Kill, Gain, Filter");
        const auto with = [] (const char* id, double v) { return [id, v] (Rig& r) { r.c (id).set (v); }; };
        expect (throughMixer (60.0, with ("mixer.ch.1.kill.low", 1)) < -40.0);
        expect (throughMixer (800.0, with ("mixer.ch.1.kill.mid", 1)) < -30.0);
        expect (throughMixer (12000.0, with ("mixer.ch.1.kill.high", 1)) < -40.0);
        expect (throughMixer (12000.0, with ("mixer.ch.1.kill.low", 1)) > -0.2);
        expectWithinAbsoluteError (throughMixer (50.0, with ("mixer.ch.1.eq.low", 1.0)), 6.0, 0.3);
        expectWithinAbsoluteError (throughMixer (1000.0, with ("mixer.ch.1.gain", -0.5)), -6.0, 0.1);
        expect (throughMixer (8000.0, with ("mixer.ch.1.filter", -0.7)) < -35.0);
        expect (throughMixer (60.0, with ("mixer.ch.1.filter", 0.7)) < -35.0);
        expect (throughMixer (60.0, with ("mixer.ch.1.filter", -0.7)) > -1.0);

        beginTest ("Fader, Crossfader, Master");
        expect (throughMixer (1000.0, with ("mixer.ch.1.fader", 0.0)) < -90.0);
        expect (throughMixer (1000.0, with ("mixer.crossfader", 1.0)) < -90.0);
        expectWithinAbsoluteError (throughMixer (1000.0, with ("mixer.crossfader", -1.0)), 0.0, 0.1);
        expectWithinAbsoluteError (throughMixer (1000.0, [] (Rig& r) { r.c ("mixer.crossfader.curve").set (0.0); }), -3.01, 0.1);
        expectWithinAbsoluteError (throughMixer (1000.0, with ("mixer.master", 0.4)), -12.04, 0.1);

        beginTest ("Kopfhoerer-Cue ist unabhaengig vom Master");
        Rig rig;
        rig.engine->deck (0).setTrack (makeTrack (48000.0, 9.0, [] (double t) { return 0.25f * (float) std::sin (pi2 * 1000.0 * t); }));
        rig.engine->deck (1).setTrack (makeTrack (48000.0, 9.0, [] (double t) { return 0.25f * (float) std::sin (pi2 * 3000.0 * t); }));
        rig.run (480);
        rig.c ("deck.1.play").set (1.0);
        rig.c ("deck.2.play").set (1.0);
        rig.c ("mixer.phones").set (0.7);
        rig.c ("mixer.ch.2.cue").set (1.0);
        rig.c ("mixer.ch.2.fader").set (0.0);
        auto out = rig.run (72000);
        expect (level (out[0], 1000.0, 48000.0, 24000) > 0.24);
        expect (level (out[0], 3000.0, 48000.0, 24000) < 1.0e-4, "Deck B nicht auf dem Master");
        expect (level (out[2], 3000.0, 48000.0, 24000) > 0.24, "Deck B im Kopfhoerer trotz geschlossenem Fader");
        expect (level (out[2], 1000.0, 48000.0, 24000) < 1.0e-4);
        rig.c ("mixer.cuemix").set (1.0);
        out = rig.run (72000);
        expect (level (out[2], 1000.0, 48000.0, 24000) > 0.24 && level (out[2], 3000.0, 48000.0, 24000) < 1.0e-4);

        beginTest ("Vier Decks: Crossfader-Seiten, Booth, External Mixing");
        {
            Rig four;
            const double tones[] { 500.0, 1100.0, 2300.0, 4100.0 };
            for (int d = 0; d < 4; ++d)
                four.engine->deck (d).setTrack (makeTrack (48000.0, 20.0, [f = tones[d]] (double t) { return 0.2f * (float) std::sin (pi2 * f * t); }));
            four.engine->setRouting ({ 0, 1, 2 });
            const auto run8 = [&four] (int n)
            {
                std::array<std::vector<float>, 8> o;
                for (auto& x : o) x.resize ((size_t) n);
                for (int pos = 0; pos < n; pos += 480)
                {
                    float* ptr[8];
                    for (size_t ch = 0; ch < 8; ++ch) ptr[ch] = o[ch].data() + pos;
                    forbidAllocation = true;
                    four.engine->process (ptr, 8, 480);
                    forbidAllocation = false;
                }
                return o;
            };
            const auto has = [&] (const std::vector<float>& x, std::array<bool, 4> wanted, const juce::String& what)
            {
                for (size_t d = 0; d < 4; ++d)
                {
                    const double v = level (x, tones[d], 48000.0, 24000);
                    expect (wanted[d] ? v > 0.19 && v < 0.21 : v < 2.0e-4, what + ", Deck " + juce::String ((int) d + 1) + ": " + juce::String (v, 5));
                }
            };
            run8 (480);
            for (int d = 0; d < 4; ++d) four.c (deckId (d, "play")).set (1.0);
            four.c ("mixer.limiter").set (0.0);
            has (run8 (72000)[0], { true, true, true, true }, "Mitte");
            four.c ("mixer.crossfader").set (-1.0);
            has (run8 (72000)[0], { true, false, true, false }, "links");
            four.c ("mixer.ch.4.xfader").set (1.0);
            four.c ("mixer.ch.3.xfader").set (2.0);
            has (run8 (72000)[0], { true, false, false, true }, "Kanal D ohne Crossfader, C rechts");
            four.c ("mixer.master").set (0.0);
            four.c ("mixer.ch.2.cue").set (1.0);
            four.c ("mixer.phones").set (0.7);
            auto o = run8 (72000);
            has (o[0], { false, false, false, false }, "Master zu");
            has (o[4], { true, false, false, true }, "Booth unabhaengig vom Master");
            has (o[2], { false, true, false, false }, "Kopfhoerer");
            has (o[6], { false, false, false, false }, "7/8 frei");

            AudioEngine::Routing external;
            external.external = true;
            external.decks = { 0, 1, 3, 2 };
            four.engine->setRouting (external);
            four.c ("mixer.ch.1.fader").set (0.0);
            four.c ("mixer.ch.2.kill.high").set (1.0);
            o = run8 (72000);
            for (size_t ch = 0; ch < 2; ++ch)
            {
                has (o[ch], { true, false, false, false }, "extern A trotz geschlossenem Fader");
                has (o[4 + ch], { false, false, false, true }, "extern D auf 5/6");
                has (o[6 + ch], { false, false, true, false }, "extern C auf 7/8");
            }
            external.decks = { 0, -1, 9, 1 };
            four.engine->setRouting (external);
            o = run8 (72000);
            has (o[2], { false, false, false, true }, "extern D auf 3/4");
            has (o[4], { false, false, false, false }, "nicht vorhandener Ausgang");
            expectEquals (forbiddenAllocations.load(), 0);
        }

        beginTest ("Limiter ueberschreitet die Schwelle nie");
        juce::Random random (42);
        dsp::Limiter limiter;
        limiter.prepare (48000.0);
        float highest = 0.0f;
        for (int i = 0; i < 480000; ++i)
        {
            const float scale = (i / 5000) % 3 == 0 ? 6.0f : 0.4f;
            float l = (random.nextFloat() * 2 - 1) * scale, r = (random.nextFloat() * 2 - 1) * scale;
            limiter.process (l, r, 0.8f, true);
            highest = std::max ({ highest, std::abs (l), std::abs (r) });
        }
        logMessage ("  Schwelle 0.8, hoechster Ausgang " + juce::String (highest, 5));
        expect (highest <= 0.8001f && highest > 0.7f);

        beginTest ("Clipping wird ohne Limiter erkannt, mit Limiter vermieden");
        for (bool on : { false, true })
        {
            Rig loud;
            loud.engine->deck (0).setTrack (makeTrack (48000.0, 2.0, [] (double t) { return 0.9f * (float) std::sin (pi2 * 1000.0 * t); }));
            loud.run (480);
            loud.c ("mixer.limiter").set (on ? 1.0 : 0.0);
            loud.c ("mixer.ch.1.gain").set (1.0);
            loud.c ("deck.1.play").set (1.0);
            const auto x = loud.run (48000);
            expect (peakOf (x[0]) <= 1.0);
            expect (loud.engine->getMixer().clipped.load() != on);
        }
    }
};

struct LoaderTests : juce::UnitTest
{
    LoaderTests() : UnitTest ("AudioDecoder/TrackLoader") {}

    static bool writeWith (juce::AudioFormat& format, const juce::File& file, int bits)
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (bits));
        if (writer == nullptr) return false;
        juce::AudioBuffer<float> b (2, 88200);
        for (int i = 0; i < 88200; ++i)
            for (int ch = 0; ch < 2; ++ch) b.setSample (ch, i, 0.488f * (float) std::sin (pi2 * 440.0 * i / 44100.0));
        return writer->writeFromAudioSampleBuffer (b, 0, 88200);
    }

    void runTest() override
    {
        const auto dir = juce::File::createTempFile (juce::String::fromUTF8 ("djing-ä-audio"));
        dir.createDirectory();
        const std::atomic<bool> go { false };

        beginTest ("Alle geforderten Formate werden dekodiert");
        juce::WavAudioFormat wav; juce::AiffAudioFormat aiff; juce::FlacAudioFormat flac; juce::OggVorbisAudioFormat ogg;
        expect (writeWith (wav, dir.getChildFile ("t.wav"), 24));
        expect (writeWith (aiff, dir.getChildFile ("t.aiff"), 16));
        expect (writeWith (flac, dir.getChildFile ("t.flac"), 16));
        expect (writeWith (ogg, dir.getChildFile ("t.ogg"), 32));
        expect (encodeWithMediaFoundation (dir.getChildFile ("t.m4a"), MFAudioFormat_AAC, 2.0, 440.0f), "AAC-Encoder");
        expect (encodeWithMediaFoundation (dir.getChildFile ("t.mp3"), MFAudioFormat_MP3, 2.0, 440.0f), "MP3-Encoder");
        for (auto* fileName : { "t.wav", "t.aiff", "t.flac", "t.ogg", "t.m4a", "t.mp3" })
        {
            std::shared_ptr<Track> track;
            const auto error = TrackLoader::decode (dir.getChildFile (fileName), go, [&] (auto t) { track = t; });
            expect (error.isEmpty() && track != nullptr && track->isComplete(), juce::String (fileName) + ": " + error);
            if (track == nullptr) continue;
            std::vector<float> x;
            for (std::int64_t i = 0; i < track->framesReady(); ++i) x.push_back (*track->read (1, i));
            logMessage ("  " + juce::String (fileName) + ": " + juce::String (track->lengthSeconds(), 3) + " s, 440 Hz Pegel " + juce::String (level (x, 440.0, 44100.0, 10000), 3));
            expectWithinAbsoluteError (track->lengthSeconds(), 2.0, 0.1, fileName);
            expectWithinAbsoluteError (level (x, 440.0, 44100.0, 10000), 0.488, 0.02, fileName);
            expectWithinAbsoluteError (track->binsReady(), 300, 16, fileName);
        }

        beginTest ("Defekte und fremde Dateien liefern verstaendliche Fehler");
        dir.getChildFile ("kaputt.mp3").replaceWithText ("kein audio");
        dir.getChildFile ("kaputt.flac").replaceWithText ("kein audio");
        dir.getChildFile ("text.txt").replaceWithText ("x");
        for (auto* fileName : { "kaputt.mp3", "kaputt.flac", "text.txt", "fehlt.wav" })
        {
            bool called = false;
            const auto error = TrackLoader::decode (dir.getChildFile (fileName), go, [&] (auto) { called = true; });
            expect (error.isNotEmpty() && ! called, fileName);
        }

        beginTest ("Waechter gegen Speicheranforderungen funktioniert");
        forbiddenAllocations = 0;
        forbidAllocation = true;
        ::operator delete (::operator new (4));
        forbidAllocation = false;
        expectEquals (forbiddenAllocations.load(), 2);

        beginTest ("Laden waehrend der Wiedergabe: kein Speicherzugriff im Audio-Thread, alte Tracks werden frei");
        Rig rig;
        std::vector<std::weak_ptr<Track>> loaded;
        std::atomic<bool> stop { false };
        forbiddenAllocations = 0;
        std::thread audio ([&]
        {
            float data[4][64]; float* out[] { data[0], data[1], data[2], data[3] };
            while (! stop) { forbidAllocation = true; rig.engine->process (out, 4, 64); forbidAllocation = false; }
        });
        for (int i = 0; i < 300; ++i)
        {
            auto t = makeTrack (44100.0, 0.05, [] (double) { return 0.1f; });
            loaded.push_back (t);
            rig.engine->deck (i & 1).setTrack (std::move (t));
            rig.c ("deck.1.play").toggle();
            rig.engine->deck (0).seek (i);
            rig.engine->deck (i & 1).collectGarbage();
            juce::Thread::sleep (1);
        }
        juce::Thread::sleep (50);
        stop = true;
        audio.join();
        for (int d = 0; d < 2; ++d) rig.engine->deck (d).collectGarbage();
        int still = 0;
        for (auto& w : loaded) still += w.expired() ? 0 : 1;
        expect (still <= 2, juce::String (still) + " Tracks noch im Speicher");
        expectEquals (forbiddenAllocations.load(), 0);

        beginTest ("Rechenzeit");
        Rig speed;
        for (int d = 0; d < 2; ++d)
            speed.engine->deck (d).setTrack (makeTrack (44100.0, 12.0, [] (double t) { return 0.3f * (float) std::sin (pi2 * 300.0 * t); }));
        speed.run (64, 64);
        speed.c ("deck.1.play").set (1.0);
        speed.c ("deck.2.play").set (1.0);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        speed.run (480000, 64);
        const double ms = juce::Time::getMillisecondCounterHiRes() - start;
        logMessage ("  10 s Audio, 2 Decks, 64er Puffer: " + juce::String (ms, 1) + " ms (" + juce::String (ms / 100.0, 2) + " % der Echtzeit)");
       #if ! JUCE_DEBUG
        expect (ms < 2000.0);
       #endif
        dir.deleteRecursively();
    }
};

static DeckTests deckTests;
static MixerTests mixerTests;
static LoaderTests loaderTests;
