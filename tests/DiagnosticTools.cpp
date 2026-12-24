#include "Rig.h"
#include "audio/AudioDecoder.h"
#include "audio/TrackLoader.h"
#include "video/ClipPlayer.h"
#include "video/VideoCompositor.h"
#include "video/VideoEngine.h"
#include <windows.h>
#include <iostream>
#include <map>

using namespace dj;

/** Zahl der Handles je Art, z. B. File, Event, Thread. */
static std::map<juce::String, int> handleTypes()
{
    struct Entry { void* object; ULONG_PTR pid, handle; ULONG access; USHORT trace, type; ULONG attributes, reserved; };
    struct List { ULONG_PTR count, reserved; Entry entries[1]; };
    struct TypeInfo { USHORT length, maximum; wchar_t* name; };
    using Query = LONG (WINAPI*) (ULONG, void*, ULONG, ULONG*);
    using Object = LONG (WINAPI*) (HANDLE, ULONG, void*, ULONG, ULONG*);
    const auto ntdll = GetModuleHandleW (L"ntdll.dll");
    const auto query = reinterpret_cast<Query> (reinterpret_cast<void*> (GetProcAddress (ntdll, "NtQuerySystemInformation")));
    const auto object = reinterpret_cast<Object> (reinterpret_cast<void*> (GetProcAddress (ntdll, "NtQueryObject")));
    std::vector<char> data (1 << 24);
    while (query (64, data.data(), (ULONG) data.size(), nullptr) != 0 && data.size() < (1u << 29)) data.resize (data.size() * 2);
    const auto* list = reinterpret_cast<const List*> (data.data());
    std::map<juce::String, int> types;
    for (ULONG_PTR i = 0; i < list->count; ++i)
        if (const auto& e = list->entries[i]; e.pid == GetCurrentProcessId())
        {
            char info[2048] {};
            if (object (reinterpret_cast<HANDLE> (e.handle), 2, info, sizeof (info), nullptr) == 0)
                if (const auto* t = reinterpret_cast<const TypeInfo*> (info); t->name != nullptr) ++types[juce::String (t->name)];
        }
    return types;
}

/** Wiederholt je einen Vorgang und zeigt, ob Handles liegen bleiben. */
int runLeakTool (const juce::File& dir)
{
    const MediaFoundationScope mf;
    const auto handles = [] { DWORD n = 0; GetProcessHandleCount (GetCurrentProcess(), &n); return (int) n; };
    const auto check = [&] (const juce::String& name, const std::function<void()>& f)
    {
        for (int i = 0; i < 5; ++i) f();                       // Aufwärmen
        ClipPlayer::waitForThreads (5000);
        juce::Thread::sleep (700);
        const int before = handles();
        const auto typesBefore = handleTypes();
        for (int i = 0; i < 30; ++i) f();
        ClipPlayer::waitForThreads (5000);
        juce::Thread::sleep (700);
        std::cout << name << ": " << juce::String ((handles() - before) / 30.0, 2) << " Handles je Vorgang";
        for (auto& [type, n] : handleTypes())
            if (const auto it = typesBefore.find (type); std::abs (n - (it != typesBefore.end() ? it->second : 0)) > 10) std::cout << "  " << type << " +" << n - (it != typesBefore.end() ? it->second : 0);
        std::cout << std::endl;
    };
    const auto videos = dir.getChildFile ("videos").findChildFiles (juce::File::findFiles, false);
    auto gpu = Gpu::create();
    for (auto& f : videos)
        check ("Video " + f.getFileName(), [&] { ClipPlayer p (gpu, f, {}, 1080); for (int i = 0; i < 60 && p.frameAt (0.0).view == nullptr && p.getError().isEmpty(); ++i) juce::Thread::sleep (5); });
    check ("Grafikgeraet", [] { Gpu::create(); });
    check ("Mit Video ohne GPU-Dekoder", [&] { auto g = Gpu::create(); g->manager.Reset(); { ClipPlayer p (g, videos.getFirst(), {}, 1080); for (int i = 0; i < 60 && p.frameAt (0.0).view == nullptr; ++i) juce::Thread::sleep (5); } ClipPlayer::waitForThreads (3000); });
    check ("Grafikgeraet mit gutem Video", [&] { auto g = Gpu::create(); { ClipPlayer p (g, dir.getChildFile ("videos/klein.mp4"), {}, 1080); for (int i = 0; i < 60 && p.frameAt (0.0).view == nullptr; ++i) juce::Thread::sleep (5); } ClipPlayer::waitForThreads (3000); });
    check ("Grafikgeraet mit Video", [&] { auto g = Gpu::create(); { ClipPlayer p (g, videos.getFirst(), {}, 1080); for (int i = 0; i < 60 && p.frameAt (0.0).view == nullptr; ++i) juce::Thread::sleep (5); } ClipPlayer::waitForThreads (3000); });
    for (auto& f : videos) if (isVideoFile (f)) check ("Vorschaubild " + f.getFileName(), [&] { makeThumbnail (f, 64, 36); });
    for (auto& f : dir.getChildFile ("musik").findChildFiles (juce::File::findFiles, false))
        check ("Musik " + f.getFileName(), [&] { std::atomic<bool> stop { false }; TrackLoader::decode (f, stop, [&] (auto) { stop = true; }); });
    {
        testing::Rig rig;
        VideoEngine video (rig.registry, *rig.engine);
        check ("Engine an/aus", [&] { video.setPreviewVisible (true); juce::Thread::sleep (150); video.setPreviewVisible (false); juce::Thread::sleep (150); });
        video.setPreviewVisible (true);
        check ("Geraet verloren", [&] { video.simulateDeviceLoss(); juce::Thread::sleep (700); });
    }
    return 0;
}

/** Öffnet jede Datei, springt hin und her und vergleicht die Bildnummern (Quelle: --write-video, 30 Bilder/s). */
int runFormatTool (const juce::File& dir)
{
    const MediaFoundationScope mf;
    const auto gpu = Gpu::create();
    ImageReader reader (gpu, 640, 360);
    juce::String error;
    const auto compositor = VideoCompositor::create (gpu, 640, 360, error);
    for (auto& f : dir.findChildFiles (juce::File::findFiles, false))
    {
        auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
        ClipPlayer p (gpu, f, { 0.0, 0.0, false }, 1080);
        const auto number = [&] (double t)
        {
            LayerInput in;
            in.to = p.frameAt (t);
            if (in.to.view == nullptr) return -1;
            compositor->begin(); compositor->add (in, 0.0); compositor->finish (1.0f, 0.0f);
            reader.request (*compositor);
            const auto image = reader.poll (true);
            int n = 0;
            for (int bit = 0; bit < 8; ++bit) n |= (image.getPixelAt ((bit * 2 + 1) * 640 / 16, 180).getBrightness() > 0.5f ? 1 : 0) << bit;
            return n;
        };
        const auto wait = [&] (double t)            // bis genau das richtige Bild zu sehen ist
        {
            const double begin = now();
            while (now() - begin < 4000.0 && p.getError().isEmpty())
            {
                if (number (t) == (int) std::floor (t * 30.0) % 256) return now() - begin;
                juce::Thread::sleep (1);
            }
            return -1.0;
        };
        std::cout << f.getFileName().paddedRight (' ', 18);
        const double opened = wait (0.51);
        if (opened < 0.0) { std::cout << "NICHT LESBAR  " << p.getError() << std::endl; continue; }
        juce::Random r (3);
        double sum = 0.0, worst = 0.0;
        int missing = 0, late = 0;
        for (int i = 0; i < 15; ++i)
        {
            const int frame = r.nextInt (560);
            const double t = (frame + 0.5) / 30.0, ms = wait (t);
            if (ms < 0.0) { ++missing; continue; }
            sum += ms; worst = juce::jmax (worst, ms);
        }
        wait (1.01);
        const double play = now();
        while (now() - play < 3000.0) { const double t = 1.0 + (now() - play) * 0.001; const auto x = p.frameAt (t); late += x.view == nullptr || t - x.time > 0.08 ? 1 : 0; juce::Thread::sleep (8); }
        std::cout << "oeffnen " << juce::String (opened, 0) << " ms, springen " << juce::String (sum / juce::jmax (1, 15 - missing), 0) << " (max " << juce::String (worst, 0) << ") ms, nicht richtig " << missing
                  << ", Wiedergabe zu spaet " << late << ", Vorschau " << (makeThumbnail (f, 64, 36).isValid() ? "ok" : "FEHLT") << ", Laenge " << juce::String (getVideoDuration (f), 2) << std::endl;
    }
    return 0;
}
