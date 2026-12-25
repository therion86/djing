#include "LightSync.h"
#include "audio/AudioEngine.h"
#include "audio/TrackLoader.h"
#include "library/MusicLibrary.h"
#include "video/NowPlaying.h"

namespace dj
{
void SongFollower::update (std::int64_t track, const std::vector<SongLight>& list, double seconds)
{
    std::map<int, SongLight> wanted;
    for (auto& s : list)
        if (s.offset <= seconds + 1.0e-6)
            if (const auto it = wanted.find (s.executor); it == wanted.end() || it->second.offset <= s.offset) wanted[s.executor] = s;
    if (track != current)
    {
        // Licht des vorigen Songs endet, außer jemand hat es inzwischen selbst weitergeschaltet oder der neue Song übernimmt.
        for (auto& [executor, s] : applied)
            if (const auto& e = light.getExecutor (executor); s.cue > 0 && e.current >= 0 && ! wanted.contains (executor)
                && e.current == e.indexOf (s.cue)) light.off (executor);
        applied.clear();
        current = track;
    }
    for (auto& [executor, s] : wanted)
    {
        if (const auto it = applied.find (executor); it != applied.end() && it->second == s) continue;
        applied[executor] = s;
        if (s.cue <= 0) light.off (executor);
        else if (const int i = light.getExecutor (executor).indexOf (s.cue); i >= 0) light.goTo (executor, i);
    }
}

LightSync::LightSync (ControlRegistry& r, AudioEngine& e, TrackLoader& l, MusicLibrary& lib, NowPlaying& n, LightManager& m)
    : registry (r), engine (e), loader (l), library (lib), nowPlaying (n), light (m), songs (m)
{
    auto& c = r.get ("light.tap");
    subscriptions.push_back (r.subscribe ("light.tap", [this, &c, last = c.pressCount()] (double) mutable
    {
        if (const auto now = c.pressCount(); now != last) { last = now; tap(); }
    }));
    light.getTempo().setSound ([&s = e.getSound()] (bool strobe) { return s.read (strobe); });
    startTimer (25);
}

LightSync::~LightSync()
{
    stopTimer();
    light.getTempo().setSound (nullptr);
}

void LightSync::tap()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
    taps.push_back (now);
    if (taps.size() > 8) taps.erase (taps.begin());
    if (taps.size() >= 3) registry.get ("light.bpm").set (60000.0 * (double) (taps.size() - 1) / (taps.back() - taps.front()));
    light.getTempo().align (now);
}

void LightSync::update()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    // Der Ton erklingt um die Gerätelatenz später, als das Deck meldet.
    const double latency = getAudioLatencyMs != nullptr ? getAudioLatencyMs() : 0.0;
    struct State { double seconds = 0.0, beat = 0.0, bpm = 0.0; bool playing = false; };
    const auto read = [&] (int d)
    {
        State s;
        const auto t = loader.getTrack (d);
        if (t == nullptr || t->sampleRate <= 0.0) return s;
        const auto p = engine.deck (d).getPosition();
        const double age = juce::jlimit (0.0, 100.0, now - p.timeMs);
        s.seconds = (p.frame + p.framesPerSecond * (age - latency) * 0.001) / t->sampleRate;
        s.playing = std::abs (p.framesPerSecond) > 1.0;
        const double bpm = t->meta.bpm.load();
        s.beat = (s.seconds - t->meta.firstBeat.load()) * bpm / 60.0;
        s.bpm = bpm * std::abs (p.framesPerSecond) / t->sampleRate;
        return s;
    };
    State leading;
    if (registry.get ("light.follow").isOn())
    {
        leading = read (engine.getMasterDeck());
        for (int d = 0; d < numDecks && ! (leading.playing && leading.bpm > 20.0); ++d) leading = read (d);
    }
    auto& bpm = registry.get ("light.bpm");
    if (leading.playing && leading.bpm > 20.0)
    {
        light.getTempo().follow (now, leading.bpm, &leading.beat);
        if (std::abs (bpm.get() - leading.bpm) > 0.05) bpm.set (leading.bpm);       // danach läuft das Licht in diesem Tempo weiter
    }
    else light.getTempo().follow (now, bpm.get(), nullptr);

    if (! registry.get ("light.songs").isOn()) return;
    const int deck = nowPlaying.getShownDeck();
    const auto track = deck >= 0 ? loader.getTrack (deck) : nullptr;
    if (track == nullptr) return;
    if (const auto s = read (deck); s.playing) songs.update (track->libraryId, library.getLights (track->libraryId), s.seconds);
}
}
