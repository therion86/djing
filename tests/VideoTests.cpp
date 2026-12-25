#include "Rig.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include "video/ClipPlayer.h"
#include "video/VideoCompositor.h"
#include "video/VideoSync.h"
#include <set>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

using namespace dj;
using Microsoft::WRL::ComPtr;

/** H.264 mit Ton-freier Bildspur. Jedes Bild trägt seine Nummer als 8 schwarze oder weiße Streifen (Bit 0 links). */
bool writeNumberedVideo (const juce::File& f, int frames, UINT32 w = 640, UINT32 h = 360, UINT32 fps = 30, UINT32 rotation = 0)
{
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFMediaType> out, in;
    DWORD stream = 0;
    if (FAILED (MFCreateSinkWriterFromURL (f.getFullPathName().toWideCharPointer(), nullptr, nullptr, &writer)))
        return false;
    MFCreateMediaType (&out);
    out->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32 (MF_MT_AVG_BITRATE, 4000000);
    if (rotation != 0) out->SetUINT32 (MF_MT_VIDEO_ROTATION, rotation);
    MFCreateMediaType (&in);
    in->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32 (MF_MT_DEFAULT_STRIDE, w * 4);
    for (auto* t : { out.Get(), in.Get() })
    {
        t->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize (t, MF_MT_FRAME_SIZE, w, h);
        MFSetAttributeRatio (t, MF_MT_FRAME_RATE, fps, 1);
        MFSetAttributeRatio (t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    if (FAILED (writer->AddStream (out.Get(), &stream)) || FAILED (writer->SetInputMediaType (stream, in.Get(), nullptr)) || FAILED (writer->BeginWriting()))
        return false;
    for (int i = 0; i < frames; ++i)
    {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE* data = nullptr;
        MFCreateMemoryBuffer (w * h * 4, &buffer);
        buffer->Lock (&data, nullptr, nullptr);
        auto* pixels = reinterpret_cast<DWORD*> (data);
        for (UINT32 x = 0; x < w; ++x) pixels[x] = (i >> (x * 8 / w)) & 1 ? 0x00ffffffu : 0u;
        for (UINT32 y = 1; y < h; ++y) std::copy_n (pixels, w, pixels + (size_t) y * w);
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

/** Liest die Bildnummer aus der Textur zurück; -1 = kein Bild. */
static int frameNumber (Gpu& gpu, const ClipPlayer::Frame& f)
{
    if (f.view == nullptr)
        return -1;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture, staging;
    f.view->GetResource (&resource);
    resource.As (&texture);
    D3D11_TEXTURE2D_DESC d {};
    texture->GetDesc (&d);
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    D3D11_MAPPED_SUBRESOURCE map {};
    if (FAILED (gpu.device->CreateTexture2D (&d, nullptr, &staging)))
        return -1;
    gpu.context->CopyResource (staging.Get(), texture.Get());
    if (FAILED (gpu.context->Map (staging.Get(), 0, D3D11_MAP_READ, 0, &map)))
        return -1;
    int number = 0;
    for (UINT bit = 0; bit < 8; ++bit)
        number |= (static_cast<const std::uint8_t*> (map.pData)[(size_t) (d.Height / 2) * map.RowPitch + (size_t) ((bit * 2 + 1) * d.Width / 16) * 4 + 1] > 128 ? 1 : 0) << bit;
    gpu.context->Unmap (staging.Get(), 0);
    return number;
}

struct ClipPlayerTests : juce::UnitTest
{
    ClipPlayerTests() : UnitTest ("ClipPlayer") {}

    void runTest() override
    {
        const auto dir = juce::File::createTempFile (juce::String::fromUTF8 ("djing #video ü"));
        dir.createDirectory();
        const MediaFoundationScope mf;
        const auto gpu = Gpu::create();
        beginTest ("Grafikgeraet und Testvideo");
        expect (gpu != nullptr);
        if (gpu == nullptr) return;
        logMessage (juce::String ("  Dekodierung: ") + (gpu->manager != nullptr ? "Grafikkarte" : "CPU"));
        const auto file = dir.getChildFile (juce::String::fromUTF8 ("nummern ä.mp4"));
        expect (writeNumberedVideo (file, 240));

        auto forced = std::make_shared<Gpu> (*gpu);
        forced->manager.Reset();
        for (auto& g : { gpu, forced })
        {
            const juce::String mode (g->manager != nullptr ? " (GPU)" : " (CPU)");
            beginTest ("Bild zur Zeit: Start, Spruenge, rueckwaerts, Stillstand" + mode);
            ClipPlayer p (g, file, {});
            const auto waitForFrame = [&] (double t, int expected, int ms = 3000)
            {
                const auto start = juce::Time::getMillisecondCounterHiRes();
                int n = -1;
                while (juce::Time::getMillisecondCounterHiRes() - start < ms && (n = frameNumber (*g, p.frameAt (t))) != expected)
                    juce::Thread::sleep (2);
                expectEquals (n, expected, "bei " + juce::String (t, 3) + " s" + mode);
                return juce::Time::getMillisecondCounterHiRes() - start;
            };
            const double first = waitForFrame (0.0, 0);
            const double jump = waitForFrame (5.02, 150), back = waitForFrame (1.01, 30), end = waitForFrame (7.98, 239);
            logMessage ("  Oeffnen " + juce::String (first, 0) + " ms, Sprung vor " + juce::String (jump, 0) + " ms, zurueck " + juce::String (back, 0) + " ms, ans Ende " + juce::String (end, 0) + " ms");
            expectWithinAbsoluteError (p.getDuration(), 8.0, 0.05);
            const int seeks = p.getSeekCount();
            waitForFrame (4.01, 120);
            juce::Thread::sleep (150);
            expect (frameNumber (*g, p.frameAt (4.01)) == 120 && p.getSeekCount() == seeks + 1, "Stillstand sucht nicht weiter");
            for (int i = 1; i <= 15; ++i)
                waitForFrame (4.01 - i / 30.0, 120 - i, 1000);

            beginTest ("Laufende Wiedergabe in Schleife ohne Luecke, auch schneller" + mode);
            for (double rate : { 1.0, 1.25 })
            {
                ClipPlayer loop (g, file, { 1.0, 3.0, true });
                double t = 1.0;
                for (int i = 0; i < 500 && loop.frameAt (t).view == nullptr; ++i) juce::Thread::sleep (2);
                juce::Thread::sleep (200);
                const auto start = juce::Time::getMillisecondCounterHiRes();
                int late = 0, total = 0, worst = 0;
                while ((t = 1.0 + rate * (juce::Time::getMillisecondCounterHiRes() - start) * 0.001) < 7.5)
                {
                    const int n = frameNumber (*g, loop.frameAt (t));
                    const int expected = 30 + (int) std::floor (std::fmod (t - 1.0, 2.0) * 30.0 + 0.03);
                    const int off = std::abs (n - juce::jmin (89, expected)) % 59;
                    late += off > 1 ? 1 : 0;
                    worst = juce::jmax (worst, off);
                    ++total;
                    juce::Thread::sleep (5);
                }
                logMessage ("  Tempo " + juce::String (rate, 2) + ": " + juce::String (total) + " Abfragen, " + juce::String (late) + " mehr als ein Bild daneben, groesste Abweichung " + juce::String (worst) + ", Spruenge " + juce::String (loop.getSeekCount()));
                expect (total > 200 && late < total / 50 && loop.getSeekCount() <= 1);
            }

            beginTest ("Ohne Schleife ist ausserhalb kein Bild" + mode);
            ClipPlayer once (g, file, { 0.0, 2.0, false });
            for (int i = 0; i < 500 && once.frameAt (0.5).view == nullptr; ++i) juce::Thread::sleep (2);
            expect (once.frameAt (0.5).view != nullptr && once.frameAt (-0.5).view == nullptr && once.frameAt (2.1).view == nullptr);
        }

        beginTest ("Hochkant gefilmtes Video");
        {
            const auto turned = dir.getChildFile ("gedreht.mp4");
            expect (writeNumberedVideo (turned, 30, 640, 360, 30, 90));
            for (auto& g : { gpu, forced })
            {
                ClipPlayer p (g, turned, {});
                ClipPlayer::Frame f;
                for (int i = 0; i < 500 && (f = p.frameAt (0.5)).view == nullptr; ++i) juce::Thread::sleep (5);
                expect (f.view != nullptr);
                juce::String error;
                const auto comp = VideoCompositor::create (g, 640, 360, error);
                ImageReader reader (g, 640, 360);
                LayerInput in;
                in.to = f;
                in.look.fill = false;
                comp->begin(); comp->add (in, 0.0); comp->finish (1.0f, 0.0f);
                reader.request (*comp);
                const auto image = reader.poll (true);
                // Bild 15 = linke Hälfte weiß; im Uhrzeigersinn gedreht liegt sie oben
                const auto bright = [&] (int x, int y) { return image.getPixelAt (x, y).getBrightness() > 0.5f; };
                expect (bright (320, 60) && ! bright (320, 300) && ! bright (100, 60), g->manager != nullptr ? "GPU" : "CPU");
            }
        }

        beginTest ("Bilder, defekte und fehlende Dateien, Vorschaubild");
        {
            const auto picture = dir.getChildFile ("bild.png"), broken = dir.getChildFile ("kaputt.mp4");
            {
                juce::Image i (juce::Image::ARGB, 200, 100, true);
                i.clear ({ 0, 0, 100, 100 }, juce::Colours::white);
                juce::FileOutputStream out (picture);
                juce::PNGImageFormat().writeImageToStream (i, out);
            }
            broken.replaceWithText ("kein Video");
            ClipPlayer p (gpu, picture, {}), b (gpu, broken, {}), m (gpu, dir.getChildFile ("fehlt.mp4"), {});
            for (int i = 0; i < 500 && (p.frameAt (0.0).view == nullptr || b.getError().isEmpty() || m.getError().isEmpty()); ++i) juce::Thread::sleep (5);
            expect (p.frameAt (99.0).view != nullptr && std::abs (p.frameAt (0.0).aspect - 2.0f) < 0.01f);
            expect (b.getError().contains ("kaputt.mp4") && m.getError().contains ("fehlt.mp4"));
            const auto thumb = makeThumbnail (file, 160, 90);
            expect (thumb.isValid() && makeThumbnail (picture, 160, 90).isValid() && ! makeThumbnail (broken, 160, 90).isValid());
            int number = 0;
            for (int bit = 0; bit < 8 && thumb.isValid(); ++bit) number |= (thumb.getPixelAt (bit * 20 + 10, 45).getBrightness() > 0.5f ? 1 : 0) << bit;
            expect (number > 0 && number <= 48, "Vorschau zeigt Bild " + juce::String (number));
        }
        expect (ClipPlayer::waitForThreads (5000), "Dekoder-Threads enden");
        dir.deleteRecursively();
    }
};
static ClipPlayerTests clipPlayerTests;

struct VideoSyncTests : juce::UnitTest
{
    VideoSyncTests() : UnitTest ("Video-Synchronisation") {}
    void runTest() override
    {
        using namespace videosync;
        beginTest ("Songposition zu Videozeit");
        const SongVideo v { {}, 10.0, 3.0, 20.0, true };
        expect (! forSong (v, 9.99).visible && forSong (v, 10.0).visible);
        expectWithinAbsoluteError (forSong (v, 12.5).seconds, 5.5, 1e-9);
        expectWithinAbsoluteError (forSong ({ {}, -4.0, 0.0, 0.0, true }, 0.0).seconds, 4.0, 1e-9);

        SongVideo fitted { {}, -2.0 };
        fitted.speed = 1.02;
        fitted.cuts = { { 50.0, 80.0 }, { 100.0, 90.0 } };
        expectWithinAbsoluteError (forSong (fitted, 10.0).seconds, 12.24, 1e-9);
        expectWithinAbsoluteError (forSong (fitted, 60.0).seconds, 90.2, 1e-9);
        expectWithinAbsoluteError (forSong (fitted, 110.0).seconds, 100.2, 1e-9);
        expect (! fitted.isUntouched() && SongVideo { juce::File ("C:\\a.mp4") }.isUntouched());

        beginTest ("Automatischer Wechsel und Crossfader-Seiten");
        expect (switchBeats (0) == 0 && switchBeats (1) == 16 && switchBeats (4) == 128);
        expect (switchedIndex (0.0, 16, 3, 0) == 0 && switchedIndex (15.99, 16, 3, 0) == 0 && switchedIndex (16.0, 16, 3, 0) == 1 && switchedIndex (48.0, 16, 3, 0) == 0);
        expect (switchedIndex (500.0, 0, 3, 0) == 0 && switchedIndex (500.0, 0, 3, 4) == 1 && switchedIndex (0.0, 0, 3, -1) == 2 && switchedIndex (0.0, 16, 0, 0) == -1);
        expect (side (-1.0, 0) == 1.0 && side (1.0, 0) == 0.0 && side (0.0, 0) == 1.0 && side (0.0, 2) == 1.0 && side (-1.0, 2) == 0.0 && side (1.0, 1) == 1.0);

        beginTest ("Beat-Uhr rastet auf das Deck ein und laeuft ohne Deck weiter");
        BeatClock c;
        double deck = 100.4, last = 0.0;
        c.advance (0.0, 128.0, &deck);
        for (int i = 0; i < 600; ++i)
        {
            deck += 128.0 / 60.0 / 60.0;
            last = c.get();
            c.advance (1.0 / 60.0, 128.0, &deck);
            expect (c.get() > last);
        }
        expectWithinAbsoluteError (c.get() - std::floor (c.get()), deck - std::floor (deck), 0.002);
        const double before = c.get();
        c.advance (60.0, 0.0, nullptr);
        expectWithinAbsoluteError (c.get() - before, 128.0, 1e-6);
    }
};
static VideoSyncTests videoSyncTests;

struct CompositorTests : juce::UnitTest
{
    CompositorTests() : UnitTest ("Video-Compositor") {}

    void runTest() override
    {
        const MediaFoundationScope mf;
        const auto gpu = Gpu::create();
        juce::String error;
        beginTest ("Aufbau");
        auto comp = gpu != nullptr ? VideoCompositor::create (gpu, 640, 360, error) : nullptr;
        expect (comp != nullptr, error);
        if (comp == nullptr) return;
        ImageReader reader (gpu, 640, 360);

        std::vector<ComPtr<ID3D11ShaderResourceView>> keep;
        // Quadranten: links oben, rechts oben, links unten, rechts unten
        const auto picture = [&] (std::array<juce::Colour, 4> q, int w = 64, int h = 36) -> ClipPlayer::Frame
        {
            std::vector<juce::uint32> px ((size_t) (w * h));
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) px[(size_t) (y * w + x)] = q[(size_t) ((y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0))].getARGB();
            D3D11_TEXTURE2D_DESC d {};
            d.Width = (UINT) w; d.Height = (UINT) h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const D3D11_SUBRESOURCE_DATA data { px.data(), (UINT) w * 4, 0 };
            ComPtr<ID3D11Texture2D> t;
            gpu->device->CreateTexture2D (&d, &data, &t);
            gpu->device->CreateShaderResourceView (t.Get(), nullptr, keep.emplace_back().GetAddressOf());
            return { keep.back().Get(), (float) w / (float) h, 0, 0.0 };
        };
        const auto plain = [&] (juce::Colour c) { return picture ({ c, c, c, c }); };
        juce::Image image;
        const auto render = [&] (std::vector<LayerInput> layers, float level = 1.0f, float flash = 0.0f, double beat = 0.0)
        {
            comp->begin();
            for (auto& l : layers) comp->add (l, beat);
            comp->finish (level, flash);
            reader.request (*comp);
            image = reader.poll (true);
        };
        const auto is = [&] (int x, int y, juce::Colour c, const char* what)
        {
            const auto p = image.getPixelAt (x, y);
            expect (std::abs (p.getRed() - c.getRed()) <= 3 && std::abs (p.getGreen() - c.getGreen()) <= 3 && std::abs (p.getBlue() - c.getBlue()) <= 3,
                    juce::String (what) + " bei " + juce::String (x) + "," + juce::String (y) + ": " + p.toString() + " statt " + c.toString());
        };
        const auto red = juce::Colour (0xffff0000), green = juce::Colour (0xff00ff00), blue = juce::Colour (0xff0000ff), white = juce::Colour (0xffffffff), black = juce::Colour (0xff000000), grey = juce::Colour (0xff808080);
        const auto quad = picture ({ red, green, blue, white });

        beginTest ("Lage, Groesse, Drehung");
        LayerInput l;
        l.to = quad;
        render ({ l });
        is (0, 0, red, "Ecke"); is (639, 0, green, "Ecke"); is (0, 359, blue, "Ecke"); is (639, 359, white, "Ecke");
        l.look.scale = 0.5f;
        render ({ l });
        is (100, 180, black, "Rand"); is (170, 100, red, "verkleinert"); is (470, 260, white, "verkleinert");
        l.look.x = 1.0f;
        render ({ l });
        is (490, 100, red, "verschoben"); is (300, 100, black, "verschoben");
        l.look = {};
        l.look.rotation = 90.0f;
        render ({ l });
        is (400, 100, red, "Drehung im Uhrzeigersinn"); is (400, 260, green, "Drehung"); is (240, 100, blue, "Drehung"); is (20, 100, black, "Drehung");
        l.look = {};
        l.to = picture ({ red, green, blue, white }, 36, 64);
        l.look.fill = false;
        render ({ l });
        is (100, 100, black, "eingepasst"); is (300, 20, red, "eingepasst"); is (340, 340, white, "eingepasst");
        l.look.fill = true;
        render ({ l });
        is (10, 10, red, "gefuellt"); is (630, 350, white, "gefuellt");
        l.to = quad;
        l.to.quarterTurns = 1;      // Datei liegt 90 Grad gegen den Uhrzeigersinn, Anzeige dreht zurueck
        render ({ l });
        is (600, 20, red, "Vierteldrehung"); is (600, 340, green, "Vierteldrehung"); is (20, 20, blue, "Vierteldrehung");

        beginTest ("Deckkraft und Mischmodi");
        const auto over = [&] (juce::Colour below, juce::Colour above, int blend, float opacity = 1.0f)
        {
            LayerInput a, b;
            a.to = plain (below); b.to = plain (above);
            b.look.blend = blend; b.look.opacity = opacity;
            render ({ a, b });
        };
        const juce::Colour c1 (200, 100, 40), c2 (100, 200, 60);
        over (c1, c2, 0, 0.5f); is (300, 100, { 150, 150, 50 }, "halb");
        over (c1, c2, 1); is (300, 100, { 255, 255, 100 }, "Addieren");
        over (c1, c2, 2); is (300, 100, { 78, 78, 9 }, "Multiplizieren");
        over (c1, c2, 3); is (300, 100, { 222, 222, 91 }, "Negativ multiplizieren");
        over (c1, c2, 4); is (300, 100, { 200, 200, 60 }, "Aufhellen");
        over (c1, c2, 5); is (300, 100, { 100, 100, 40 }, "Abdunkeln");
        over (c1, c2, 6); is (300, 100, { 100, 100, 20 }, "Differenz");

        beginTest ("Uebergaenge");
        for (int t = 0; t < 5; ++t)
        {
            LayerInput x;
            x.from = plain (red); x.to = plain (blue); x.transition = t;
            x.mix = 0.0f; render ({ x }); is (320, 180, red, "Anfang");
            x.mix = 1.0f; render ({ x }); is (320, 180, blue, "Ende"); is (0, 0, blue, "Ende");
            x.mix = 0.5f; render ({ x });
            if (t == 0) is (320, 180, { 128, 0, 128 }, "Ueberblenden");
            if (t == 2) { is (20, 180, blue, "Wischen"); is (620, 180, red, "Wischen"); }
            if (t == 3) { is (320, 180, blue, "Kreis"); is (5, 5, red, "Kreis"); }
            if (t == 4) is (320, 180, black, "Ueber Schwarz");
        }

        beginTest ("Farben, Masken, Effekte");
        l = {};
        l.to = plain (c1);
        l.look.saturation = -1.0f; render ({ l }); is (300, 100, { 123, 123, 123 }, "Graustufen");
        l.look = {}; l.look.brightness = 0.2f; render ({ l }); is (300, 100, { 251, 151, 91 }, "Helligkeit");
        l.look = {}; l.look.contrast = -1.0f; render ({ l }); is (300, 100, { 128, 128, 128 }, "Kontrast");
        l.look = {}; l.look.hue = 120.0f; render ({ l }); is (300, 100, { 40, 200, 100 }, "Farbton");
        l.look = {}; l.look.effect = 1; render ({ l }); is (300, 100, { 55, 155, 215 }, "Invertieren");
        l.look = {}; l.look.mask = 1; l.look.maskSize = 0.5f; l.look.maskSoft = 0.0f; render ({ l }); is (320, 180, c1, "Kreismaske"); is (320, 60, black, "Kreismaske");
        l.look.maskInvert = true; render ({ l }); is (320, 180, black, "Maske umgekehrt"); is (320, 60, c1, "Maske umgekehrt");
        l.to = quad;
        l.look = {}; l.look.effect = 6; render ({ l }); is (20, 20, red, "Spiegel"); is (620, 20, red, "Spiegel");
        std::set<juce::String> different;
        for (int e = 0; e < videonames::effects().size(); ++e)
        {
            l.look = {}; l.look.effect = e; l.look.amount = 0.6f;
            render ({ l }, 1.0f, 0.0f, 0.3);
            juce::MemoryOutputStream s;
            juce::PNGImageFormat().writeImageToStream (image, s);
            different.insert (s.getMemoryBlock().toBase64Encoding());
        }
        expectEquals ((int) different.size(), videonames::effects().size(), "jeder Effekt veraendert das Bild");

        beginTest ("Blackout, Blitz, Durchsichtigkeit");
        l = {}; l.to = plain (c1);
        render ({ l }, 0.0f, 0.0f); is (320, 180, black, "Blackout");
        render ({ l }, 0.0f, 1.0f); is (320, 180, black, "Blackout schlaegt Strobo");
        render ({ l }, 1.0f, 1.0f); is (320, 180, white, "Blitz");
        LayerInput top;
        top.to = picture ({ red, juce::Colour (0x00ffffff), juce::Colour (0x80ffffff), blue });
        render ({ l, top }); is (20, 20, red, "PNG deckend"); is (600, 20, c1, "PNG durchsichtig"); is (20, 340, { 228, 178, 148 }, "PNG halb");
        render ({}); is (320, 180, black, "keine Ebene");
        juce::ignoreUnused (grey);

        beginTest ("Rechenzeit bei 1920x1080 mit vier Ebenen");
        auto full = VideoCompositor::create (gpu, 1920, 1080, error);
        ImageReader thumb (gpu, 384, 216);
        l.look.effect = 8;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 60; ++i)
        {
            full->begin();
            for (int k = 0; k < 4; ++k) full->add (l, 0.0);
            full->finish (1.0f, 0.0f);
            thumb.request (*full);
            thumb.poll (true);
        }
        logMessage ("  vier Ebenen mit Weichzeichner: " + juce::String ((juce::Time::getMillisecondCounterHiRes() - start) / 60.0, 2) + " ms je Bild");
        logMessage ("  Bild ohne Ebenen: " + image.getPixelAt (1, 1).toString());
    }
};
static CompositorTests compositorTests;
