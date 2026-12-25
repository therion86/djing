#include "core/ControlCatalog.h"
#include "diagnostics/PerformanceMonitor.h"
#include "settings/SettingsManager.h"
#include "ui/LayoutEngine.h"
#include <limits>
#include <thread>

using namespace dj;

struct RegistryTests : juce::UnitTest
{
    RegistryTests() : UnitTest ("ControlRegistry") {}

    void runTest() override
    {
        beginTest ("Werte werden begrenzt und gerundet");
        ControlRegistry r;
        registerAllControls (r);
        auto& pitch = r.get ("deck.1.pitch");
        pitch.set (5.0);                                     expectEquals (pitch.get(), 1.0);
        pitch.set (std::numeric_limits<double>::quiet_NaN()); expectEquals (pitch.get(), 1.0);
        auto& type = r.get ("fx.1.type");
        type.set (2.6);                                      expectEquals (type.get(), 3.0);
        auto& play = r.get ("deck.1.play");
        play.set (0.7);                                      expectEquals (play.get(), 1.0);

        beginTest ("Listener nur im Dispatch und nur bei Aenderung");
        r.dispatchChanges();
        int calls = 0;
        auto sub = r.subscribe ("mixer.master", [&] (double) { ++calls; });
        auto& master = r.get ("mixer.master");
        master.set (0.3);    expectEquals (calls, 0);
        r.dispatchChanges(); expectEquals (calls, 1);
        master.set (0.3);
        r.dispatchChanges(); expectEquals (calls, 1);
        sub.reset();
        master.set (0.4);
        r.dispatchChanges(); expectEquals (calls, 1);

        beginTest ("Abo darf sich im Callback selbst beenden");
        ControlRegistry::Subscription self;
        self = r.subscribe ("mixer.master", [&] (double) { ++calls; self.reset(); });
        master.set (0.5); r.dispatchChanges();
        master.set (0.6); r.dispatchChanges();
        expectEquals (calls, 2);

        beginTest ("Endwert kommt trotz paralleler Schreiber an");
        double seen = -1.0;
        auto sub2 = r.subscribe ("mixer.master", [&] (double v) { seen = v; });
        std::atomic<bool> done { false };
        std::thread writer ([&] { for (int i = 0; i <= 200000; ++i) master.set (i / 200000.0); done = true; });
        while (! done) r.dispatchChanges();
        writer.join();
        r.dispatchChanges();
        expectEquals (seen, 1.0);

        beginTest ("Nichts gilt ohne ausfuehrendes Modul als fertig");
        for (auto& c : r.all()) expect (! c->isImplemented());
        expectEquals (r.markImplemented ("ui.*"), 10);
        expect (! r.get ("deck.1.play").isImplemented());

        beginTest ("Doppelte und unbekannte IDs werden abgelehnt");
        expectThrows (r.add ({ "deck.1.play", "x" }));
        expectThrows (r.get ("gibt.es.nicht"));
    }
};

struct SettingsTests : juce::UnitTest
{
    SettingsTests() : UnitTest ("SettingsManager") {}

    void runTest() override
    {
        const auto dir = juce::File::createTempFile ("djing-test");
        const auto file = dir.getChildFile ("settings.json");

        beginTest ("Speichern und Laden");
        {
            SettingsManager s (file);
            s.set ("ui.scale", 1.25);
            s.set ("name", juce::String::fromUTF8 ("Größe"));
            expect (s.save().wasOk());
            s.set ("ui.scale", 1.5);
        }   // Destruktor speichert offene Aenderungen
        {
            SettingsManager s (file);
            expectEquals ((double) s.get ("ui.scale", 1.0), 1.5);
            expectEquals (s.get ("name", "").toString(), juce::String::fromUTF8 ("Größe"));
            expect (s.getLoadWarning().isEmpty());
        }

        beginTest ("Beschaedigte Datei faellt auf Sicherung zurueck");
        file.replaceWithText ("{ kaputt");
        {
            SettingsManager s (file);
            expectEquals ((double) s.get ("ui.scale", 1.0), 1.25);
            expect (s.getLoadWarning().isNotEmpty());
            expect (file.getSiblingFile ("settings.json.defekt").existsAsFile());
        }

        beginTest ("Ohne Sicherung gelten Standardwerte");
        file.replaceWithText ("[]");
        file.getSiblingFile ("settings.json.bak").deleteFile();
        {
            SettingsManager s (file);
            expectEquals ((double) s.get ("ui.scale", 1.0), 1.0);
            expect (s.getLoadWarning().isNotEmpty());
        }
        dir.deleteRecursively();
    }
};

struct LayoutTests : juce::UnitTest
{
    LayoutTests() : UnitTest ("LayoutEngine") {}

    void runTest() override
    {
        beginTest ("Keine Ueberlappung in allen Kombinationen und Groessen");
        const juce::Point<int> sizes[] { { minWindowWidth, minWindowHeight }, { 1080, 1920 }, { 1366, 768 }, { 1920, 1080 }, { 3840, 2160 } };
        for (auto size : sizes)
            for (int bits = 0; bits < 64; ++bits)
                for (int lower : { 0, 300, 5000 })
                {
                    LayoutState s;
                    s.fourDecks = (bits & 1) != 0; s.mixer = (bits & 2) != 0; s.effects = (bits & 4) != 0;
                    s.library = (bits & 8) != 0;   s.video = (bits & 16) != 0; s.waves = (bits & 32) != 0; s.lowerHeight = lower;
                    const juce::Rectangle<int> bounds (size.x, size.y);
                    const auto l = computeLayout (bounds, s);

                    juce::Array<juce::Rectangle<int>> used;
                    for (auto rect : { l.topBar, l.statusBar, l.effects, l.waves, l.mixer, l.library, l.video, l.lowerSplitter,
                                       l.videoSplitter, l.decks[0], l.decks[1], l.decks[2], l.decks[3] })
                        if (! rect.isEmpty())
                        {
                            expect (bounds.contains (rect));
                            for (auto& other : used) expect (! rect.intersects (other));
                            used.add (rect);
                        }

                    expect (l.waves.isEmpty() || s.waves);
                    if (size.y >= 768) expect (l.waves.isEmpty() != s.waves);
                    expect (l.waves.isEmpty() || l.waves.getHeight() >= 34 * (s.fourDecks ? 4 : 2));
                    if (size.y == 1080 && lower == 300 && s.waves && ! s.fourDecks) expect (l.waves.getHeight() >= 220, "parallele Wellen zu flach: " + l.waves.toString());
                    expect (l.library.isEmpty() != s.library && l.video.isEmpty() != s.video);
                    for (int d = 0; d < (s.fourDecks ? 4 : 2); ++d)
                        expect (l.decks[(size_t) d].getWidth() >= 240 && l.decks[(size_t) d].getHeight() >= 160,
                                "Deck zu klein: " + l.decks[(size_t) d].toString());
                }
    }
};

struct PerformanceTests : juce::UnitTest
{
    PerformanceTests() : UnitTest ("PerformanceMonitor") {}

    void runTest() override
    {
        beginTest ("Liefert plausible Messwerte unter Last");
        PerformanceMonitor m;
        const auto end = juce::Time::getMillisecondCounterHiRes() + 200.0;
        while (juce::Time::getMillisecondCounterHiRes() < end) {}
        const auto s = m.update();
        expect (s.cpu > 0.0 && s.cpu <= 1.0);
        expect (s.memoryMB > 1.0);
    }
};

static RegistryTests registryTests;
static SettingsTests settingsTests;
static LayoutTests layoutTests;
static PerformanceTests performanceTests;
