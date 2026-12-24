#pragma once
#include <juce_core/juce_core.h>
#include <cmath>

namespace dj
{
/** Ein Video zu einem Song. Zeiten in Sekunden. */
struct SongVideo
{
    juce::File file;
    double offset = 0.0;            // Stelle im Song, an der das Video beginnt; negativ = Video läuft beim Songanfang schon
    double start = 0.0, end = 0.0;  // Ausschnitt des Videos; end <= start = bis zum Ende
    bool loop = true;
    bool operator== (const SongVideo&) const = default;
};

/** Reine Zeitrechnung der Video-Engine, ohne Threads und Grafik. */
namespace videosync
{
    struct Time { bool visible = false; double seconds = 0.0; };

    /** Videozeit zu einer Songposition. Sprünge, Loops und Pitch stecken bereits in der Position. */
    inline Time forSong (const SongVideo& v, double songSeconds) noexcept
    {
        const double t = songSeconds - v.offset;
        return { t >= -1.0e-6, juce::jmax (0.0, t) + v.start };
    }

    /** Welches von count Videos gilt bei automatischem Wechsel alle beats Schläge? Hängt nur an der Songposition. */
    inline int switchedIndex (double songBeat, int beats, int count, int manualSteps) noexcept
    {
        if (count <= 0) return -1;
        const auto step = (beats > 0 ? (std::int64_t) std::floor (juce::jmax (0.0, songBeat + 1.0e-6) / beats) : 0) + manualSteps;
        return (int) (((step % count) + count) % count);
    }

    /** Beats der Schalterstellung von video.autoswitch, 0 = aus. */
    inline int switchBeats (int setting) noexcept { return setting <= 0 ? 0 : 8 << setting; }     // 16, 32, 64, 128

    /** Deckkraft einer Crossfader-Seite: 0 links, 1 unabhängig, 2 rechts. position -1..1 */
    inline double side (double position, int which) noexcept
    {
        return which == 1 ? 1.0 : juce::jlimit (0.0, 1.0, which == 0 ? 1.0 - position : 1.0 + position);
    }

    /** Gleichmäßig laufender Beat-Zähler. Rastet sanft auf die Schläge des Master-Decks ein; ohne Deck läuft er frei weiter. */
    class BeatClock
    {
    public:
        /** deckBeat: Position des Master-Decks in Schlägen, nullptr = kein laufendes Deck mit Grid. */
        void advance (double seconds, double bpm, const double* deckBeat) noexcept
        {
            if (bpm > 0.0) tempo = bpm;
            beat += seconds * tempo / 60.0;
            if (deckBeat == nullptr) return;
            double error = *deckBeat - beat;
            error -= std::round (error);
            // Große Abweichung (neues Deck, Sprung) sofort, kleine unmerklich
            beat += std::abs (error) > 0.1 ? error : error * juce::jmin (1.0, seconds * 4.0);
        }
        double get() const noexcept { return beat; }
        double getTempo() const noexcept { return tempo; }
    private:
        double beat = 0.0, tempo = 120.0;
    };
}
}
