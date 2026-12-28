#pragma once
#include <juce_events/juce_events.h>
#include "AudioEngine.h"
#include "StoredTrack.h"

namespace dj
{
/** Hörbarer Anteil eines Decks im Master nach Fader und Crossfader, 0 bis 1. Bei External Mixing sind die Fader unbekannt: 1. */
double audienceLevel (const ControlRegistry&, AudioEngine&, int deck);

/** Unterscheidet gespielte von nur vorgehörten Tracks: Es zählt nur die Zeit, in der das Publikum den Track hört. */
class PlayedDetector
{
public:
    /** true genau einmal, sobald der Track lange genug zu hören war. */
    bool update (bool audible, double seconds, double neededSeconds, std::int64_t now);
    std::int64_t getStart() const { return start; }

private:
    double heard = 0.0, silent = 0.0;
    std::int64_t start = 0;
    bool counted = false;
};

/**
    Lädt Tracks im Hintergrund auf die Decks. Öffentliche Methoden: Message-Thread.
    Ein Track ist spielbar, sobald sein Anfang dekodiert ist; der Rest folgt während der Wiedergabe.
*/
class TrackLoader : private juce::Timer
{
public:
    TrackLoader (AudioEngine&, ControlRegistry&, TrackStore* = nullptr);
    ~TrackLoader() override;

    /** Verweigert das Laden auf ein laufendes Deck, damit live nichts abreißt. */
    void load (int deck, const juce::File&);
    std::shared_ptr<Track> getTrack (int deck) const { return slots[(size_t) deck].track; }
    bool isLoading (int deck) const                  { return slots[(size_t) deck].loading; }

    /** Übergibt einen bereits dekodierten Track an Anzeige und Engine. */
    void assign (int deck, std::shared_ptr<Track>);

    /** Titel und Interpret wurden in der Bibliothek geändert: geladene Tracks zeigen es sofort. */
    void rename (std::int64_t libraryId, const juce::String& title, const juce::String& artist);

    /** Ermittelt Grid und Tonart des geladenen Tracks neu und überschreibt Handkorrekturen. */
    void analyzeAgain (int deck);

    std::function<void (const juce::String&)> onMessage;

    /** Dekodiert synchron. onPlayable wird nach dem ersten Abschnitt aufgerufen. Liefert Fehlertext oder leer.
        Tempo und Tonart werden nur ermittelt, wenn known sie nicht schon enthält. */
    static juce::String decode (const juce::File&, const std::atomic<bool>& cancelled, const std::function<void (std::shared_ptr<Track>)>& onPlayable,
                                const StoredTrack& known = {});

private:
    void timerCallback() override;

    struct Slot
    {
        std::shared_ptr<Track> track;
        std::shared_ptr<std::atomic<bool>> cancelled;
        bool loading = false;
        std::uint32_t savedRevision = 0;
        double lastCheckMs = 0.0;
        PlayedDetector played;
    };

    AudioEngine& engine;
    ControlRegistry& registry;
    TrackStore* store;
    std::array<Slot, (size_t) AudioEngine::numDecks> slots;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (AudioEngine::numDecks).withThreadName ("Djing Laden") };
};
}
