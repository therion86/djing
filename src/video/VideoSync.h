#pragma once
#include <juce_core/juce_core.h>
#include <cmath>
#include <vector>

namespace dj
{
/** Ein Video zu einem Song. Zeiten in Sekunden. */
struct SongVideo
{
    juce::File file;
    double offset = 0.0;            // Stelle im Song, an der das Video beginnt; negativ = Video läuft beim Songanfang schon
    double start = 0.0, end = 0.0;  // Ausschnitt des Videos; end <= start = bis zum Ende
    bool loop = true;

    /** Ab song (Sekunden im Song) geht es bei video (Sekunden in der Datei) weiter, für zusätzliche oder fehlende Szenen. */
    struct Cut { double song = 0.0, video = 0.0; bool operator== (const Cut&) const = default; };
    double speed = 1.0;             // Sekunden im Video je Sekunde im Song
    std::vector<Cut> cuts;          // nach song sortiert
    enum class Fit { open, automatic, manual, none };       // offen, an der Tonspur angepasst, von Hand, Tonspur passt nicht
    Fit fit = Fit::open;

    /** Noch nichts eingestellt: Djing darf selbst anpassen. */
    bool isUntouched() const { return fit == Fit::open && *this == SongVideo { file, 0.0, 0.0, 0.0, loop }; }
    /** Dieselbe Datei mit demselben Ausschnitt; nur sonst muss das Video neu geöffnet werden. */
    bool sameSource (const SongVideo& o) const { return file == o.file && loop == o.loop && std::abs (start - o.start) + std::abs (end - o.end) < 1.0e-9; }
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
        Time result { t >= -1.0e-6, juce::jmax (0.0, t) * v.speed + v.start };
        for (auto& c : v.cuts)
            if (c.song <= songSeconds)
                if (const double x = c.video + (songSeconds - c.song) * v.speed; true) result = { x >= -1.0e-6, juce::jmax (0.0, x) };
        return result;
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
