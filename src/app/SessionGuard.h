#pragma once
#include "AppContext.h"

namespace dj
{
/**
    Schutz für den Auftritt: Absturzprotokoll, Wiederherstellen der Decks nach einem Absturz oder Stromausfall
    und kein Ruhezustand, solange Musik läuft. Lebt auf dem Message-Thread.
*/
class SessionGuard : private juce::Timer
{
public:
    SessionGuard (AppContext&, const juce::File& dataDir);
    /** Geordnetes Ende: Beim nächsten Start gibt es nichts wiederherzustellen. */
    ~SessionGuard() override;

    /** Schreibt bei einem Absturz ein Speicherabbild nach <Datenordner>/crash und eine Zeile ins Log. */
    static void installCrashHandler (const juce::File& dataDir);

    bool wasInterrupted() const { return interrupted; }
    /** Lädt die Tracks der abgebrochenen Sitzung an der alten Stelle, angehalten. false = nichts zu tun. */
    bool restoreDecks();
    static bool isPlaying (AudioEngine&);

private:
    void timerCallback() override;
    void save();

    struct Deck { juce::File file; double seconds = 0.0; bool operator== (const Deck&) const = default; };
    AppContext& app;
    const juce::File file;
    std::array<Deck, (size_t) AudioEngine::numDecks> decks, restoring;
    bool interrupted = false, awake = false;
    int ticks = 0;
};
}
