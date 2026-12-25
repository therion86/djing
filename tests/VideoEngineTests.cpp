#include "Rig.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include "library/MusicLibrary.h"
#include "video/VideoManager.h"
#include <iostream>

bool writeNumberedVideo (const juce::File&, int frames, UINT32 w = 640, UINT32 h = 360, UINT32 fps = 30, UINT32 rotation = 0);

using namespace dj;

/** Rechnet Audio in Echtzeit wie ein Gerät, damit Positionen und Uhrzeit zusammenpassen. */
struct LiveAudio : juce::Thread
{
    explicit LiveAudio (AudioEngine& e) : Thread ("Testaudio"), engine (e) { startThread (Priority::high); }
    ~LiveAudio() override { stopThread (2000); }
    void run() override
    {
        std::array<std::vector<float>, 4> data;
        float* out[4];
        for (size_t i = 0; i < 4; ++i) { data[i].resize (480); out[i] = data[i].data(); }
        const double start = juce::Time::getMillisecondCounterHiRes();
        for (std::int64_t n = 0; ! threadShouldExit(); ++n)
        {
            engine.process (out, 4, 480);
            while (juce::Time::getMillisecondCounterHiRes() < start + (double) n * 10.0) juce::Thread::sleep (1);
        }
    }
    AudioEngine& engine;
};

/** Von Hand eingestelltes Video mit allem, was die Datenbank behalten muss. */
static SongVideo adjusted (const juce::File& f)
{
    SongVideo v { f, -2.0, 0.5, 0.0, true };
    v.speed = 1.0166;
    v.cuts = { { 25.5, 28.06 }, { 53.25, 56.157 } };
    v.fit = SongVideo::Fit::manual;
    return v;
}

struct VideoEngineTests : juce::UnitTest
{
    VideoEngineTests() : UnitTest ("Video-Engine") {}

    static int number (const juce::Image& i)
    {
        int n = 0;
        for (int bit = 0; bit < 8 && i.isValid(); ++bit) n |= (i.getPixelAt ((bit * 2 + 1) * i.getWidth() / 16, i.getHeight() / 2).getBrightness() > 0.5f ? 1 : 0) << bit;
        return i.isValid() ? n : -1;
    }
    template <typename F> bool waitFor (F f, int ms = 4000)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (! f() && juce::Time::getMillisecondCounter() < end) juce::Thread::sleep (5);
        return f();
    }

    void runTest() override
    {
        const MediaFoundationScope mf;
        const auto dir = juce::File::createTempFile ("djingvideo");
        dir.createDirectory();
        const auto a = dir.getChildFile ("a.mp4"), white = dir.getChildFile ("weiss.png"), red = dir.getChildFile ("rot.png");
        beginTest ("Vorbereitung");
        expect (writeNumberedVideo (a, 240));
        for (auto& [f, c] : { std::pair { white, juce::Colours::white }, { red, juce::Colour (0xffff0000) } })
        {
            juce::Image i (juce::Image::RGB, 64, 36, false);
            i.clear (i.getBounds(), c);
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (i, out);
        }

        testing::Rig rig;
        auto track = testing::makeTrack (44100.0, 60.0, [] (double) { return 0.1f; });
        track->meta.bpm = 120.0;
        rig.engine->deck (0).setTrack (track);
        rig.run (480);
        LiveAudio audio (*rig.engine);
        {
            VideoEngine video (rig.registry, *rig.engine);
            juce::String message;
            auto scene = std::make_shared<VideoScene>();
            scene->width = 1280;
            scene->height = 720;
            scene->decks[0] = { track, { SongVideo { a, 1.0, 0.0, 0.0, true } }, 1, 0 };
            scene->clips[0][0].file = red;
            scene->clips[1][2].file = a;
            scene->clips[1][2].beats = 16;
            video.setScene (scene);
            video.shownDeck = 0;
            rig.c ("video.transition.time").set (0.0);

            beginTest ("Ohne Anzeige ruht die Engine");
            juce::Thread::sleep (300);
            expect (! video.getStatus().live.isValid() && video.getStatus().fps == 0.0);

            video.setPreviewVisible (true);
            const auto position = [&] { const auto p = rig.engine->deck (0).getPosition(); return (p.frame + p.framesPerSecond * juce::jlimit (0.0, 0.1, (juce::Time::getMillisecondCounterHiRes() - p.timeMs) * 0.001)) / 44100.0; };
            // Größte Abweichung zwischen Songposition und gezeigtem Bild
            const auto follow = [&] (const juce::String& what, int ms, double offset, double period = 8.0)
            {
                double worst = 0.0, sum = 0.0;
                int n = 0;
                const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
                while (juce::Time::getMillisecondCounter() < end)
                {
                    const auto s = video.getStatus();
                    const double want = position() - offset, got = s.deckTime[0];
                    double off = std::fmod (want - got + 800.0, period);
                    off = juce::jmin (off, period - off);
                    worst = juce::jmax (worst, s.deckReady[0] ? off : 9.0);
                    sum += off;
                    ++n;
                    juce::Thread::sleep (7);
                }
                logMessage ("  " + what + ": mittlere Abweichung " + juce::String (sum / n * 1000.0, 0) + " ms, groesste " + juce::String (worst * 1000.0, 0) + " ms");
                expect (worst < 0.12 && sum / n < 0.06, what);
            };

            beginTest ("Songvideo folgt Start, Tempo, Loop und Spruengen");
            juce::Thread::sleep (300);
            expect (! video.getStatus().deckReady[0], "vor dem Einsatz ist kein Bild da");
            rig.engine->deck (0).seek (44100.0 * 3.0);
            rig.c ("deck.1.play").set (1.0);
            expect (waitFor ([&] { return video.getStatus().deckReady[0]; }));
            juce::Thread::sleep (200);
            follow ("Tempo 100 %", 1500, 1.0);
            const auto live = video.getStatus().live;
            expect (live.isValid() && std::abs (number (live) - juce::roundToInt ((position() - 1.0) * 30.0) % 240) < 8, "Live-Bild zeigt das Songvideo: " + juce::String (number (live)));
            rig.c ("deck.1.pitch").set (1.0);
            juce::Thread::sleep (300);
            follow ("Tempo 108 %", 1500, 1.0);
            rig.engine->deck (0).seek (44100.0 * 20.0);
            juce::Thread::sleep (300);
            follow ("nach Sprung", 1000, 1.0);
            rig.c ("deck.1.loop.active").set (1.0);
            juce::Thread::sleep (300);
            expect (rig.engine->deck (0).getPosition().loopActive > 0.5);
            follow ("im Loop", 5000, 1.0, 2.0);          // Loop: 4 Beats = 2 s
            rig.c ("deck.1.loop.active").set (0.0);
            rig.c ("deck.1.play").set (0.0);
            juce::Thread::sleep (300);
            follow ("angehalten", 300, 1.0);

            beginTest ("Clip starten, Deckkraft, Crossfader, Blackout, leeren");
            const auto colour = [&] { const auto s = video.getStatus(); return s.live.isValid() ? s.live.getPixelAt (5, 5) : juce::Colour(); };
            const auto isRed = [&] { const auto c = colour(); return c.getRed() > 240 && c.getGreen() < 15 && c.getBlue() < 15; };
            video.trigger (0, 0);
            expect (waitFor ([&] { return video.getStatus().active[0] == 0 && isRed(); }), "Clip");
            rig.c ("video.layer.1.opacity").set (0.0);
            expect (waitFor ([&] { return ! isRed(); }), "Deckkraft 0");
            rig.c ("video.layer.1.opacity").set (1.0);
            rig.c ("video.layer.1.side").set (0.0);
            rig.c ("video.crossfader").set (1.0);
            expect (waitFor ([&] { return ! isRed(); }), "Crossfader blendet Seite A aus");
            rig.c ("video.crossfader").set (-1.0);
            expect (waitFor (isRed), "Crossfader auf A");
            rig.c ("video.blackout").set (1.0);
            expect (waitFor ([&] { return colour().getBrightness() < 0.02f && video.getStatus().live.isValid(); }), "Blackout");
            rig.c ("video.blackout").set (0.0);
            expect (waitFor (isRed));
            video.trigger (0, -1);
            expect (waitFor ([&] { return video.getStatus().active[0] == -1 && ! isRed(); }), "leeren");
            video.trigger (0, 5);
            juce::Thread::sleep (100);
            expect (video.getStatus().active[0] == -1, "leere Zelle bewirkt nichts");

            beginTest ("Clip laeuft beatgenau: 16 Beats je Durchlauf bei 129,6 BPM");
            rig.c ("deck.1.play").set (1.0);
            rig.c ("video.quantize").set (1.0);
            rig.c ("video.song.opacity").set (0.0);
            video.trigger (1, 2);
            expect (waitFor ([&] { return video.getStatus().active[1] == 2; }));
            juce::Thread::sleep (400);
            const int n1 = number (video.getStatus().live);
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            juce::Thread::sleep (2000);
            const int n2 = number (video.getStatus().live);
            const double beats = (juce::Time::getMillisecondCounterHiRes() - t1) * 0.001 * 129.6 / 60.0;
            logMessage ("  Bild " + juce::String (n1) + " -> " + juce::String (n2) + ", erwartet +" + juce::String (beats / 16.0 * 240.0, 1));
            expect (std::abs ((n2 - n1 + 240) % 240 - beats / 16.0 * 240.0) < 6.0);
            video.trigger (1, -1);
            rig.c ("video.song.opacity").set (1.0);

            beginTest ("Mehrere Videos je Song wechseln automatisch, Ersatzbild ohne Songvideo");
            rig.engine->deck (0).seek (0.0);
            auto more = std::make_shared<VideoScene> (*scene);
            more->decks[0].videos = { SongVideo { red }, SongVideo { white } };
            more->decks[0].revision = 2;
            more->fallback = white;
            rig.c ("video.autoswitch").set (1.0);
            video.setScene (more);
            expect (waitFor ([&] { return isRed() && video.getStatus().deckIndex[0] == 0; }), "erstes Video");
            rig.engine->deck (0).seek (44100.0 * 9.0);
            expect (waitFor ([&] { return colour() == juce::Colours::white && video.getStatus().deckIndex[0] == 1; }), "nach 16 Beats das zweite");
            rig.engine->deck (0).seek (44100.0 * 1.0);
            expect (waitFor ([&] { return isRed(); }), "Sprung zurueck, erstes Video");
            auto none = std::make_shared<VideoScene> (*more);
            none->decks[0].videos.clear();
            none->decks[0].revision = 3;
            video.setScene (none);
            expect (waitFor ([&] { return colour() == juce::Colours::white; }), "Ersatzbild");

            beginTest ("Titel im Videobild, 4K-Umschaltung, Ruhe nach dem Schliessen");
            auto titled = std::make_shared<VideoScene> (*none);
            titled->fallback = red;
            titled->titleText = { "Interpret", "Titel", {} };
            titled->titleRevision = 1;
            titled->width = 3840;
            titled->height = 2160;
            rig.c ("video.titles").set (1.0);
            video.setScene (titled);
            const auto brightPixels = [&] { const auto i = video.getStatus().live; int n = 0; for (int y = 0; y < i.getHeight(); ++y) for (int x = 0; x < i.getWidth(); ++x) n += i.getPixelAt (x, y).getGreen() > 200 ? 1 : 0; return n; };
            expect (waitFor ([&] { return isRed() && brightPixels() > 50; }), "Text sichtbar");
            auto s = video.getStatus();
            juce::Thread::sleep (1500);
            s = video.getStatus();
            logMessage ("  4K: " + juce::String (s.fps, 1) + " Bilder/s nur fuer die Vorschau, " + juce::String (s.renderMs, 2) + " ms je Bild");

            beginTest ("Mapping: Bild eines Ausgangs fuer den Editor, Testbild, breites Videobild");
            auto mapped = std::make_shared<VideoScene> (*titled);
            mapped->width = 2560;
            mapped->height = 720;
            mapped->outputs.assign (2, {});
            mapped->outputs[1].width = 1080;
            mapped->outputs[1].height = 1920;
            mapped->outputs[1].screen.slices.emplace_back();
            mapped->outputs[1].screen.slices[0].corners = { MapPoint { 0.0f, 0.5f }, { 1.0f, 0.5f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
            video.setScene (mapped);
            video.setPreviewVisible (false);
            video.setMappingView (1);
            expect (waitFor ([&]
            {
                const auto st = video.getStatus();
                return st.mappedOutput == 1 && st.mapped.getWidth() == 360 && st.mapped.getHeight() == 640 && st.mapped.getPixelAt (20, 100).getBrightness() < 0.02f && st.mapped.getPixelAt (20, 340).getRed() > 240;
            }), "Flaeche in der unteren Haelfte");
            rig.c ("video.testpattern").set (3.0);
            expect (waitFor ([&] { return video.getStatus().mapped.getPixelAt (180, 480).getBrightness() > 0.98f && video.getStatus().mapped.getPixelAt (20, 340).getGreen() > 250; }), "Testbild");
            rig.c ("video.testpattern").set (0.0);
            video.setMappingView (-1);
            expect (waitFor ([&] { return ! video.getStatus().live.isValid(); }), "Ruhe");
        }
        expect (ClipPlayer::waitForThreads (3000));
        dir.deleteRecursively();
    }
};
static VideoEngineTests videoEngineTests;

struct VideoManagerTests : juce::UnitTest
{
    VideoManagerTests() : UnitTest ("Video-Verwaltung") {}

    template <typename F> bool pumpUntil (F f, int ms = 10000)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (! f() && juce::Time::getMillisecondCounter() < end) juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        return f();
    }

    void runTest() override
    {
        const MediaFoundationScope mf;
        beginTest ("Namen vergleichen");
        expectEquals (VideoManager::normalised ("Artist - Titel (Official Video) [4K]"), juce::String ("artist titel"));
        expectEquals (VideoManager::normalised ("artist_titel"), juce::String ("artist titel"));
        expectEquals (VideoManager::normalised ("(Intro)"), juce::String ("intro"));
        expectEquals (VideoManager::normalised (T8 ("Für Älice")), T8 ("für älice"));

        const auto dir = juce::File::createTempFile ("djingvm");
        const auto music = dir.getChildFile ("musik"), films = dir.getChildFile ("filme");
        music.createDirectory();
        films.getChildFile ("sub").createDirectory();
        const auto wav = [&] (const juce::String& base)
        {
            const auto f = music.getChildFile (base + ".wav");
            juce::AudioBuffer<float> x (2, 48000 * 4);
            juce::Random r (base.hashCode());
            for (int i = 0; i < x.getNumSamples(); ++i) { x.setSample (0, i, r.nextFloat() * 0.2f); x.setSample (1, i, 0.0f); }
            std::unique_ptr<juce::OutputStream> s = f.createOutputStream();
            if (auto w = juce::WavAudioFormat().createWriterFor (s, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16))) w->writeFromAudioSampleBuffer (x, 0, x.getNumSamples());
            return f;
        };
        const auto one = wav ("Eins"), two = wav ("DJ Zwei - Zweiter"), three = wav ("Drei");
        const auto oneVideo = music.getChildFile ("Eins.mp4"), twoVideo = films.getChildFile ("sub/dj zwei - zweiter (Official Video).mp4"), other = films.getChildFile ("anderes.mp4");
        expect (writeNumberedVideo (oneVideo, 30, 320, 180));
        oneVideo.copyFileTo (twoVideo);
        oneVideo.copyFileTo (other);

        testing::Rig rig;
        SettingsManager settings (dir.getChildFile ("settings.json"));
        std::int64_t id = 0;
        {
            MusicLibrary library (dir.getChildFile ("library.db"));
            TrackLoader loader (*rig.engine, rig.registry, &library);
            NowPlaying title (rig.registry, *rig.engine, loader, library, settings);
            VideoManager video (rig.registry, *rig.engine, loader, library, settings, title);
            juce::String message;
            video.onMessage = [&] (const juce::String& m) { message = m; };
            const auto load = [&] (int d, const juce::File& f)
            {
                loader.load (d, f);
                expect (pumpUntil ([&] { return loader.getTrack (d) != nullptr && loader.getTrack (d)->file == f && ! loader.isLoading (d) && ! video.getDeckState (d).searching; }), "laden " + f.getFileName());
                pumpUntil ([] { return false; }, 250);
                expect (pumpUntil ([&] { return ! video.getDeckState (d).searching; }));
            };
            const auto shows = [&] (int d, const juce::File& f) { const auto& s = video.getDeckState (d); return s.videos.size() == 1 && s.videos[0].file == f; };

            beginTest ("Automatische Zuordnung: gleicher Name daneben, dann Videoordner, sonst keines");
            load (0, one);
            expect (shows (0, oneVideo) && video.getDeckState (0).origin == VideoManager::Origin::automatic);
            load (1, two);
            expect (video.getDeckState (1).videos.empty());
            video.setVideoFolder (films);
            expect (pumpUntil ([&] { return ! video.isScanning() && shows (1, twoVideo); }), "Fund im Videoordner");
            expectEquals (video.getFolderCount(), 2);
            load (2, three);
            expect (video.getDeckState (2).videos.empty() && video.getDeckState (2).origin == VideoManager::Origin::none);

            beginTest ("V in der Bibliothek und feste Zuordnung vom Deck aus");
            id = loader.getTrack (0)->libraryId;
            const auto unloaded = wav ("Vier");
            oneVideo.copyFileTo (music.getChildFile ("Vier.mp4"));
            const auto fourth = library.importNow (unloaded);
            const auto counts = [&] (std::int64_t t, int n, bool automatic) { const auto v = library.countVideos (t); return v.count == n && v.automatic == automatic; };
            expect (pumpUntil ([&] { return counts (fourth, 1, true); }), "ohne Laden gefunden");
            const auto second = loader.getTrack (1)->libraryId, third = loader.getTrack (2)->libraryId;
            expect (counts (id, 1, true) && counts (second, 1, true) && counts (third, 0, false));
            video.assignToDeck (2, other);
            expect (shows (2, other) && video.getDeckState (2).origin == VideoManager::Origin::assigned && counts (third, 1, false));
            load (2, one);
            load (2, three);
            expect (shows (2, other), "nach erneutem Laden wieder da");
            expectEquals (library.query (MusicLibrary::View::all, 0, {}, MusicLibrary::Column::video, true).front(), third);
            video.removeFromSong (2, other);
            expect (pumpUntil ([&] { return ! video.getDeckState (2).searching && video.getDeckState (2).videos.empty(); }) && counts (third, 0, false));

            beginTest ("Von Hand zuordnen, uebersteuern, bewusst ohne Video");
            library.setVideos (id, std::vector<SongVideo> { SongVideo { other, 1.5, 0.25, 3.0, false } });
            expect (pumpUntil ([&] { return shows (0, other); }) && video.getDeckState (0).origin == VideoManager::Origin::assigned);
            expect (video.getDeckState (0).videos[0].offset == 1.5 && ! video.getDeckState (0).videos[0].loop);
            video.setOverride (0, twoVideo);
            expect (shows (0, twoVideo) && video.getDeckState (0).origin == VideoManager::Origin::override_);
            video.setOverride (0, {});
            expect (shows (0, other));
            video.setOverride (0, one);
            expect (shows (0, other) && message.isNotEmpty(), "Tondatei ist kein Video");
            video.addSongVideos (id, { twoVideo, twoVideo, one });
            expect (pumpUntil ([&] { return video.getDeckState (0).videos.size() == 2; }));
            library.setVideos (id, std::vector<SongVideo>());
            expect (pumpUntil ([&] { return video.getDeckState (0).videos.empty(); }));
            library.setVideos (id, std::nullopt);
            expect (pumpUntil ([&] { return shows (0, oneVideo); }), "wieder automatisch");
            SongVideo full { other, 1.25, 0.5, 2.0, false };
            full.speed = 1.0166; full.cuts = { { 25.5, 28.06 }, { 53.25, 56.157 } }; full.fit = SongVideo::Fit::manual;
            library.setVideos (id, std::vector<SongVideo> { full });
            const auto back = library.getVideos (id);
            expect (back.has_value() && back->size() == 1 && back->front() == full, "Tempo und Schnitte bleiben gespeichert");
            auto found = SongVideo { other, -2.2 };
            found.speed = 1.0166; found.cuts = full.cuts; found.fit = SongVideo::Fit::automatic;
            library.setVideoFit (id, found);
            expect (library.getVideoFit (id, other) == found && ! library.getVideoFit (id, one).has_value());
            expect (video.fitted (id, one, SongVideo { other, 3.0 }).offset == 3.0, "Handarbeit bleibt unangetastet");
            library.setVideos (id, std::vector<SongVideo> { adjusted (other) });

            beginTest ("Clip-Matrix: mehrere Dateien, tauschen, Vorschaubild");
            video.setClips (0, 6, { oneVideo, one, other, twoVideo });
            expect (video.getClip (0, 6).file == oneVideo && video.getClip (0, 7).file == other);
            video.swapClips (0, 6, 2, 1);
            auto c = video.getClip (2, 1);
            c.beats = 8; c.in = 0.1; c.speed = 0.5;
            video.setClip (2, 1, c);
            expect (video.getClip (0, 6).isEmpty());
            expect (pumpUntil ([&] { return video.getThumbnail (other).isValid(); }) && dir.getChildFile ("thumbs").getNumberOfChildFiles (juce::File::findFiles) >= 1);

            beginTest ("Crossfader koppeln");
            rig.c ("mixer.crossfader").set (0.5);
            rig.registry.dispatchChanges();
            expect (rig.c ("video.crossfader").get() == 0.0);
            rig.c ("video.crossfader.link").set (1.0);
            rig.registry.dispatchChanges();
            expect (rig.c ("video.crossfader").get() == 0.5);
            rig.c ("mixer.crossfader").set (-1.0);
            rig.registry.dispatchChanges();
            expect (rig.c ("video.crossfader").get() == -1.0);

            beginTest ("Mapping: Ausgaenge, Presets und Umschalten");
            auto m = video.getMapping();
            m.screens.resize (2);
            m.screens[0].monitor = "A";
            m.screens[1].monitor = "B";
            mapping::spreadAcross (m.screens, 0.1f);
            video.setMapping (m);
            video.setMonitor ("B", 0);
            expect (video.getMonitor (0) == "B" && video.getMonitor (1) == "A" && video.usesMonitor ("A") && ! video.usesMonitor ("C"), "belegte Monitore tauschen");
            video.savePreset ("Eins");
            expect (! video.isPresetModified());
            m.screens.resize (1);
            m.screens[0].slices[0].setGridSize (4, 4);
            m.screens[0].slices[0].gridPoint (2, 2) = { 0.61f, 0.43f };
            video.setMapping (m);
            expect (video.isPresetModified() && video.getPreset() == "Eins");
            video.savePreset ("Zwei");
            for (const char* expected : { "Eins", "Zwei", "Eins" })
            {
                rig.c ("video.mapping.next").set (1.0);
                rig.registry.dispatchChanges();
                rig.c ("video.mapping.next").set (0.0);
                rig.registry.dispatchChanges();
                expect (video.getPreset() == expected && ! video.isPresetModified(), video.getPreset());
            }
            expect (video.getMapping().screens.size() == 2);
            video.savePreset ("Weg");
            video.deletePreset ("Weg");
            video.loadPreset ("Zwei");
            video.setSize (3840, 1080);
        }
        settings.save();

        beginTest ("Nach Neustart ist alles wieder da");
        SettingsManager again (dir.getChildFile ("settings.json"));
        MusicLibrary library (dir.getChildFile ("library.db"));
        TrackLoader loader (*rig.engine, rig.registry, &library);
        NowPlaying title (rig.registry, *rig.engine, loader, library, again);
        VideoManager video (rig.registry, *rig.engine, loader, library, again, title);
        const auto c = video.getClip (2, 1);
        expect (c.file == oneVideo && c.beats == 8 && c.in == 0.1 && c.speed == 0.5 && c.loop && video.getClip (0, 7).file == other && video.getVideoFolder() == films);
        expect (video.getPresetNames() == juce::StringArray { "Eins", "Zwei" } && video.getPreset() == "Zwei" && ! video.isPresetModified() && video.getSize() == juce::Point<int> (3840, 1080), "Mapping-Presets");
        expect (video.getMapping().screens[0].slices[0].grid[12] == MapPoint (0.61f, 0.43f), "Mapping");
        const auto v = library.getVideos (id);
        expect (v.has_value() && v->size() == 1 && (*v)[0] == adjusted (other));
        library.remove ({ id });
        expect (! library.getVideos (id).has_value());
        pumpUntil ([&] { return ! video.isScanning(); });
        dir.deleteRecursively();
    }
};
static VideoManagerTests videoManagerTests;

/** --video-load <Songvideo> <Clip> <Monitor|-> <Sekunden>: vier Songvideos, drei Clip-Layer mit Effekten, echte Ausgabe. */
int runVideoLoadTool (const juce::StringArray& args)
{
    const MediaFoundationScope mf;
    testing::Rig rig;
    auto scene = std::make_shared<VideoScene>();
    for (int d = 0; d < numDecks; ++d)
    {
        auto track = testing::makeTrack (44100.0, 300.0, [] (double) { return 0.1f; });
        track->meta.bpm = 128.0;
        rig.engine->deck (d).setTrack (track);
        scene->decks[(size_t) d] = { track, { SongVideo { juce::File (args[1]) } }, (std::uint32_t) d + 1, 0 };
    }
    for (int l = 0; l < numVideoLayers; ++l)
    {
        scene->clips[(size_t) l][0].file = juce::File (args[2]);
        rig.c (layerId (l, "scale")).set (-0.4);
        rig.c (layerId (l, "x")).set (l * 0.6 - 0.6);
        rig.c (layerId (l, "fx")).set (l == 0 ? 8.0 : l == 1 ? 7.0 : 5.0);
        rig.c (layerId (l, "blend")).set (l == 0 ? 0.0 : 3.0);
    }
    rig.run (480);
    for (int d = 0; d < numDecks; ++d) rig.c (deckId (d, "play")).set (1.0);
    // Mehrere Monitore durch Komma getrennt; das Bild wird mit weichen Kanten verteilt.
    if (args[3] != "-")
    {
        std::vector<MappingScreen> screens;
        for (auto& name : juce::StringArray::fromTokens (args[3], ",", "")) { screens.emplace_back(); screens.back().monitor = name; }
        if (screens.size() > 1) mapping::spreadAcross (screens, 0.15f);
        for (auto& s : screens) scene->outputs.push_back ({ s });
    }
    LiveAudio audio (*rig.engine);
    VideoEngine video (rig.registry, *rig.engine);
    video.setScene (scene);
    video.shownDeck = 0;
    video.setPreviewVisible (true);
    if (args[3] != "-") rig.c ("video.output").set (1.0);
    int lateAtStart = 0;
    for (int s = 0; s < args[4].getIntValue(); ++s)
    {
        // Clips einzeln im laufenden Betrieb starten
        if (s >= 4 && s % 2 == 0) video.trigger ((s / 2) % numVideoLayers, 0);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1000);
        if (s % 3 == 2) video.shownDeck = (s / 3) % numDecks;
        const auto st = video.getStatus();
        if (s == 2) lateAtStart = st.lateFrames;
        std::cout << s + 1 << " s: " << juce::String (st.fps, 1) << " Bilder/s, CPU " << juce::String (st.renderMs, 2) << " ms je Bild, zu spaet seit Sekunde 3: " << (s < 2 ? 0 : st.lateFrames - lateAtStart)
                  << ", aktive Clips " << (st.active[0] == 0) + (st.active[1] == 0) + (st.active[2] == 0) << std::endl;
    }
    return 0;
}
