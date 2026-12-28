#pragma once
#include <array>
#include "Track.h"

namespace dj
{
/** Was die Bibliothek über einen Track weiß, wenn er geladen wird. */
struct StoredTrack
{
    std::int64_t id = 0;
    juce::String title, artist;
    double bpm = 0.0, firstBeat = 0.0, cue = 0.0;
    std::array<double, 8> hotCues { -1, -1, -1, -1, -1, -1, -1, -1 };
    int key = -1;

    void applyTo (Track& t) const
    {
        t.libraryId = id;
        if (title.isNotEmpty()) t.title = title;
        t.artist = artist;
        t.meta.bpm = bpm;
        t.meta.firstBeat = firstBeat;
        t.meta.cue = cue;
        t.meta.key = key;
        for (size_t i = 0; i < hotCues.size(); ++i)
            t.meta.hotCues[i] = hotCues[i];
    }
};

/** Schnittstelle des Loaders zur Bibliothek (Message-Thread). */
struct TrackStore
{
    virtual ~TrackStore() = default;
    virtual StoredTrack lookup (const juce::File&) = 0;
    virtual void save (const Track&) = 0;
    /** Der Track lief wirklich für das Publikum. startedAt: ab wann er zu hören war (ms seit 1970). */
    virtual void played (const Track&, int deck, std::int64_t startedAt) = 0;
};
}
