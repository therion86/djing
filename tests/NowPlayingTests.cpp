#include "Rig.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include "video/NowPlaying.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

using namespace dj;
using Microsoft::WRL::ComPtr;

/** H.264-Video: erst eine Sekunde rot, dann eine Sekunde blau. */
static bool writeVideo (const juce::File& f)
{
    constexpr UINT32 w = 320, h = 240, fps = 30;
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFMediaType> out, in;
    DWORD stream = 0;
    if (FAILED (MFCreateSinkWriterFromURL (f.getFullPathName().toWideCharPointer(), nullptr, nullptr, &writer)))
        return false;
    MFCreateMediaType (&out);
    out->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32 (MF_MT_AVG_BITRATE, 1000000);
    MFCreateMediaType (&in);
    in->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    for (auto* t : { out.Get(), in.Get() })
    {
        t->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize (t, MF_MT_FRAME_SIZE, w, h);
        MFSetAttributeRatio (t, MF_MT_FRAME_RATE, fps, 1);
        MFSetAttributeRatio (t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    if (FAILED (writer->AddStream (out.Get(), &stream)) || FAILED (writer->SetInputMediaType (stream, in.Get(), nullptr)) || FAILED (writer->BeginWriting()))
        return false;
    for (UINT32 i = 0; i < 2 * fps; ++i)
    {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE* data = nullptr;
        MFCreateMemoryBuffer (w * h * 4, &buffer);
        buffer->Lock (&data, nullptr, nullptr);
        std::fill_n (reinterpret_cast<DWORD*> (data), w * h, i < fps ? 0x00ff0000u : 0x000000ffu);
        buffer->Unlock();
        buffer->SetCurrentLength (w * h * 4);
        MFCreateSample (&sample);
        sample->AddBuffer (buffer.Get());
        sample->SetSampleTime ((LONGLONG) i * 10000000 / fps);
        sample->SetSampleDuration (10000000 / fps);
        if (FAILED (writer->WriteSample (stream, sample.Get())))
            return false;
    }
    return SUCCEEDED (writer->Finalize());
}

struct NowPlayingTests : juce::UnitTest
{
    NowPlayingTests() : UnitTest ("Titelanzeige") {}

    static int brightPixels (const juce::Image& i, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                n += i.getPixelAt (x, y).getPerceivedBrightness() > 0.85f ? 1 : 0;
        return n;
    }

    void runTest() override
    {
        beginTest ("Auswahl des hoerbaren Tracks");
        {
            NowPlayingSelector s;
            const auto run = [&s] (double a, double b, double seconds) { int r = -1; for (double t = 0.0; t < seconds; t += 0.1) r = s.update ({ { { a > 0, a }, { b > 0, b } } }, 0.1); return r; };
            expectEquals (run (0, 0, 2), -1);
            expectEquals (run (1, 0, 0.1), 0);
            expectEquals (run (1, 1, 20), 0, "Uebergang: Titel bleibt");
            expectEquals (run (0.5, 1, 1), 0);
            expectEquals (run (0.5, 1, 2), 1, "Neuer Track ueberwiegt");
            expectEquals (run (1, 1, 20), 1);
            expectEquals (run (0, 0, 3), 1, "Kurze Pause blendet nicht aus");
            expectEquals (run (0, 0, 4), -1);
        }

        beginTest ("Titel von Hand festlegen, alle vier Decks");
        for (int d = 0; d < numDecks; ++d)
        {
            const int other = (d + 1) % numDecks;
            NowPlayingSelector s;
            NowPlayingSelector::Decks decks {};
            const auto run = [&] (double seconds) { int r = -1; for (double t = 0.0; t < seconds; t += 0.1) r = s.update (decks, 0.1); return r; };
            decks[(size_t) other] = { true, 1.0 };
            expectEquals (run (1), other);
            decks[(size_t) d] = { true, 0.0 };              // laeuft, noch nicht eingeblendet
            s.pin (d);
            expectEquals (run (0.1), d, "sofort");
            expectEquals (run (60), d, "bleibt auch vor dem Einblenden");
            decks[(size_t) d].level = 0.3;
            expectEquals (run (60), d, "bleibt, obwohl das andere Deck lauter ist");
            decks[(size_t) d].playing = false;
            expectEquals (run (0.5), d, "kurzer Stopp");
            decks[(size_t) d].playing = true;
            expectEquals (run (10), d);
            decks[(size_t) d].playing = false;
            expectEquals (run (3), other, "nach dem Ende uebernimmt die Automatik");
            expectEquals (s.getPinned(), -1);

            decks[(size_t) d] = { true, 0.5 };
            s.pin (d);
            run (1);
            decks[(size_t) d].level = 0.0;                  // laeuft weiter, aber ausgeblendet
            expectEquals (run (2), d);
            expectEquals (run (3), other);
            s.pin (d);
            run (1);
            s.pin (-1);
            decks[(size_t) d].level = 0.5;
            expectEquals (run (5), other, "Freigabe von Hand");
        }

        beginTest ("Gespielt oder nur vorgehoert");
        {
            PlayedDetector p;
            std::int64_t clock = 0;
            const auto run = [&] (bool audible, double seconds) { bool hit = false; for (int i = 0; i < juce::roundToInt (seconds * 5.0); ++i) hit = p.update (audible, 0.2, 30.0, clock += 200) || hit; return hit; };
            expect (! run (false, 600.0), "Vorhoeren zaehlt nicht");
            expect (! run (true, 5.0));                     // Fader kurz offen
            run (false, 120.0);
            const auto begin = clock;
            expect (! run (true, 29.0), "alter Rest zaehlt mit");
            run (false, 2.0);
            expect (run (true, 2.0));
            expect (p.getStart() == begin + 200, "Uhrzeit des echten Einsatzes");
            expect (! run (true, 300.0), "nur einmal");

            ControlRegistry r;
            registerAllControls (r);
            AudioEngine engine (r);
            r.get ("mixer.crossfader.curve").set (0.5);
            for (int d = 0; d < AudioEngine::numDecks; ++d) { r.get (channelId (d, "fader")).set (0.0); r.get (channelId (d, "xfader")).set (d % 2 == 0 ? 0.0 : 2.0); }
            expect (audienceLevel (r, engine, 0) < 0.01);
            r.get (channelId (0, "fader")).set (1.0);
            r.get (channelId (1, "fader")).set (1.0);
            r.get ("mixer.crossfader").set (r.get ("mixer.crossfader").spec.min);
            expect (audienceLevel (r, engine, 0) > 0.9 && audienceLevel (r, engine, 1) < 0.01, "Crossfader");
        }

        const auto dir = juce::File::createTempFile (juce::String::fromUTF8 ("djing #anzeige ä"));
        dir.createDirectory();
        const MediaFoundationScope mf;

        beginTest ("Bild, Text, Hochformat, Ueberblendung");
        {
            const auto picture = dir.getChildFile ("bild.png");
            {
                juce::Image i (juce::Image::RGB, 400, 100, true);
                i.clear ({ 0, 0, 200, 100 }, juce::Colour (0xff006000));
                i.clear ({ 200, 0, 200, 100 }, juce::Colour (0xff000080));
                juce::FileOutputStream out (picture);
                juce::PNGImageFormat().writeImageToStream (i, out);
            }
            OutputRenderer r;
            expect (r.isReady(), "Direct3D nicht verfuegbar");
            if (! r.isReady()) return;
            OutputLook look;
            look.background = picture;
            look.dim = 0.5;
            r.setLook (look);
            expect (r.takeError().isEmpty());
            auto image = r.renderToImage (640, 360);
            expectWithinAbsoluteError ((int) image.getPixelAt (100, 50).getGreen(), 48, 2, "halb abgedunkelt");
            expectWithinAbsoluteError ((int) image.getPixelAt (540, 350).getBlue(), 64, 2, "fuellt bis zum Rand");
            expectEquals (brightPixels (image, image.getBounds()), 0);

            look.fill = false;
            r.setLook (look);
            image = r.renderToImage (640, 360);
            expectEquals ((int) image.getPixelAt (100, 20).getGreen(), 0, "schwarzer Balken");
            expect (image.getPixelAt (100, 180).getGreen() > 40);

            look.fill = true;
            r.setLook (look);
            juce::Image cover (juce::Image::ARGB, 64, 64, true);
            cover.clear (cover.getBounds(), juce::Colours::red);
            r.setText ({ juce::String::fromUTF8 ("Größter Künstler"), "Ein Titel", cover });
            for (int i = 0; i < 20; ++i) r.advance (0.1);
            r.renderToImage (64, 36);
            expect (! r.advance (0.1), "Ruhiges Bild wird staendig neu gezeichnet");
            for (auto [w, h, suffix] : { std::tuple { 1920, 1080, "quer" }, { 1080, 1920, "hoch" } })
            {
                image = r.renderToImage (w, h);
                expect (brightPixels (image, { 0, h / 2, w, h / 2 }) > 2000, "Text unten fehlt");
                expectEquals (brightPixels (image, { 0, 0, w, h / 3 }), 0, "Text oben");
                expectEquals (brightPixels (image, { 0, 0, 20, h }) + brightPixels (image, { w - 20, 0, 20, h }), 0, "Text am Rand abgeschnitten");
                juce::FileOutputStream out (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("titelanzeige-" + juce::String (suffix) + ".png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (image, out);
            }
            look.vertical = 0;
            look.horizontal = 1;
            look.singleLine = true;
            r.setLook (look);
            r.setText ({ juce::String::repeatedString ("Sehr langer Name ", 20), juce::String::repeatedString ("und Titel ", 30), {} });
            for (int i = 0; i < 20; ++i) r.advance (0.1);
            image = r.renderToImage (1080, 1920);
            expect (brightPixels (image, { 0, 0, 1080, 640 }) > 2000, "langer Text fehlt");
            expectEquals (brightPixels (image, { 0, 960, 1080, 960 }), 0);
            r.setText ({});
            for (int i = 0; i < 20; ++i) r.advance (0.1);
            expectEquals (brightPixels (r.renderToImage (640, 360), { 0, 0, 640, 360 }), 0, "Text blendet nicht aus");

            look.background = dir.getChildFile ("gibtsnicht.jpg");
            r.setLook (look);
            expect (r.takeError().isNotEmpty());
        }

        beginTest ("Video laeuft in Dauerschleife, defektes Video wird gemeldet");
        {
            const auto file = dir.getChildFile ("video #1.mp4");
            expect (writeVideo (file), "Testvideo nicht erzeugt");
            OutputRenderer r;
            OutputLook look;
            look.background = file;
            look.dim = 0.0;
            r.setLook (look);
            int changes = 0, frames = 0;
            bool red = false, known = false;
            juce::Array<double> gaps;
            double lastFrame = 0.0;
            const auto start = juce::Time::getMillisecondCounter();
            while (juce::Time::getMillisecondCounter() - start < 8000)
            {
                if (r.advance (0.01))
                {
                    const auto t = juce::Time::getMillisecondCounterHiRes();
                    if (lastFrame > 0.0) gaps.add (t - lastFrame);
                    lastFrame = t;
                    const auto c = r.renderToImage (64, 36).getPixelAt (32, 18);
                    if (c.getRed() > 150 || c.getBlue() > 150)
                    {
                        ++frames;
                        const bool nowRed = c.getRed() > c.getBlue();
                        changes += known && nowRed != red ? 1 : 0;
                        red = nowRed;
                        known = true;
                    }
                }
                juce::Thread::sleep (5);
            }
            gaps.sort();
            logMessage ("  Bildabstand: Median " + juce::String (gaps[gaps.size() / 2], 1) + " ms, die 5 laengsten: " + juce::String (gaps[gaps.size() - 1], 0) + " " + juce::String (gaps[gaps.size() - 2], 0) + " " + juce::String (gaps[gaps.size() - 3], 0) + " " + juce::String (gaps[gaps.size() - 4], 0) + " " + juce::String (gaps[gaps.size() - 5], 0));
            logMessage ("  Videobilder in 8 s: " + juce::String (frames) + ", Farbwechsel: " + juce::String (changes));
            expect (r.takeError().isEmpty());
            expect (frames > 60, "zu wenige Bilder");
            expect (changes >= 5, "keine Schleife");

            // Bildrate ohne das langsame Zurücklesen
            int delivered = 0;
            double inAdvance = 0.0;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            while (juce::Time::getMillisecondCounterHiRes() - t0 < 4000.0)
            {
                const auto t = juce::Time::getMillisecondCounterHiRes();
                delivered += r.advance (0.005) ? 1 : 0;
                inAdvance = juce::jmax (inAdvance, juce::Time::getMillisecondCounterHiRes() - t);
                juce::Thread::sleep (2);
            }
            logMessage ("  Ohne Ruecklesen: " + juce::String (delivered / 4.0, 1) + " Bilder/s, laengster Abruf " + juce::String (inAdvance, 1) + " ms");
            expect (delivered > 100, "Bildrate zu niedrig");

            const auto broken = dir.getChildFile ("kaputt.mp4");
            broken.replaceWithText ("kein Video");
            look.background = broken;
            r.setLook (look);
            juce::String error;
            for (int i = 0; i < 300 && error.isEmpty(); ++i) { r.advance (0.01); error = r.takeError(); juce::Thread::sleep (10); }
            expect (error.contains ("kaputt.mp4"), "Fehler nicht gemeldet");
            expect (! r.hasVideo());
        }
        dir.deleteRecursively();
    }
};

static NowPlayingTests nowPlayingTests;
