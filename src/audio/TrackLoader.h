#pragma once
#include <juce_events/juce_events.h>
#include "AudioEngine.h"
#include "StoredTrack.h"

namespace dj
{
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
        double playedSeconds = 0.0, lastCheckMs = 0.0;
        bool counted = false;
    };

    AudioEngine& engine;
    ControlRegistry& registry;
    TrackStore* store;
    std::array<Slot, (size_t) AudioEngine::numDecks> slots;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (AudioEngine::numDecks).withThreadName ("Djing Laden") };
};
}
