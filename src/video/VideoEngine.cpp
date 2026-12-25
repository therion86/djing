#include "VideoEngine.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include <windows.h>

namespace dj
{
namespace
{
/** Regler einer Ebene, einmal nachgeschlagen. */
struct LookControls
{
    LookControls (ControlRegistry& r, int level)
        : opacity (get (r, level, "opacity")), blend (get (r, level, "blend")), scale (get (r, level, "scale")), x (get (r, level, "x")), y (get (r, level, "y")), rotation (get (r, level, "rotation")),
          fill (get (r, level, "fill")), brightness (get (r, level, "brightness")), contrast (get (r, level, "contrast")), saturation (get (r, level, "saturation")), hue (get (r, level, "hue")),
          effect (get (r, level, "fx")), amount (get (r, level, "fx.amount")), mask (get (r, level, "mask")), maskSize (get (r, level, "mask.size")), maskSoft (get (r, level, "mask.soft")),
          maskInvert (get (r, level, "mask.invert")) {}

    static Control& get (ControlRegistry& r, int level, const char* what) { return r.get (videoId (level, what)); }

    LayerLook read() const
    {
        LayerLook l;
        l.opacity = (float) opacity.get();
        l.blend = juce::roundToInt (blend.get());
        l.scale = (float) std::pow (4.0, scale.get());          // ein Viertel bis vierfach
        l.x = (float) x.get();
        l.y = (float) y.get();
        l.rotation = (float) rotation.get();
        l.fill = fill.isOn();
        l.brightness = (float) brightness.get();
        l.contrast = (float) contrast.get();
        l.saturation = (float) saturation.get();
        l.hue = (float) hue.get();
        l.effect = juce::roundToInt (effect.get());
        l.amount = (float) amount.get();
        l.mask = juce::roundToInt (mask.get());
        l.maskSize = (float) maskSize.get();
        l.maskSoft = (float) maskSoft.get();
        l.maskInvert = maskInvert.isOn();
        return l;
    }

    Control &opacity, &blend, &scale, &x, &y, &rotation, &fill, &brightness, &contrast, &saturation, &hue, &effect, &amount, &mask, &maskSize, &maskSoft, &maskInvert;
};
}

/** Alles, was am Grafikgerät hängt. Lebt nur, solange etwas zu sehen ist. */
struct VideoEngine::Session
{
    struct Voice
    {
        VideoClip clip;
        int column = -1;
        std::unique_ptr<ClipPlayer> player;
        double startBeat = 0.0, startTime = 0.0;
        ClipPlayer::Frame frame;
    };
    struct Layer { Voice current, previous, waiting; double mix = 1.0, armedBeat = 0.0; };
    struct DeckVideo
    {
        struct Slot { int index = -1; std::unique_ptr<ClipPlayer> player; };
        std::uint32_t revision = 0;
        Slot current, next, looped;     // looped wartet am Anfang eines Loops, damit der Rücksprung ohne Suchen gelingt
        Slot ahead;                     // wartet ebenso hinter dem nächsten Schnitt
        double aheadCut = -1.0;
        double lastSong = 0.0;
        double freeTime = 0.0;
        ClipPlayer::Frame frame;
        bool playing = false, errorReported = false;
    };

    Session (VideoEngine& e, std::shared_ptr<Gpu> g) : engine (e), registry (e.registry), gpu (std::move (g)), text (gpu->device.Get()),
        liveReader (gpu, previewWidth, previewHeight), previewReader (gpu, previewWidth, previewHeight)
    {
        for (int l = 0; l <= numVideoLayers; ++l)
            looks.emplace_back (registry, l);
        juce::String error;
        small_ = VideoCompositor::create (gpu, previewWidth, previewHeight, error);
        if (small_ == nullptr)
            engine.report ("Video: " + error);
    }

    Control& c (const char* id) const { return registry.get (id); }

    bool prepare()
    {
        if (main == nullptr || main->getHeight() != scene->height || main->getWidth() != scene->width)
        {
            juce::String error;
            main = VideoCompositor::create (gpu, scene->width, scene->height, error);
            if (main == nullptr)
                engine.report ("Video: " + error);
        }
        if (mapper == nullptr)
        {
            juce::String error;
            mapper = MappingRenderer::create (gpu, error);
            if (mapper == nullptr)
                engine.report ("Video: " + error);
        }
        return main != nullptr && small_ != nullptr && mapper != nullptr;
    }

    std::unique_ptr<ClipPlayer> open (const juce::File& f, ClipPlayer::Range r) { return std::make_unique<ClipPlayer> (gpu, f, r, juce::jmax (scene->height, scene->width * 9 / 16)); }

    /** Projektionsflächen eines Ausgangs zeichnen. */
    void drawOutput (int slot, const MappingScreen& screen, ID3D11RenderTargetView* target, int w, int h)
    {
        MappingRenderer::Source source { main->getResultView(), main->getWidth(), main->getHeight() };
        source.pattern = juce::roundToInt (c ("video.testpattern").get());
        source.level = c ("video.blackout").isOn() ? 0.0f : 1.0f;
        mapper->draw (slot, screen, source, target, w, h);
    }

    /** Bild eines Ausgangs für den Editor, höchstens 640 Punkte breit oder hoch. */
    void readMapped (int index, juce::Image& image, int& imageOutput)
    {
        if (index < 0 || index >= (int) scene->outputs.size())
        {
            mappedReader.reset();
            return;
        }
        const auto& o = scene->outputs[(size_t) index];
        const float k = 640.0f / (float) juce::jmax (o.width, o.height, 1);
        const juce::Point<int> size (juce::jmax (16, juce::roundToInt ((float) o.width * k)), juce::jmax (16, juce::roundToInt ((float) o.height * k)));
        if (mappedReader == nullptr || size != mappedSize || index != mappedIndex)
        {
            mappedReader = std::make_unique<ImageReader> (gpu, size.x, size.y);
            mappedSize = size;
            mappedIndex = index;
        }
        image = mappedReader->poll();
        imageOutput = index;
        if (auto* target = mappedReader->getTarget())
        {
            drawOutput (MappingRenderer::previewSlot + index, o.screen, target, size.x, size.y);
            mappedReader->finish();
        }
    }

    //==============================================================================
    void updateDecks (double seconds)
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        // Der Ton erklingt um die Gerätelatenz später als gerechnet, das Bild erscheint etwa einen Bildwechsel nach dem Zeichnen.
        const double shift = (scene->shiftMs + 16.0 - engine.audioLatencyMs.load()) * 0.001;
        const bool sync = c ("video.sync").isOn();
        const int beats = videosync::switchBeats (juce::roundToInt (c ("video.autoswitch").get()));
        const int master = engine.audio.getMasterDeck();
        double masterBeat = 0.0, masterTempo = 0.0;
        bool haveBeat = false;

        for (int d = 0; d < numDecks; ++d)
        {
            const auto& s = scene->decks[(size_t) d];
            auto& v = decks[(size_t) d];
            v.frame = {};
            if (v.revision != s.revision)
            {
                v = {};
                v.revision = s.revision;
            }
            if (s.track == nullptr)
                continue;

            const auto pos = engine.audio.deck (d).getPosition();
            const double fileRate = s.track->sampleRate, age = juce::jlimit (0.0, 100.0, nowMs - pos.timeMs) * 0.001;
            double song = (pos.frame + pos.framesPerSecond * (age + shift)) / fileRate;
            const double loopStart = pos.loopStart / fileRate, loopEnd = pos.loopEnd / fileRate;
            const bool looping = sync && pos.loopActive > 0.5 && loopEnd > loopStart && loopStart >= 0.0;
            if (looping && pos.frame < pos.loopEnd && song >= loopEnd)
                song = loopStart + std::fmod (song - loopEnd, loopEnd - loopStart);
            const double bpm = s.track->meta.bpm.load(), beat = (song - s.track->meta.firstBeat.load()) * bpm / 60.0;
            v.playing = std::abs (pos.framesPerSecond) > 1.0;
            if (v.playing)
                v.freeTime += seconds;
            if (v.playing && bpm > 0.0 && (! haveBeat || d == master))
            {
                haveBeat = true;
                masterBeat = beat;
                masterTempo = bpm * pos.framesPerSecond / fileRate;
            }

            const int count = (int) s.videos.size();
            const int wanted = videosync::switchedIndex (beat, beats, count, s.skip);
            if (wanted < 0)
                continue;
            const auto timeOf = [&] (const SongVideo& x) { return sync ? videosync::forSong (x, song) : videosync::Time { true, x.start + v.freeTime }; };
            const auto fetch = [&] (DeckVideo::Slot& slot) -> ClipPlayer::Frame
            {
                const auto& x = s.videos[(size_t) slot.index];
                const auto t = timeOf (x);
                const auto f = slot.player->frameAt (t.seconds);        // auch vor dem Beginn, damit das erste Bild bereitliegt
                return t.visible ? f : ClipPlayer::Frame {};
            };
            const auto load = [&] (DeckVideo::Slot& slot, int index)
            {
                const auto& x = s.videos[(size_t) index];
                slot = { index, open (x.file, { x.start, x.end, x.loop }) };
            };

            // Das nächste Video vier Schläge vorher öffnen und bis zum Wechsel mitlaufen lassen
            const int upcoming = wanted != v.current.index ? wanted : videosync::switchedIndex (beat + 4.0, beats, count, s.skip);
            if (v.current.player == nullptr)
                load (v.current, wanted);
            else if (upcoming != v.current.index && upcoming != v.next.index)
                load (v.next, upcoming);
            if (v.next.player != nullptr)
            {
                const auto f = fetch (v.next);
                if (wanted == v.next.index && (f.view != nullptr || v.next.player->getError().isNotEmpty() || (v.next.player->isReady() && ! timeOf (s.videos[(size_t) wanted]).visible)))
                {
                    v.current = std::move (v.next);
                    v.next = {};
                    v.errorReported = false;
                }
                else if (v.next.index == v.current.index)
                    v.next = {};
            }
            if (! looping || v.looped.index != v.current.index)
                v.looped = {};
            if (looping)
            {
                if (v.looped.player == nullptr)
                    load (v.looped, v.current.index);
                if (song < v.lastSong - 0.01 && song - loopStart < 0.25)
                    std::swap (v.current, v.looped);
                v.looped.player->frameAt (videosync::forSong (s.videos[(size_t) v.looped.index], loopStart).seconds);
            }
            // Nächster Schnitt: ein zweiter Dekoder steht schon an der neuen Stelle.
            const auto& shown = s.videos[(size_t) v.current.index];
            if (v.ahead.player != nullptr && (! sync || v.ahead.index != v.current.index || song < v.aheadCut - 4.0 || song > v.aheadCut + 1.0))
                v.ahead = {};
            if (v.ahead.player != nullptr && song >= v.aheadCut)
            {
                std::swap (v.current, v.ahead);
                v.ahead = {};
            }
            if (sync && v.ahead.player == nullptr)
                for (auto& cut : shown.cuts)
                    if (cut.song > song && cut.song - song < 3.0 && std::abs (cut.video - videosync::forSong (shown, cut.song - 1.0e-4).seconds) > 0.3)
                    {
                        load (v.ahead, v.current.index);
                        v.aheadCut = cut.song;
                        break;
                    }
            if (v.ahead.player != nullptr)
                v.ahead.player->frameAt (videosync::forSong (shown, v.aheadCut).seconds);
            v.lastSong = song;
            v.frame = fetch (v.current);
            if (! v.errorReported && v.current.player->getError().isNotEmpty())
            {
                v.errorReported = true;
                engine.report (v.current.player->getError());
            }
        }
        clock.advance (seconds, masterTempo, haveBeat ? &masterBeat : nullptr);
    }

    //==============================================================================
    void trigger (int l, int column)
    {
        auto& layer = layers[(size_t) l];
        if (column < 0)
        {
            layer.waiting = {};
            if (layer.current.player != nullptr)
                begin (layer, {});
            return;
        }
        const auto& clip = scene->clips[(size_t) l][(size_t) column];
        if (clip.isEmpty())
            return;
        layer.waiting = { clip, column, open (clip.file, { clip.in, clip.out, clip.loop }) };
        layer.armedBeat = std::floor (clock.get());
    }

    void begin (Layer& layer, Voice&& next)
    {
        // Läuft noch eine Überblendung, bleibt das deutlichere der beiden Bilder stehen.
        if (layer.mix >= 0.5 || layer.previous.player == nullptr)
            layer.previous = std::move (layer.current);
        layer.current = std::move (next);
        layer.mix = 0.0;
    }

    void updateLayer (int l, double seconds)
    {
        auto& layer = layers[(size_t) l];
        const double beat = clock.get();
        const auto fetch = [&] (Voice& v)
        {
            v.frame = {};
            if (v.player == nullptr)
                return;
            const double end = v.clip.out > v.clip.in ? juce::jmin (v.clip.out, juce::jmax (v.clip.in, v.player->getDuration())) : v.player->getDuration();
            const double length = juce::jmax (0.05, end - v.clip.in);
            const double t = v.clip.beats > 0 ? (beat - v.startBeat) / v.clip.beats * length : (time - v.startTime) * v.clip.speed;
            v.frame = v.player->frameAt (v.clip.in + t);
        };

        if (auto& w = layer.waiting; w.player != nullptr)
        {
            w.frame = w.player->frameAt (w.clip.in);
            if (w.player->getError().isNotEmpty())
            {
                engine.report (w.player->getError());
                w = {};
            }
            else if (w.frame.view != nullptr && (! c ("video.quantize").isOn() || std::floor (beat) > layer.armedBeat))
            {
                w.startBeat = c ("video.quantize").isOn() ? std::floor (beat) : beat;
                w.startTime = time;
                begin (layer, std::move (w));
                w = {};
            }
        }
        const double fade = registry.get (layerId (l, "fade")).get();
        layer.mix = fade < 0.01 ? 1.0 : juce::jmin (1.0, layer.mix + seconds / fade);
        fetch (layer.previous);
        fetch (layer.current);
        if (layer.mix >= 1.0)
            layer.previous = {};
        // Clip ohne Schleife ist durch
        if (layer.current.player != nullptr && layer.current.frame.view == nullptr && layer.mix >= 1.0)
            layer.current = {};
    }

    //==============================================================================
    int deckOnSide (bool right) const
    {
        int best = -1;
        double bestScore = 0.0;
        for (int d = 0; d < numDecks; ++d)
        {
            const int side = juce::roundToInt (registry.get (channelId (d, "xfader")).get());
            if ((side == 1 ? d % 2 == 1 : side == 2) != right || scene->decks[(size_t) d].track == nullptr)
                continue;
            const double score = 0.1 + (decks[(size_t) d].playing ? 1.0 + registry.get (channelId (d, "fader")).get() : 0.0);
            if (score > bestScore) { bestScore = score; best = d; }
        }
        return best;
    }

    ClipPlayer::Frame songFrame (int deck) const
    {
        const auto f = deck >= 0 ? decks[(size_t) deck].frame : ClipPlayer::Frame {};
        return f.view != nullptr ? f : fallbackFrame;
    }

    LayerInput songLayer (double seconds)
    {
        LayerInput in;
        in.look = looks[0].read();
        in.transition = juce::roundToInt (c ("video.transition").get());
        if (c ("video.autofade").isOn())
        {
            const int target = engine.shownDeck.load();
            if (target != songTo)
            {
                if (target == songFrom && songMix < 1.0) { std::swap (songFrom, songTo); songMix = 1.0 - songMix; }
                else                                     { songFrom = std::exchange (songTo, target); songMix = 0.0; }
            }
            const double length = c ("video.transition.time").get();
            songMix = length < 0.02 ? 1.0 : juce::jmin (1.0, songMix + seconds / length);
        }
        else
        {
            songFrom = deckOnSide (false);
            songTo = deckOnSide (true);
            songMix = (c ("video.crossfader").get() + 1.0) * 0.5;
        }
        in.from = songFrame (songFrom);
        in.to = songFrame (songTo);
        in.mix = in.from.view == in.to.view ? 1.0f : (float) songMix;
        return in;
    }

    void render (double seconds)
    {
        time += seconds;
        updateDecks (seconds);
        if (scene->fallback != fallbackFile)
        {
            fallbackFile = scene->fallback;
            fallback = fallbackFile == juce::File() ? nullptr : open (fallbackFile, {});
            fallbackError = false;
        }
        fallbackFrame = fallback != nullptr ? fallback->frameAt (time) : ClipPlayer::Frame {};
        if (fallback != nullptr && ! fallbackError && fallback->getError().isNotEmpty())
        {
            fallbackError = true;
            engine.report (fallback->getError());
        }
        for (int l = 0; l < numVideoLayers; ++l)
            updateLayer (l, seconds);

        const double beat = clock.get();
        main->begin();
        main->add (songLayer (seconds), beat);
        for (int l = 0; l < numVideoLayers; ++l)
        {
            auto& layer = layers[(size_t) l];
            LayerInput in;
            in.look = looks[(size_t) l + 1].read();
            in.look.opacity *= (float) videosync::side (c ("video.crossfader").get(), juce::roundToInt (registry.get (layerId (l, "side")).get()));
            in.transition = juce::roundToInt (c ("video.transition").get());
            in.from = layer.previous.frame;
            in.to = layer.current.frame;
            in.mix = (float) layer.mix;
            main->add (in, beat);
        }

        // Titel gehören zum Bild und verschwinden daher auch bei Blackout.
        const bool titles = c ("video.titles").isOn();
        if (scene->titleRevision != titleRevision || titles != titlesShown || ! (scene->titleLook == titleLook))
        {
            if (! (scene->titleLook == titleLook))
            {
                titleLook = scene->titleLook;
                auto look = titleLook;
                look.background = juce::File();
                text.setLook (look);
            }
            titleRevision = scene->titleRevision;
            titlesShown = titles;
            auto t = titles ? scene->titleText : OutputText {};
            t.cover = t.cover.createCopy();
            text.setText (t);
        }
        text.advance (seconds);
        text.drawOver (main->getCanvas());

        const double flashes = (double) (1 << juce::roundToInt (c ("video.strobe.rate").get())), phase = beat * flashes;
        const bool flash = c ("video.strobe").isOn() && phase - std::floor (phase) < 0.3;
        main->finish (c ("video.blackout").isOn() ? 0.0f : (float) c ("video.master").get(), flash ? 1.0f : 0.0f);
    }

    /** Vorschau: von Hand gewählte Datei, sonst das Video des Decks, das als Nächstes kommt. */
    int renderPreview()
    {
        if (scene->preview != previewFile)
        {
            previewFile = scene->preview;
            preview = previewFile == juce::File() ? nullptr : open (previewFile, {});
            previewStart = time;
        }
        LayerInput in;
        int deck = -1;
        if (const int check = engine.checkDeck.load(); check >= 0)
        {
            deck = check;
            in.to = decks[(size_t) check].frame;
        }
        else if (preview != nullptr)
            in.to = preview->frameAt (time - previewStart);
        else
        {
            const int shown = c ("video.autofade").isOn() ? songTo : (songMix < 0.5 ? songFrom : songTo);
            for (int d = 0; d < numDecks && deck < 0; ++d)
                if (d != shown && scene->decks[(size_t) d].track != nullptr && decks[(size_t) d].frame.view != nullptr)
                    deck = d;
            if (deck >= 0)
                in.to = decks[(size_t) deck].frame;
        }
        small_->begin();
        small_->add (in, 0.0);
        small_->finish (1.0f, 0.0f);
        return deck;
    }

    VideoEngine& engine;
    ControlRegistry& registry;
    std::shared_ptr<Gpu> gpu;
    std::shared_ptr<const VideoScene> scene;
    std::unique_ptr<VideoCompositor> main, small_;
    std::unique_ptr<MappingRenderer> mapper;
    std::unique_ptr<ImageReader> mappedReader;
    juce::Point<int> mappedSize;
    int mappedIndex = -1;
    std::vector<LookControls> looks;
    OutputRenderer text;
    ImageReader liveReader, previewReader;
    videosync::BeatClock clock;
    double time = 0.0;
    std::array<DeckVideo, (size_t) numDecks> decks;
    std::array<Layer, (size_t) numVideoLayers> layers;
    int songFrom = -1, songTo = -1;
    double songMix = 1.0;
    juce::File fallbackFile, previewFile;
    std::unique_ptr<ClipPlayer> fallback, preview;
    ClipPlayer::Frame fallbackFrame;
    double previewStart = 0.0;
    bool fallbackError = false, titlesShown = false;
    OutputLook titleLook;
    int titleRevision = -1;
};

//==============================================================================
VideoEngine::VideoEngine (ControlRegistry& r, AudioEngine& a) : Thread ("Djing Video"), registry (r), audio (a) { startThread (Priority::normal); }

VideoEngine::~VideoEngine()
{
    alive.reset();
    signalThreadShouldExit();
    notify();
    stopThread (10000);
    ClipPlayer::waitForThreads (5000);
}

void VideoEngine::post (std::function<void()> f)
{
    juce::MessageManager::callAsync ([weak = std::weak_ptr<bool> (alive), f = std::move (f)] { if (weak.lock() != nullptr) f(); });
}

void VideoEngine::report (const juce::String& m) { post ([this, m] { if (onMessage) onMessage (m); }); }

void VideoEngine::setScene (std::shared_ptr<const VideoScene> s)
{
    const juce::ScopedLock sl (lock);
    scene.swap (s);
}

void VideoEngine::trigger (int layer, int column)
{
    { const juce::ScopedLock sl (lock); triggers.emplace_back (layer, column); }
    notify();
}

void VideoEngine::setCheckDeck (int d)
{
    if (checkDeck.exchange (d) != d) notify();
}

void VideoEngine::setPreviewVisible (bool v)
{
    if (previewVisible.exchange (v) != v)
        notify();
}

void VideoEngine::setMappingView (int output)
{
    if (mappingView.exchange (output) != output)
        notify();
}

VideoEngine::Status VideoEngine::getStatus() const
{
    const juce::ScopedLock sl (lock);
    return status;
}

namespace
{
/** Pausen ohne das grobe 15,6-ms-Raster des Windows-Timers. */
struct PreciseTimer
{
    PreciseTimer() : handle (CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)) {}
    ~PreciseTimer() { if (handle != nullptr) CloseHandle (handle); }
    void sleep (double ms)
    {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG) (ms * 10000.0);
        if (handle != nullptr && SetWaitableTimer (handle, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject (handle, 100);
        else                                                                                 juce::Thread::sleep (juce::roundToInt (ms));
    }
    HANDLE handle;
};

/** Fenster eines Ausgangs samt dem, was beim Öffnen galt. */
struct OpenOutput
{
    std::unique_ptr<OutputSurface> surface;
    juce::String monitor;
    DisplayMode mode;
    double nextTry = 0.0;
    bool missingReported = false;
};
}

void VideoEngine::run()
{
    const MediaFoundationScope mf;
    VideoCompositor::warmUp();
    SetThreadDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto& outputOn = registry.get ("video.output");
    std::unique_ptr<Session> session;
    std::vector<OpenOutput> outputs;
    juce::StringArray changedModes;                 // Monitore, deren Bildmodus umgestellt ist
    PreciseTimer timer;
    double last = 0.0, nextTry = 0.0, statsStart = 0.0, busy = 0.0;
    int frames = 0, counter = 0;
    bool gpuReported = false, awake = false;

    const auto anyOpen = [&] { return std::any_of (outputs.begin(), outputs.end(), [] (auto& o) { return o.surface != nullptr; }); };
    const auto closeOutputs = [&]
    {
        for (auto& o : outputs) o.surface.reset();
    };
    const auto restoreMode = [&] (const juce::String& monitor)
    {
        if (changedModes.contains (monitor)) MonitorInfo::setMode (monitor, {});
        changedModes.removeString (monitor);
    };
    const auto shutOutputs = [&]
    {
        outputs.clear();
        while (! changedModes.isEmpty()) restoreMode (changedModes[0]);
        if (std::exchange (awake, false)) SetThreadExecutionState (ES_CONTINUOUS);
    };

    while (! threadShouldExit())
    {
        const int edited = mappingView.load();
        if (! outputOn.isOn() && ! previewVisible.load() && checkDeck.load() < 0 && edited < 0)
        {
            if (session != nullptr)
            {
                shutOutputs();
                session.reset();
                const juce::ScopedLock sl (lock);
                status = {};
            }
            wait (100);
            continue;
        }

        const double now = juce::Time::getMillisecondCounterHiRes();
        if (session == nullptr)
        {
            auto gpu = now >= nextTry ? Gpu::create() : nullptr;
            if (gpu == nullptr)
            {
                if (now >= nextTry)
                {
                    nextTry = now + 3000.0;
                    if (! std::exchange (gpuReported, true))
                        report (T8 ("Video: Keine Grafikausgabe möglich."));
                }
                wait (100);
                continue;
            }
            gpuReported = false;
            session = std::make_unique<Session> (*this, std::move (gpu));
            last = statsStart = now;
            frames = 0;
            busy = 0.0;
        }

        std::vector<std::pair<int, int>> pressed;
        {
            const juce::ScopedLock sl (lock);
            session->scene = scene;
            pressed.swap (triggers);
        }
        for (auto [l, col] : pressed)
            session->trigger (l, col);

        // Ausgabefenster öffnen, schließen, umziehen
        for (auto& o : outputs)
            if (o.surface != nullptr)
            {
                const auto state = o.surface->pump();
                if (state != OutputSurface::State::ok)
                    o.surface.reset();
                if (state == OutputSurface::State::closed)
                {
                    outputOn.set (0.0);
                    post ([this] { if (onOutputClosed) onOutputClosed(); });
                }
            }
        const auto& wanted = session->scene->outputs;
        if (! outputOn.isOn())
            shutOutputs();
        else
        {
            const auto fits = [&] (size_t i) { return i < wanted.size() && wanted[i].screen.enabled && outputs[i].monitor == wanted[i].screen.monitor && outputs[i].mode == wanted[i].screen.mode; };
            // Erst alles Überholte schließen: Beim Tauschen zweier Monitore darf keiner doppelt belegt sein.
            for (size_t i = 0; i < outputs.size(); ++i)
                if (! fits (i))
                {
                    outputs[i] = {};
                    if (i < wanted.size()) { outputs[i].monitor = wanted[i].screen.monitor; outputs[i].mode = wanted[i].screen.mode; }
                }
            for (size_t i = outputs.size(); i < wanted.size(); ++i)
                outputs.push_back ({ nullptr, wanted[i].screen.monitor, wanted[i].screen.mode });
            outputs.resize (wanted.size());
            for (int i = changedModes.size(); --i >= 0;)
                if (std::none_of (wanted.begin(), wanted.end(), [&] (auto& w) { return w.screen.enabled && w.screen.monitor == changedModes[i] && ! w.screen.mode.isDefault(); }))
                    restoreMode (juce::String (changedModes[i]));
            for (size_t i = 0; i < wanted.size(); ++i)
            {
                auto& o = outputs[i];
                if (o.surface != nullptr || ! wanted[i].screen.enabled || o.monitor.isEmpty() || now < o.nextTry)
                    continue;
                if (! o.mode.isDefault() && ! changedModes.contains (o.monitor) && MonitorInfo::currentMode (o.monitor).width > 0)
                {
                    if (MonitorInfo::setMode (o.monitor, o.mode)) changedModes.add (o.monitor);
                    else if (! std::exchange (o.missingReported, true))
                        report ("Ausgang " + juce::String (i + 1) + T8 (": Der Bildschirm nimmt diese Auflösung oder Bildrate nicht an."));
                }
                else if (! o.mode.isDefault())
                    MonitorInfo::setMode (o.monitor, o.mode);
                o.surface = OutputSurface::open (session->gpu->device.Get(), o.monitor, i == 0 ? L"Djing Video" : (L"Djing Video " + std::to_wstring (i + 1)).c_str());
                if (o.surface == nullptr)
                {
                    o.nextTry = now + 1000.0;
                    if (! std::exchange (o.missingReported, true))
                        report ("Ausgang " + juce::String (i + 1) + T8 (": Bildschirm ist nicht angeschlossen – das Bild erscheint, sobald er da ist."));
                }
            }
            if (const bool open = anyOpen(); open != awake)
            {
                SetThreadExecutionState (open ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED : ES_CONTINUOUS);
                awake = open;
            }
        }

        if (! session->prepare())
        {
            closeOutputs();
            session.reset();
            nextTry = now + 3000.0;
            wait (100);
            continue;
        }

        const double elapsed = juce::jlimit (0.0, 0.25, (now - last) * 0.001);
        last = now;
        session->render (elapsed);
        const bool showPreview = previewVisible.load() || checkDeck.load() >= 0;
        int previewDeck = -1;
        juce::Image live, preview, mapped;
        int mappedOutput = -1;
        const bool open = anyOpen();
        const bool readImages = ! open || ++counter % 3 == 0;
        if (edited >= 0 && readImages)
            session->readMapped (edited, mapped, mappedOutput);
        if ((showPreview || edited >= 0) && readImages)
        {
            live = session->liveReader.poll();
            preview = session->previewReader.poll();
            session->liveReader.request (*session->main);
            previewDeck = session->renderPreview();
            session->previewReader.request (*session->small_);
        }
        bool ok = true;
        // Der schnellste Bildschirm gibt den Takt vor, die anderen zeigen das jeweils neueste Bild.
        OutputSurface* leader = nullptr;
        for (size_t i = 0; i < outputs.size(); ++i)
            if (auto* s = outputs[i].surface.get())
            {
                session->drawOutput ((int) i, session->scene->outputs[i].screen, s->getTarget(), s->getWidth(), s->getHeight());
                if (leader == nullptr || s->getHertz() > leader->getHertz()) leader = s;
            }
        const double spent = juce::Time::getMillisecondCounterHiRes() - now;
        busy += spent;
        ++frames;
        for (auto& o : outputs)
            if (o.surface != nullptr && o.surface.get() != leader) ok = o.surface->present (false) && ok;
        if (leader != nullptr)      ok = leader->present() && ok;
        else                        { session->gpu->context->Flush(); timer.sleep (juce::jlimit (1.0, 33.3, 33.3 - (juce::Time::getMillisecondCounterHiRes() - now))); }

        {
            const juce::ScopedLock sl (lock);
            for (int l = 0; l < numVideoLayers; ++l)
            {
                status.active[(size_t) l] = session->layers[(size_t) l].current.column;
                status.waiting[(size_t) l] = session->layers[(size_t) l].waiting.column;
            }
            for (int d = 0; d < numDecks; ++d)
            {
                const auto& v = session->decks[(size_t) d];
                status.deckReady[(size_t) d] = v.frame.view != nullptr;
                status.deckIndex[(size_t) d] = v.current.index;
                status.deckTime[(size_t) d] = v.frame.time;
            }
            status.songDeck = registry.get ("video.autofade").isOn() ? session->songTo : (session->songMix < 0.5 ? session->songFrom : session->songTo);
            status.output = open;
            status.screens.assign (session->scene->outputs.size(), {});
            for (size_t i = 0; i < juce::jmin (outputs.size(), status.screens.size()); ++i)
                if (const auto* s = outputs[i].surface.get()) status.screens[i] = { true, s->getWidth(), s->getHeight(), s->getHertz() };
            if (mapped.isValid()) { status.mapped = mapped; status.mappedOutput = mappedOutput; }
            if (live.isValid())    status.live = live;
            if (preview.isValid()) { status.preview = preview; status.previewDeck = previewDeck; }
            if (open && elapsed > 0.040)
                ++status.lateFrames;
            if (now - statsStart >= 1000.0)
            {
                status.fps = frames * 1000.0 / (now - statsStart);
                status.renderMs = busy / frames;
                statsStart = now;
                frames = 0;
                busy = 0.0;
            }
        }

        const bool lost = deviceLost.exchange (false) || FAILED (session->gpu->device->GetDeviceRemovedReason());
        if (! ok || lost)
        {
            closeOutputs();
            if (lost)
            {
                report (T8 ("Video: Grafiktreiber wurde neu gestartet, die Ausgabe wird wieder aufgebaut."));
                session.reset();
                nextTry = now + 500.0;
            }
        }
    }
    shutOutputs();
}
}
