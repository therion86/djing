#pragma once
namespace dj
{
/** Lichteinsatz an einer Stelle eines Songs. */
struct SongLight
{
    double offset = 0.0;            // Sekunden im Song
    int executor = 0;               // Platz ab 0
    int cue = 0;                    // Cue::id, 0 = Executor ausschalten
    bool operator== (const SongLight&) const = default;
};
}
