#pragma once
#include <juce_events/juce_events.h>
#include "OutputWindow.h"
#include "audio/TrackLoader.h"
#include "core/ControlCatalog.h"
#include "settings/SettingsManager.h"

namespace dj
{
class MusicLibrary;

/** Entscheidet, welches Deck das Publikum gerade hört. */
class NowPlayingSelector
{
public:
    struct Deck { bool playing = false; double level = 0.0; };      // level: hörbarer Anteil nach Fader und Crossfader
    using Decks = std::array<Deck, (size_t) numDecks>;

    /** Liefert das anzuzeigende Deck oder -1. */
    int update (const Decks&, double seconds);

    /** Legt ein Deck von Hand fest, bis es stoppt oder nach dem Einsatz ausgeblendet ist. -1 = Automatik. */
    void pin (int deck) { pinned = deck; gone = 0.0; wasAudible = false; }
    int getPinned() const { return pinned; }

private:
    int automatic (const Decks&, double seconds);
    int current = -1, pinned = -1;
    double waiting = 0.0, gone = 0.0;
    bool wasAudible = false;
};

/** Titelanzeige auf einem zweiten Bildschirm: verbindet Decks, Einstellungen und Ausgabefenster. */
class NowPlaying : private juce::Timer
{
public:
    NowPlaying (ControlRegistry&, AudioEngine&, TrackLoader&, MusicLibrary&, SettingsManager&);
    ~NowPlaying() override;

    const OutputLook& getLook() const { return look; }
    void setLook (const OutputLook&);
    juce::String getMonitor() const;                    // gewählter oder erster Nebenbildschirm; leer = keiner
    void setMonitor (const juce::String& name);
    /** Gerade angezeigtes Deck oder -1, auch wenn das Fenster geschlossen ist. */
    int getShownDeck() const { return shownDeck; }
    /** Zeigt einige Sekunden einen Beispieltext, solange nichts läuft. */
    void showSample();

    /** Aktueller Text samt Cover, auch bei geschlossenem Fenster; textRevision zählt Änderungen. */
    const OutputText& getText() const { return text; }
    int getTextRevision() const       { return textRevision; }

    std::function<void (const juce::String&)> onMessage;

private:
    void timerCallback() override;
    void setText (const OutputText&);
    void show (const std::shared_ptr<Track>&);
    void apply (bool on);
    void pinDeck (int deck, bool on);
    void releasePin();

    ControlRegistry& registry;
    AudioEngine& engine;
    TrackLoader& loader;
    MusicLibrary& library;
    SettingsManager& settings;
    OutputLook look;
    NowPlayingSelector selector;
    std::shared_ptr<Track> track, pinnedTrack;
    int shownDeck = -1;
    OutputWindow window;
    OutputText text;
    int textRevision = 0;
    double sampleUntil = 0.0, lastMs = 0.0;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    ControlRegistry::Subscription subscription;
    std::vector<ControlRegistry::Subscription> pinSubscriptions;
};
}
