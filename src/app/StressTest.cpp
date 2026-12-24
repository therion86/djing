#include "StressTest.h"
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

namespace dj
{
static double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }

StressTest::StressTest (AppContext& a, const juce::File& folder, double minutes, const juce::String& m, bool devices, std::function<void (bool)> d)
    : app (a), log (folder.getChildFile ("belastung.txt")), endMs (nowMs() + minutes * 60000.0), monitor (m), switchDevice (devices), done (std::move (d)),
      songs (folder.getChildFile ("musik").findChildFiles (juce::File::findFiles, true)), videos (folder.getChildFile ("videos").findChildFiles (juce::File::findFiles, true)),
      startMs (nowMs()), nextMeasure (startMs + 60000.0), lastTick (startMs)
{
    const juce::StringArray excluded { "mixer.master", "mixer.booth", "mixer.phones", "video.strobe", "video.output", "video.blackout", "ui.fullscreen", "ui.scale", "nowplaying.on", "controller.learn", "light.output", "light.strobe", "light.store" };
    for (auto& c : app.registry.all())
        if (c->isImplemented() && ! excluded.contains (c->spec.id))
            controls.push_back (c.get());
    log.replaceWithText (juce::String (controls.size()) + " Bedienelemente, " + juce::String (songs.size()) + " Songs, " + juce::String (videos.size()) + " Videos\n"
                         "Minute  Aktionen  RAM MB  Grafik MB  Handles  GDI  User  Threads  Aussetzer  Bilder/s  zu spaet  laengste Pause ms\n");
    if (monitor.isNotEmpty())
        app.video.setMonitor (monitor);
    app.library.import ({ folder.getChildFile ("musik") });
    startTimer (50);
}

StressTest::Numbers StressTest::readNumbers()
{
    Numbers n;
    const auto process = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX m {};
    GetProcessMemoryInfo (process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&m), sizeof (m));
    n.memoryMB = (double) m.PrivateUsage / 1048576.0;
    DWORD handles = 0;
    GetProcessHandleCount (process, &handles);
    n.handles = (int) handles;
    n.gdi = (int) GetGuiResources (process, GR_GDIOBJECTS);
    n.user = (int) GetGuiResources (process, GR_USEROBJECTS);
    if (const auto snap = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0); snap != INVALID_HANDLE_VALUE)
    {
        THREADENTRY32 t { sizeof (t) };
        for (BOOL ok = Thread32First (snap, &t); ok; ok = Thread32Next (snap, &t))
            n.threads += t.th32OwnerProcessID == GetCurrentProcessId() ? 1 : 0;
        CloseHandle (snap);
    }
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
    DXGI_QUERY_VIDEO_MEMORY_INFO info {};
    if (SUCCEEDED (CreateDXGIFactory1 (IID_PPV_ARGS (&factory))) && SUCCEEDED (factory->EnumAdapters1 (0, &adapter)) && SUCCEEDED (adapter.As (&adapter3))
        && SUCCEEDED (adapter3->QueryVideoMemoryInfo (0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        n.gpuMB = (double) info.CurrentUsage / 1048576.0;
    return n;
}

void StressTest::act()
{
    auto& r = app.registry;
    const int d = random.nextInt (AudioEngine::numDecks), dice = random.nextInt (100);
    if (dice < 62)
    {
        auto& c = *controls[(size_t) random.nextInt ((int) controls.size())];
        lastAction = c.spec.id;
        if (c.spec.kind == ControlKind::trigger)     { c.set (1.0); c.set (0.0); }
        else if (c.spec.kind == ControlKind::toggle) c.toggle();
        else if (c.spec.kind == ControlKind::stepped) c.set (c.spec.min + random.nextInt (juce::roundToInt (c.spec.max - c.spec.min) + 1));
        else                                         c.set (c.spec.min + (c.spec.max - c.spec.min) * random.nextDouble());
    }
    else if (dice < 70) { lastAction = "play"; r.get (deckId (d, "play")).set (1.0); }
    else if (dice < 75)
    {
        lastAction = "laden";
        r.get (deckId (d, "play")).set (0.0);
        juce::Timer::callAfterDelay (120, [this, d, f = any (songs)] { if (f != juce::File()) app.loader.load (d, f); });
    }
    else if (dice < 80) { lastAction = "springen"; if (const auto t = app.loader.getTrack (d)) app.engine.deck (d).seek (random.nextDouble() * (double) t->totalFrames()); }
    else if (dice < 85) { lastAction = "clip"; app.video.setClip (random.nextInt (numVideoLayers), random.nextInt (numClipColumns), { any (videos), 0.0, 0.0, random.nextBool(), random.nextBool() ? 16 : 0, 0.5 + random.nextDouble() }); }
    else if (dice < 87) { lastAction = "songvideo"; app.video.setOverride (d, random.nextInt (3) == 0 ? juce::File() : any (videos)); }
    else if (dice < 88) { lastAction = "ersatzbild"; app.video.setFallback (random.nextBool() ? any (videos) : juce::File()); }
    else if (dice < 94)
    {
        lastAction = "mapping";
        auto m = app.video.getMapping();
        auto& s = m.screens[0];
        if (random.nextInt (4) == 0) s.slices.clear();
        if (s.slices.size() < 6) s.slices.emplace_back();
        auto& x = s.slices[(size_t) random.nextInt ((int) s.slices.size())];
        x.setGridSize (1 + random.nextInt (MappingSlice::maxCells), 1 + random.nextInt (MappingSlice::maxCells));
        x.gridPoint (random.nextInt (x.columns + 1), random.nextInt (x.rows + 1)) = { random.nextFloat(), random.nextFloat() };
        auto corners = x.corners;
        corners[(size_t) random.nextInt (4)] += MapPoint (random.nextFloat() * 0.2f - 0.1f, random.nextFloat() * 0.2f - 0.1f);
        if (mapping::isConvex (corners)) x.corners = corners;
        x.keystoneX = random.nextFloat() - 0.5f;
        s.masks.assign ((size_t) random.nextInt (3), { "M", true, random.nextInt (4) == 0, random.nextFloat() * 0.1f, { { 0.1f, 0.1f }, { random.nextFloat(), 0.2f }, { 0.5f, random.nextFloat() } } });
        app.video.setMapping (m);
        if (random.nextInt (4) == 0) app.video.savePreset ("P" + juce::String (random.nextInt (5)));
    }
    else if (dice < 97)
    {
        lastAction = "bibliothek";
        const auto ids = app.library.query (MusicLibrary::View::all, 0, juce::String::charToString ((juce::juce_wchar) ('a' + random.nextInt (26))), MusicLibrary::Column::title, random.nextBool());
        if (! ids.empty())
        {
            const auto id = ids[(size_t) random.nextInt ((int) ids.size())];
            app.library.setFavorite (id, random.nextBool());
            app.library.setNotes (id, juce::String (random.nextInt()), "test");
            if (random.nextInt (10) == 0) app.library.analyzeAgain ({ id });
        }
    }
    else if (dice == 97 && random.nextInt (10) == 0)
    {
        lastAction = "Videoausgabe";
        if (monitor.isNotEmpty()) r.get ("video.output").toggle();
    }
    else if (dice == 98 && random.nextInt (15) == 0)
    {
        lastAction = "Videogroesse";
        static const juce::Point<int> sizes[] { { 1280, 720 }, { 1920, 1080 }, { 3840, 1080 }, { 1080, 1920 } };
        const auto s = sizes[random.nextInt (4)];
        app.video.setSize (s.x, s.y);
    }
    else if (dice == 99 && random.nextInt (20) == 0)
    {
        lastAction = "Grafikgeraet verloren";
        app.video.getEngine().simulateDeviceLoss();
    }
    else if (dice == 96 && switchDevice && random.nextInt (30) == 0)
    {
        lastAction = "Audiogeraet neu";
        app.devices.reopen();
    }
    ++actions;
}

void StressTest::timerCallback()
{
    const double now = nowMs();
    if (now - lastTick > longestGap) longestGap = now - lastTick;
    lastTick = now;
    if (now >= endMs)
    {
        stopTimer();
        measure();
        // Nach dem Warmlaufen darf nichts mehr stetig wachsen: mittlere Werte des ersten und letzten Drittels vergleichen.
        juce::String verdict;
        const size_t n = samples.size(), third = n / 3;
        bool ok = true;
        if (third >= 2)
        {
            const auto median = [&] (size_t from, auto field) { std::vector<double> v; for (size_t i = from; i < from + third; ++i) v.push_back ((double) (samples[i].*field)); std::sort (v.begin(), v.end()); return v[v.size() / 2]; };
            const auto compare = [&] (const char* name, auto field, double allowed)
            {
                const double a = median (0, field), b = median (n - third, field);
                verdict << name << ": " << juce::String (a, 0) << " -> " << juce::String (b, 0) << (b > a + allowed ? "  WAECHST" : "  ok") << "\n";
                ok = ok && b <= a + allowed;
            };
            compare ("RAM MB", &Numbers::memoryMB, 250.0);
            compare ("Grafik MB", &Numbers::gpuMB, 250.0);
            compare ("Handles", &Numbers::handles, 150.0);
            compare ("GDI", &Numbers::gdi, 60.0);
            compare ("User", &Numbers::user, 30.0);
            compare ("Threads", &Numbers::threads, 12.0);
        }
        log.appendText (verdict + juce::String (actions) + " Aktionen, " + juce::String (app.engine.getStats().dropouts) + " Aussetzer, Ende\n");
        done (ok);
        return;
    }
    if (now >= nextMeasure)
    {
        nextMeasure += 60000.0;
        measure();
    }
    for (int i = random.nextInt (4); --i >= 0;)
        act();
}

void StressTest::measure()
{
    const auto n = readNumbers();
    samples.push_back (n);
    const auto stats = app.engine.getStats();
    const auto video = app.video.getEngine().getStatus();
    juce::String line;
    for (const auto& s : { juce::String ((nowMs() - startMs) / 60000.0, 1), juce::String (actions), juce::String (n.memoryMB, 0), juce::String (n.gpuMB, 0), juce::String (n.handles), juce::String (n.gdi), juce::String (n.user), juce::String (n.threads),
                           juce::String (stats.dropouts), juce::String (video.fps, 1), juce::String (video.lateFrames), juce::String (longestGap, 0) })
        line << s.paddedLeft (' ', 9);
    log.appendText (line + "\n");
    longestGap = 0.0;
}
}
