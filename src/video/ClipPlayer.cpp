#include "ClipPlayer.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wincodec.h>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace dj
{
using Microsoft::WRL::ComPtr;

bool isVideoFile (const juce::File& f)   { return f.hasFileExtension ("mp4;m4v;mov;wmv;avi;mkv;webm"); }
bool isPictureFile (const juce::File& f) { return f.hasFileExtension ("jpg;jpeg;png;bmp;gif"); }

Gpu::~Gpu() = default;

std::shared_ptr<Gpu> Gpu::create()
{
    auto g = std::make_shared<Gpu>();
    const auto make = [&g] (D3D_DRIVER_TYPE type, UINT flags)
    {
        return SUCCEEDED (D3D11CreateDevice (nullptr, type, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &g->device, nullptr, &g->context));
    };
    bool video = make (D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT);
    if (! video && ! make (D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT))
    {
        g->software = true;
        if (! make (D3D_DRIVER_TYPE_WARP, D3D11_CREATE_DEVICE_BGRA_SUPPORT))
            return nullptr;
    }
    if (ComPtr<ID3D11Multithread> mt; SUCCEEDED (g->context.As (&mt)))
        mt->SetMultithreadProtected (TRUE);
    UINT token = 0;
    if (video && (FAILED (MFCreateDXGIDeviceManager (&token, &g->manager)) || FAILED (g->manager->ResetDevice (g->device.Get(), token))))
        g->manager.Reset();
    return g;
}

namespace
{
constexpr double unitsPerSecond = 1.0e7;
std::atomic<int> runningThreads { 0 };

struct VideoFormat { UINT32 width = 0, height = 0; float aspect = 1.0f; int quarterTurns = 0; double duration = 0.0; };

/** Öffnet nur die Bildspur und liefert sie als RGB. manager == nullptr: Dekodierung mit der CPU. */
ComPtr<IMFSourceReader> openReader (const juce::File& file, IMFDXGIDeviceManager* manager, int maxHeight, VideoFormat& format)
{
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFByteStream> stream;
    ComPtr<IMFSourceReader> reader;
    if (MediaFoundationScope::isKnownBad (file) || FAILED (MFCreateAttributes (&attributes, 4)))
        return {};
    if (manager != nullptr)
    {
        attributes->SetUnknown (MF_SOURCE_READER_D3D_MANAGER, manager);
        attributes->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attributes->SetUINT32 (MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    }
    else
    {
        attributes->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    // Als Datenstrom, damit Sonderzeichen im Pfad keine Rolle spielen. Der Name hilft Windows beim Erkennen des Formats.
    if (FAILED (MFCreateFile (MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, file.getFullPathName().toWideCharPointer(), &stream)))
        return {};
    if (ComPtr<IMFAttributes> a; SUCCEEDED (stream.As (&a)))
        a->SetString (MF_BYTESTREAM_ORIGIN_NAME, file.getFullPathName().toWideCharPointer());
    if (const auto result = MFCreateSourceReaderFromByteStream (stream.Get(), attributes.Get(), &reader); FAILED (result))
    {
        stream->Close();
        MediaFoundationScope::rememberBad (file, result);
        return {};
    }

    constexpr DWORD video = (DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);       // auch der Ton bleibt aus
    if (FAILED (reader->SetStreamSelection (video, TRUE)))
        return {};

    ComPtr<IMFMediaType> native;
    UINT32 w = 0, h = 0, pw = 1, ph = 1, turn = 0;
    if (FAILED (reader->GetNativeMediaType (video, 0, &native)) || FAILED (MFGetAttributeSize (native.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0)
        return {};
    if (FAILED (MFGetAttributeRatio (native.Get(), MF_MT_PIXEL_ASPECT_RATIO, &pw, &ph)) || pw == 0 || ph == 0)
        pw = ph = 1;
    if (SUCCEEDED (native->GetUINT32 (MF_MT_VIDEO_ROTATION, &turn)))
        format.quarterTurns = (int) (turn / 90) & 3;
    format.aspect = (float) w * (float) pw / ((float) h * (float) ph);
    // Die Videoeinheit der Grafikkarte dreht das Bild schon selbst, die CPU-Umwandlung nicht.
    const bool swapped = manager != nullptr && (format.quarterTurns & 1) != 0;
    if (swapped)            format.aspect = 1.0f / format.aspect;
    if (manager != nullptr) format.quarterTurns = 0;

    const auto choose = [&] (UINT32 width, UINT32 height)
    {
        ComPtr<IMFMediaType> type;
        if (FAILED (MFCreateMediaType (&type)))
            return false;
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (width != w)
            MFSetAttributeSize (type.Get(), MF_MT_FRAME_SIZE, width, height);
        return SUCCEEDED (reader->SetCurrentMediaType (video, nullptr, type.Get()));
    };
    // Mehr Auflösung als die Ausgabe kostet nur Grafikspeicher.
    const double scale = juce::jmin (1.0, maxHeight / (double) juce::jmin (w, h));
    const auto sw = (UINT32) juce::roundToInt (w * scale / 2.0) * 2, sh = (UINT32) juce::roundToInt (h * scale / 2.0) * 2;
    if (! (scale < 1.0 && (swapped ? choose (sh, sw) : choose (sw, sh))) && ! choose (w, h))
        return {};

    // Für MKV und WebM meldet Windows die halbe Bildrate und ließe sonst jedes zweite Bild weg.
    if (ComPtr<IMFSourceReaderEx> ex; SUCCEEDED (reader.As (&ex)))
        for (DWORD i = 0; i < 8; ++i)
        {
            ComPtr<IMFTransform> transform;
            ComPtr<IMFAttributes> a;
            if (FAILED (ex->GetTransformForStream (video, i, nullptr, &transform)))
                break;
            if (SUCCEEDED (transform->GetAttributes (&a)))
                a->SetUINT32 (MF_XVP_DISABLE_FRC, TRUE);
        }

    ComPtr<IMFMediaType> current;
    if (FAILED (reader->GetCurrentMediaType (video, &current)) || FAILED (MFGetAttributeSize (current.Get(), MF_MT_FRAME_SIZE, &format.width, &format.height)))
        return {};
    PROPVARIANT v;
    PropVariantInit (&v);
    if (SUCCEEDED (reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v)))
        format.duration = (double) v.uhVal.QuadPart / unitsPerSecond;
    PropVariantClear (&v);
    return reader;
}

bool seekReader (IMFSourceReader& reader, double seconds)
{
    PROPVARIANT v;
    InitPropVariantFromInt64 ((LONGLONG) (juce::jmax (0.0, seconds) * unitsPerSecond), &v);
    const bool ok = SUCCEEDED (reader.SetCurrentPosition (GUID_NULL, v));
    PropVariantClear (&v);
    return ok;
}

/** Kopiert ein Bild aus dem Arbeitsspeicher zeilenweise von oben nach unten. */
bool lockRows (IMFSample& sample, UINT32 width, UINT32 height, const std::function<void (const BYTE* top, LONG pitch)>& use)
{
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED (sample.ConvertToContiguousBuffer (&buffer)))
        return false;
    ComPtr<IMF2DBuffer> two;
    BYTE* data = nullptr;
    LONG pitch = 0;
    if (SUCCEEDED (buffer.As (&two)) && SUCCEEDED (two->Lock2D (&data, &pitch)))
    {
        use (data, pitch);
        two->Unlock2D();
        return true;
    }
    DWORD length = 0;
    if (FAILED (buffer->Lock (&data, nullptr, &length)))
        return false;
    const bool enough = length >= width * height * 4;
    if (enough)
        use (data, (LONG) width * 4);
    buffer->Unlock();
    return enough;
}

ComPtr<IWICBitmapSource> openPicture (const juce::File& file, UINT maxSize, UINT& w, UINT& h)
{
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED (CoCreateInstance (CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&wic)))
        || FAILED (wic->CreateDecoderFromFilename (file.getFullPathName().toWideCharPointer(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))
        || FAILED (decoder->GetFrame (0, &frame)) || FAILED (frame->GetSize (&w, &h)) || w == 0 || h == 0)
        return {};
    ComPtr<IWICBitmapSource> source = frame;
    if (const double scale = (double) maxSize / juce::jmax (w, h); scale < 1.0)
    {
        ComPtr<IWICBitmapScaler> scaler;
        w = juce::jmax (1u, (UINT) (w * scale));
        h = juce::jmax (1u, (UINT) (h * scale));
        if (FAILED (wic->CreateBitmapScaler (&scaler)) || FAILED (scaler->Initialize (frame.Get(), w, h, WICBitmapInterpolationModeFant)))
            return {};
        source = scaler;
    }
    if (FAILED (wic->CreateFormatConverter (&converter))
        || FAILED (converter->Initialize (source.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return {};
    return converter;
}
}

//==============================================================================
struct ClipPlayer::Shared
{
    struct Slot
    {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        double start = 0.0, end = 0.0;
        bool valid = false;
    };

    Shared (std::shared_ptr<Gpu> g, juce::File f, Range r, int h) : gpu (std::move (g)), file (std::move (f)), range (r), maxHeight (h) {}

    void run()
    {
        const MediaFoundationScope mf;
        if (isPictureFile (file) ? ! openImage() : ! openVideo())
        {
            fail();
            return;
        }
        if (! picture)
            decode();
        const std::scoped_lock sl (mutex);
        reader.Reset();
    }

    void fail()
    {
        const std::scoped_lock sl (mutex);
        error = (file.existsAsFile() ? T8 ("Video oder Bild lässt sich nicht öffnen (Format oder Codec fehlt): ") : T8 ("Datei nicht gefunden: ")) + file.getFileName();
        failed = true;
    }

    bool openImage()
    {
        UINT w = 0, h = 0;
        const auto source = openPicture (file, 4096, w, h);
        if (source == nullptr)
            return false;
        std::vector<BYTE> pixels ((size_t) w * h * 4);
        if (FAILED (source->CopyPixels (nullptr, w * 4, (UINT) pixels.size(), pixels.data())))
            return false;
        Slot s;
        if (! makeTexture (s, w, h, DXGI_FORMAT_B8G8R8A8_UNORM))
            return false;
        gpu->context->UpdateSubresource (s.texture.Get(), 0, nullptr, pixels.data(), w * 4, 0);
        const std::scoped_lock sl (mutex);
        s.valid = true;
        slots = { s };
        shown = 0;
        format.aspect = (float) w / (float) h;
        picture = ready = true;
        return true;
    }

    bool openVideo()
    {
        if (! file.existsAsFile())
            return false;
        if (gpu->manager != nullptr)
        {
            reader = openReader (file, gpu->manager.Get(), maxHeight, format);
            // Manche Formate öffnen sich, liefern aber erst beim ersten Bild einen Fehler. Dann übernimmt die CPU.
            if (reader != nullptr && ! test())
                reader.Reset();
        }
        if (reader == nullptr)
        {
            format = {};
            reader = openReader (file, nullptr, maxHeight, format);
            if (reader == nullptr || ! test())
                return false;
        }
        const std::scoped_lock sl (mutex);
        if (range.out <= range.in || (format.duration > 0.0 && range.out > format.duration))
            range.out = format.duration > 0.0 ? format.duration : 1.0e9;
        if (range.in >= range.out - 0.05)
            range.in = 0.0;
        slots.resize (8);
        lastSeek = range.in;
        ready = true;
        return true;
    }

    bool test()
    {
        DWORD flags = 0;
        LONGLONG first = 0;
        ComPtr<IMFSample> sample;
        for (int i = 0; i < 200 && sample == nullptr; ++i)
            if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &first, &sample))
                || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) != 0)
                return false;
        // Windows beachtet den Startversatz von MP4-Dateien nicht (Edit List, meist zwei Bilder).
        origin = first <= 2000000 ? (double) first / unitsPerSecond : 0.0;
        return sample != nullptr;
    }

    bool makeTexture (Slot& s, UINT w, UINT h, DXGI_FORMAT f)
    {
        D3D11_TEXTURE2D_DESC d {};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
        d.Format = f;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        s.view.Reset();
        s.texture.Reset();
        return SUCCEEDED (gpu->device->CreateTexture2D (&d, nullptr, &s.texture)) && SUCCEEDED (gpu->device->CreateShaderResourceView (s.texture.Get(), nullptr, &s.view));
    }

    bool copy (Slot& s, IMFSample& sample)
    {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> dxgi;
        if (SUCCEEDED (sample.GetBufferByIndex (0, &buffer)) && SUCCEEDED (buffer.As (&dxgi)))
        {
            ComPtr<ID3D11Texture2D> source;
            UINT index = 0;
            if (FAILED (dxgi->GetResource (IID_PPV_ARGS (&source))) || FAILED (dxgi->GetSubresourceIndex (&index)))
                return false;
            D3D11_TEXTURE2D_DESC d {};
            source->GetDesc (&d);
            const auto w = juce::jmin (format.width, d.Width), h = juce::jmin (format.height, d.Height);
            if (s.texture == nullptr && ! makeTexture (s, w, h, d.Format))
                return false;
            const D3D11_BOX box { 0, 0, 0, w, h, 1 };
            gpu->context->CopySubresourceRegion (s.texture.Get(), 0, 0, 0, 0, source.Get(), index, &box);
            return true;
        }
        if (s.texture == nullptr && ! makeTexture (s, format.width, format.height, DXGI_FORMAT_B8G8R8X8_UNORM))
            return false;
        return lockRows (sample, format.width, format.height, [&] (const BYTE* top, LONG pitch)
        {
            std::vector<BYTE> flipped;
            if (pitch < 0)
            {
                flipped.resize ((size_t) format.width * format.height * 4);
                for (UINT32 y = 0; y < format.height; ++y)
                    std::memcpy (flipped.data() + (size_t) y * format.width * 4, top + (LONG) y * pitch, (size_t) format.width * 4);
                top = flipped.data();
                pitch = (LONG) format.width * 4;
            }
            gpu->context->UpdateSubresource (s.texture.Get(), 0, nullptr, top, (UINT) pitch, 0);
        });
    }

    /** Platz, dessen Bild nicht mehr gebraucht wird; -1 = alle voll. */
    int freeSlot() const
    {
        int newest = -1;
        for (int i = 0; i < (int) slots.size(); ++i)
            if (slots[(size_t) i].valid && slots[(size_t) i].start <= wanted && (newest < 0 || slots[(size_t) i].start > slots[(size_t) newest].start))
                newest = i;
        for (int i = 0; i < (int) slots.size(); ++i)
            if (i != shown && (! slots[(size_t) i].valid || (newest >= 0 && slots[(size_t) i].start < slots[(size_t) newest].start)))
                return i;
        return -1;
    }

    bool covered() const
    {
        for (auto& s : slots)
            if (s.valid && s.start <= wanted + 0.001)
                return true;
        return false;
    }

    void decode()
    {
        constexpr double nothing = -1.0e18;
        const double length = range.out - range.in;
        double head = nothing;                      // bis hierhin ist dekodiert (fortlaufende Zeit)
        int seenJumps = 0;
        std::int64_t lap = 0;
        bool ended = false, fresh = true;           // fresh: seit dem Sprung noch kein Bild geliefert
        int emptyReads = 0;
        seekReader (*reader.Get(), range.in + origin);

        while (! stop)
        {
            int target = -1;
            double t = 0.0;
            bool jump = false;
            {
                std::unique_lock ul (mutex);
                t = wanted;
                // Zurück, weit voraus oder während des Suchens schon wieder woanders
                jump = (t < head - 0.001 && ! covered()) || (! fresh && ! ended && t > head + 1.0) || (fresh && seenJumps != jumps);
                seenJumps = jumps;
                if (! jump)
                {
                    target = ended ? -1 : freeSlot();
                    if (target < 0)
                    {
                        wake.wait_for (ul, std::chrono::milliseconds (10));
                        continue;
                    }
                }
            }
            if (jump)
            {
                lap = range.loop ? (std::int64_t) std::floor ((t - range.in) / length) : 0;
                const double inFile = juce::jlimit (range.in, range.out, t - (double) lap * length);
                {
                    const std::scoped_lock sl (mutex);
                    for (auto& s : slots) s.valid = false;
                }
                lastSeek = t;
                ++seeks;
                fresh = true;
                ended = false;
                head = nothing;
                if (! seekReader (*reader.Get(), inFile + origin))
                    return fail();
                continue;
            }

            DWORD flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &time, &sample)) || (flags & MF_SOURCE_READERF_ERROR) != 0)
                return fail();
            const double pts = (double) time / unitsPerSecond - origin;
            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0 || (sample != nullptr && pts >= range.out - 0.002))
            {
                if (! range.loop || ++emptyReads > 3)
                {
                    ended = true;
                    continue;
                }
                ++lap;
                seekReader (*reader.Get(), range.in + origin);
                continue;
            }
            if (sample == nullptr)
                continue;
            LONGLONG d = 0;
            if (FAILED (sample->GetSampleDuration (&d)) || d <= 0)
                d = 333333;
            const double start = pts + (double) lap * length, end = start + (double) d / unitsPerSecond;
            if (pts + (double) d / unitsPerSecond <= range.in + 0.001)
                continue;                           // Vorlauf ab dem Schlüsselbild
            emptyReads = 0;
            head = juce::jmax (head, end);
            {
                const std::scoped_lock sl (mutex);
                if (end <= wanted)
                    if (fresh || wanted - end > 0.1)
                        continue;                   // aufholen: überholte Bilder gar nicht erst kopieren
            }
            auto& slot = slots[(size_t) target];
            if (! copy (slot, *sample.Get()))
                return fail();
            const std::scoped_lock sl (mutex);
            slot.start = fresh ? juce::jmin (start, lastSeek) : start;     // erstes Bild der Datei kann etwas später beginnen
            slot.end = end;
            slot.valid = true;
            fresh = false;
        }
    }

    double origin = 0.0;                            // Zeitstempel des ersten Bildes
    const std::shared_ptr<Gpu> gpu;
    const juce::File file;
    Range range;
    const int maxHeight;
    ComPtr<IMFSourceReader> reader;
    VideoFormat format;
    double lastSeek = 0.0;

    mutable std::mutex mutex;
    std::condition_variable wake;
    std::vector<Slot> slots;
    double wanted = 0.0;
    int shown = -1, jumps = 0;
    bool ready = false, failed = false, picture = false;
    juce::String error;
    std::atomic<bool> stop { false };
    std::atomic<int> seeks { 0 };
};

ClipPlayer::ClipPlayer (std::shared_ptr<Gpu> gpu, const juce::File& file, Range range, int maxHeight)
    : shared (std::make_shared<Shared> (std::move (gpu), file, range, maxHeight))
{
    shared->wanted = range.in;
    ++runningThreads;
    std::thread ([s = shared]() mutable
    {
        SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        s->run();
        s.reset();
        --runningThreads;
    }).detach();
}

ClipPlayer::~ClipPlayer()
{
    shared->stop = true;
    shared->wake.notify_all();
}

bool ClipPlayer::waitForThreads (int ms)
{
    for (int t = 0; t < ms && runningThreads > 0; t += 5)
        juce::Thread::sleep (5);
    return runningThreads == 0;
}

ClipPlayer::Frame ClipPlayer::frameAt (double t)
{
    auto& s = *shared;
    const std::scoped_lock sl (s.mutex);
    s.jumps += std::abs (t - s.wanted) > 0.5 ? 1 : 0;
    if (! s.ready || s.failed)
    {
        s.wanted = t;
        return {};
    }
    if (! s.picture)
    {
        if (std::exchange (s.wanted, t) != t)
            s.wake.notify_all();
        if (! s.range.loop && (t < s.range.in - 0.001 || t >= s.range.out))
            return {};
        int best = -1;
        for (int i = 0; i < (int) s.slots.size(); ++i)
            if (s.slots[(size_t) i].valid && s.slots[(size_t) i].start <= t + 0.001 && (best < 0 || s.slots[(size_t) i].start > s.slots[(size_t) best].start))
                best = i;
        if (best >= 0)
            s.shown = best;
    }
    if (s.shown < 0)
        return {};
    const auto& slot = s.slots[(size_t) s.shown];
    return { slot.view.Get(), s.format.aspect, s.format.quarterTurns, slot.start };
}

bool ClipPlayer::isReady() const           { const std::scoped_lock sl (shared->mutex); return shared->ready; }
double ClipPlayer::getDuration() const     { const std::scoped_lock sl (shared->mutex); return shared->ready ? shared->format.duration : 0.0; }
juce::String ClipPlayer::getError() const  { const std::scoped_lock sl (shared->mutex); return shared->error; }
int ClipPlayer::getSeekCount() const       { return shared->seeks; }

//==============================================================================
double getVideoDuration (const juce::File& file)
{
    const MediaFoundationScope mf;
    VideoFormat format;
    return isVideoFile (file) && openReader (file, nullptr, 100000, format) != nullptr ? format.duration : 0.0;
}

juce::Image makeThumbnail (const juce::File& file, int width, int height)
{
    const MediaFoundationScope mf;
    juce::Image full;
    const auto fill = [&full] (UINT32 w, UINT32 h, const BYTE* top, LONG pitch)
    {
        full = juce::Image (juce::SoftwareImageType().create (juce::Image::RGB, (int) w, (int) h, false));
        juce::Image::BitmapData out (full, juce::Image::BitmapData::writeOnly);
        for (UINT32 y = 0; y < h; ++y)
            for (UINT32 x = 0; x < w; ++x)
            {
                const auto* p = top + (LONG) y * pitch + (LONG) x * 4;
                out.setPixelColour ((int) x, (int) y, juce::Colour (p[2], p[1], p[0]));
            }
    };

    if (isPictureFile (file))
    {
        UINT w = 0, h = 0;
        if (const auto source = openPicture (file, 512, w, h); source != nullptr)
        {
            std::vector<BYTE> pixels ((size_t) w * h * 4);
            if (SUCCEEDED (source->CopyPixels (nullptr, w * 4, (UINT) pixels.size(), pixels.data())))
                fill (w, h, pixels.data(), (LONG) w * 4);
        }
    }
    else
    {
        VideoFormat format;
        const auto reader = openReader (file, nullptr, 100000, format);
        if (reader == nullptr)
            return {};
        const double target = format.duration * 0.2;                // Der Anfang ist oft schwarz.
        seekReader (*reader.Get(), target);
        ComPtr<IMFSample> best;
        for (int i = 0; i < 300; ++i)                               // vom Schlüsselbild bis zur Stelle, mit Obergrenze
        {
            DWORD flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &time, &sample)) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) != 0)
                break;
            if (sample == nullptr)
                continue;
            best = sample;
            if ((double) time / unitsPerSecond >= target - 0.02)
                break;
        }
        if (best != nullptr)
            lockRows (*best.Get(), format.width, format.height, [&] (const BYTE* top, LONG pitch) { fill (format.width, format.height, top, pitch); });
    }
    if (! full.isValid())
        return {};
    juce::Image result (juce::SoftwareImageType().create (juce::Image::RGB, width, height, true));     // Hintergrund-Thread: ohne Grafikkarte
    juce::Graphics g (result);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImageWithin (full, 0, 0, width, height, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
    return result;
}
}
