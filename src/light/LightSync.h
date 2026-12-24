#pragma once
#include "LightManager.h"
#include "SongLight.h"

namespace dj
{
class AudioEngine;
class TrackLoader;
class MusicLibrary;
class NowPlaying;

/** Startet das zu einem Song gespeicherte Licht. Es zählt nur die Songposition, daher stimmen auch Sprünge. */
class SongFollower
{
public:
    explicit SongFollower (LightManager& m) : light (m) {}
    void update (std::int64_t track, const std::vector<SongLight>&, double seconds);
private:
    LightManager& light;
    std::int64_t current = 0;
    std::map<int, SongLight> applied;           // je Executor der zuletzt ausgeführte Einsatz
};

/** Verbindet das Licht mit der Musik: Takt vom tonangebenden Deck, Einsätze vom hörbaren Song. Nur Message-Thread. */
class LightSync : private juce::Timer
{
public:
    LightSync (ControlRegistry&, AudioEngine&, TrackLoader&, MusicLibrary&, NowPlaying&, LightManager&);
    ~LightSync() override { stopTimer(); }
    std::function<double()> getAudioLatencyMs;
    void update();

private:
    void timerCallback() override { update(); }
    void tap();
    ControlRegistry& registry;
    AudioEngine& engine;
    TrackLoader& loader;
    MusicLibrary& library;
    NowPlaying& nowPlaying;
    LightManager& light;
    SongFollower songs;
    std::vector<double> taps;
    std::vector<ControlRegistry::Subscription> subscriptions;
};
}
